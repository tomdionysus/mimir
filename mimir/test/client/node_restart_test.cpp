//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

// A node that keeps state keeps what it voted for (the stack's rule 2): a
// write a client was answered for is still there after its nodes stop, or
// die, and start again. Real mimir-node processes, read through hiredis.

#include <gtest/gtest.h>

#include <chrono>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "mimir/test/client/cluster.h"

namespace mimir::test {
namespace {

std::string show(const redisReply* reply) {
  switch (reply->type) {
    case REDIS_REPLY_NIL:
      return "(nil)";
    case REDIS_REPLY_INTEGER:
      return ":" + std::to_string(reply->integer);
    case REDIS_REPLY_ERROR:
      return "-" + text(reply);
    case REDIS_REPLY_ARRAY:
    case REDIS_REPLY_SET: {
      std::string out = "[";
      for (size_t i = 0; i < reply->elements; ++i) out += (i ? "," : "") + show(reply->element[i]);
      return out + "]";
    }
    default:
      return text(reply);
  }
}

// The reply as one line: a status or string as it is, ":n" for an integer,
// "(nil)", "-" and the text for an error, "[a,b]" for an array.
std::string ask(Client& client, const std::vector<std::string>& args) {
  const auto reply = client.command(args);
  return reply ? show(reply.get()) : "(no reply: " + client.error() + ")";
}

inline constexpr int plain_keys = 20;
// The keys fill() leaves in the cluster: the plain ones, and a string, a
// counter, a lock, a hash, a list, a set, a sorted set and a key that expires.
inline constexpr long long kept_keys = plain_keys + 8;
inline constexpr long long lease_ms = 3600000;

// What the cluster is given before its nodes go down, all through node `node`.
void fill(Cluster& cluster, size_t node) {
  Client client(cluster.port(node));
  EXPECT_EQ(ask(client, {"SET", "restart:string", "value"}), "OK");
  for (int i = 0; i < plain_keys; ++i) EXPECT_EQ(ask(client, {"SET", "restart:key:" + std::to_string(i), "value-" + std::to_string(i)}), "OK");
  for (int i = 1; i <= 7; ++i) EXPECT_EQ(ask(client, {"INCR", "restart:counter"}), ":" + std::to_string(i));
  EXPECT_EQ(ask(client, {"SET", "restart:lock", "owner-a", "NX"}), "OK");
  EXPECT_EQ(ask(client, {"HSET", "restart:hash", "f1", "v1", "f2", "v2"}), ":2");
  EXPECT_EQ(ask(client, {"RPUSH", "restart:list", "a", "b", "c"}), ":3");
  EXPECT_EQ(ask(client, {"SADD", "restart:set", "m1", "m2"}), ":2");
  EXPECT_EQ(ask(client, {"ZADD", "restart:zset", "1", "one", "2", "two"}), ":2");
  EXPECT_EQ(ask(client, {"SET", "restart:lease", "held", "PX", std::to_string(lease_ms)}), "OK");
  // A key that was deleted stays deleted.
  EXPECT_EQ(ask(client, {"SET", "restart:gone", "x"}), "OK");
  EXPECT_EQ(ask(client, {"DEL", "restart:gone"}), ":1");
}

// Node `node` answers with everything fill() was answered for.
void expect_kept(Cluster& cluster, size_t node, bool strict) {
  SCOPED_TRACE("node " + std::to_string(node) + (strict ? ", strict reads" : ", plain reads"));
  Client client(cluster.port(node));
  if (strict) {
    ASSERT_EQ(ask(client, {"CLIENT", "STRICT", "ON"}), "OK");
  }
  EXPECT_EQ(ask(client, {"GET", "restart:string"}), "value");
  for (int i = 0; i < plain_keys; ++i) EXPECT_EQ(ask(client, {"GET", "restart:key:" + std::to_string(i)}), "value-" + std::to_string(i));
  EXPECT_EQ(ask(client, {"GET", "restart:counter"}), "7");
  EXPECT_EQ(ask(client, {"GET", "restart:lock"}), "owner-a");
  EXPECT_EQ(ask(client, {"HLEN", "restart:hash"}), ":2");
  EXPECT_EQ(ask(client, {"HGET", "restart:hash", "f1"}), "v1");
  EXPECT_EQ(ask(client, {"HGET", "restart:hash", "f2"}), "v2");
  EXPECT_EQ(ask(client, {"LRANGE", "restart:list", "0", "-1"}), "[a,b,c]");
  EXPECT_EQ(ask(client, {"SCARD", "restart:set"}), ":2");
  EXPECT_EQ(ask(client, {"SISMEMBER", "restart:set", "m1"}), ":1");
  EXPECT_EQ(ask(client, {"SISMEMBER", "restart:set", "m2"}), ":1");
  EXPECT_EQ(ask(client, {"ZRANGE", "restart:zset", "0", "-1", "WITHSCORES"}), "[one,1,two,2]");
  EXPECT_EQ(ask(client, {"GET", "restart:gone"}), "(nil)");
  // An expiry is a moment, not a period: the restart does not start it again.
  EXPECT_EQ(ask(client, {"GET", "restart:lease"}), "held");
  const auto ttl = client.command({"PTTL", "restart:lease"});
  ASSERT_TRUE(ttl) << client.error();
  ASSERT_EQ(ttl->type, REDIS_REPLY_INTEGER) << show(ttl.get());
  EXPECT_GT(ttl->integer, 0);
  EXPECT_LT(ttl->integer, lease_ms);
}

// The keys node `node` counts once its view is whole again (DBSIZE answers
// LOADING until then), or nothing if it was not whole within a minute.
std::optional<long long> whole(Cluster& cluster, size_t node) {
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(60);
  while (std::chrono::steady_clock::now() < deadline) {
    Client client(cluster.port(node));
    const auto reply = client.command({"DBSIZE"});
    if (reply && reply->type == REDIS_REPLY_INTEGER) return reply->integer;
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
  }
  return std::nullopt;
}

// Every node answers with what fill() left: at once, while its view is being
// filled and a plain read is confirmed with a majority; and from its own view
// once that is whole. Then the lock is still held and the counter goes on.
void expect_kept_everywhere(Cluster& cluster) {
  for (size_t node = 0; node < cluster.size(); ++node) {
    expect_kept(cluster, node, false);
    expect_kept(cluster, node, true);
  }
  for (size_t node = 0; node < cluster.size(); ++node) {
    const auto count = whole(cluster, node);
    ASSERT_TRUE(count) << "node " << node << " never had its whole view again\n" << cluster.log(node);
    // Each node's readiness key beside them (Cluster::wait_ready).
    EXPECT_EQ(*count, kept_keys + static_cast<long long>(cluster.size())) << "node " << node;
    expect_kept(cluster, node, false);
  }
  Client client(cluster.port(cluster.size() - 1));
  EXPECT_EQ(ask(client, {"SET", "restart:lock", "owner-b", "NX"}), "(nil)");
  EXPECT_EQ(ask(client, {"GET", "restart:lock"}), "owner-a");
  EXPECT_EQ(ask(client, {"INCR", "restart:counter"}), ":8");
}

TEST(NodeRestart, AClusterStoppedAndStartedAnswersWithEveryWriteItWasAnsweredFor) {
  Cluster cluster(3);
  fill(cluster, 0);
  ASSERT_FALSE(::testing::Test::HasFailure());
  for (size_t i = 0; i < cluster.size(); ++i) {
    const auto stopped = cluster.stop(i);
    ASSERT_TRUE(stopped.code) << "node " << i << " did not stop\n" << cluster.log(i);
    EXPECT_EQ(*stopped.code, 0) << "node " << i;
  }
  for (size_t i = 0; i < cluster.size(); ++i) cluster.restart(i);
  for (size_t i = 0; i < cluster.size(); ++i) cluster.wait_ready(i);
  expect_kept_everywhere(cluster);
}

// As a power loss takes them: no node is told, and none flushes on its way out.
TEST(NodeRestart, AClusterKilledAndStartedAnswersWithEveryWriteItWasAnsweredFor) {
  Cluster cluster(3);
  fill(cluster, 1);
  ASSERT_FALSE(::testing::Test::HasFailure());
  for (size_t i = 0; i < cluster.size(); ++i) cluster.kill(i);
  for (size_t i = 0; i < cluster.size(); ++i) cluster.restart(i);
  for (size_t i = 0; i < cluster.size(); ++i) cluster.wait_ready(i);
  expect_kept_everywhere(cluster);
}

// A cluster of one has no peer to ask: what it answers after a restart is what
// it kept.
TEST(NodeRestart, ALoneNodeRestartedAnswersWithEveryWriteItWasAnsweredFor) {
  Cluster cluster(1);
  fill(cluster, 0);
  ASSERT_FALSE(::testing::Test::HasFailure());
  const auto stopped = cluster.stop(0);
  ASSERT_TRUE(stopped.code) << cluster.log(0);
  EXPECT_EQ(*stopped.code, 0);
  cluster.restart(0);
  cluster.wait_ready(0);
  expect_kept_everywhere(cluster);
}

// INFO persistence shows the store a node with state keeps.
TEST(NodeRestart, InfoShowsTheStoreANodeKeeps) {
  Cluster cluster(1);
  fill(cluster, 0);
  Client client(cluster.port(0));
  const std::string info = ask(client, {"INFO", "persistence"});
  EXPECT_NE(info.find("mimir_store:1\r\n"), std::string::npos) << info;
  EXPECT_NE(info.find("mimir_store_failed:0\r\n"), std::string::npos) << info;
  EXPECT_NE(info.find("mimir_view_whole:1\r\n"), std::string::npos) << info;
  const auto figure = [&](const std::string& name) -> long long {
    const auto at = info.find(name + ":");
    return at == std::string::npos ? -1 : std::stoll(info.substr(at + name.size() + 1));
  };
  EXPECT_GE(figure("mimir_store_names"), kept_keys) << info;
  EXPECT_GE(figure("mimir_store_keeps"), kept_keys) << info;
  EXPECT_GT(figure("mimir_store_syncs"), 0) << info;
  EXPECT_GT(figure("mimir_store_file_bytes"), 0) << info;
}

// The node's disk is behind the cluster when it comes back: it must answer
// with what was decided while it was down, not with what it kept.
TEST(NodeRestart, ANodeThatWasDownAnswersWithWhatWasWrittenMeanwhile) {
  Cluster cluster(3);
  fill(cluster, 0);
  ASSERT_FALSE(::testing::Test::HasFailure());
  {
    // Node 2 holds the old values before it goes.
    Client reader(cluster.port(2));
    ASSERT_EQ(ask(reader, {"CLIENT", "STRICT", "ON"}), "OK");
    ASSERT_EQ(ask(reader, {"GET", "restart:string"}), "value");
    ASSERT_EQ(ask(reader, {"GET", "restart:key:0"}), "value-0");
  }
  const auto stopped = cluster.stop(2);
  ASSERT_TRUE(stopped.code) << cluster.log(2);
  {
    Client writer(cluster.port(0));
    ASSERT_EQ(ask(writer, {"SET", "restart:string", "changed"}), "OK");
    ASSERT_EQ(ask(writer, {"DEL", "restart:key:0"}), ":1");
    ASSERT_EQ(ask(writer, {"SET", "restart:late", "new"}), "OK");
  }
  cluster.restart(2);
  cluster.wait_ready(2);
  const auto expect_current = [&] {
    Client client(cluster.port(2));
    EXPECT_EQ(ask(client, {"GET", "restart:string"}), "changed");
    EXPECT_EQ(ask(client, {"GET", "restart:key:0"}), "(nil)");
    EXPECT_EQ(ask(client, {"GET", "restart:late"}), "new");
    EXPECT_EQ(ask(client, {"GET", "restart:key:1"}), "value-1");
    EXPECT_EQ(ask(client, {"GET", "restart:counter"}), "7");
  };
  // While its view fills, and from its view once that is whole.
  expect_current();
  const auto count = whole(cluster, 2);
  ASSERT_TRUE(count) << "node 2 never had its whole view again\n" << cluster.log(2);
  // One key deleted and one made while it was down.
  EXPECT_EQ(*count, kept_keys + static_cast<long long>(cluster.size()));
  expect_current();
}

}  // namespace
}  // namespace mimir::test
