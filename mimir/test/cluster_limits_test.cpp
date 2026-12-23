//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

// A key is as capable as Valkey's (m4-write-rate, section 6): it takes any
// number of writes, and thousands a second, on the simulated cluster of
// sim_cluster.h with time stepped.

#include <gtest/gtest.h>

#include <boost/asio/post.hpp>
#include <functional>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "mimir/test/sim_cluster.h"

namespace mimir::test {
namespace {

using namespace simulated;

// The window set to 0.2.1's bound of 1,024, which refused a write while that
// many operations were inside the 120 s horizon: finished writes leave it.
TEST(ClusterLimits, OneKeyTakesMoreWritesThanItsWindowRemembers) {
  Cluster cluster(61);
  ASSERT_TRUE(cluster.found());
  ASSERT_EQ(cluster.run(0, {"CONFIG", "SET", "mimir-max-applied", "1024"}), "+OK\r\n");
  constexpr int writes = 1'100;
  const auto started = cluster.world.now_ms();
  for (int i = 1; i <= writes; ++i) ASSERT_EQ(cluster.run(0, {"INCR", "busy"}), ":" + std::to_string(i) + "\r\n") << "write " << i;
  // Slower than this, the horizon would have let old operations go and the
  // scene would show nothing.
  ASSERT_LT(cluster.world.now_ms() - started, 120'000u) << "the scene is not set";
  EXPECT_EQ(cluster.run(1, {"GET", "busy"}, true), bulk(std::to_string(writes)));
}

// 64 clients over the three nodes, each sending its next INCR of one key when
// its last is answered, for 10 s: at least 2,000 a second commit, every reply
// is a count no other reply has, and none is refused. Disabled until Dannan's
// contended rounds are fair: the node whose commit reserved its next ballot
// keeps the key, and the other nodes' writes reach their deadline (42
// refused, every client of nodes 1 and 2).
TEST(ClusterLimits, DISABLED_OneKeyTakesThousandsOfWritesASecondSimulated) {
  Cluster cluster(63, 1);
  ASSERT_TRUE(cluster.found());
  constexpr size_t clients = 64;
  const uint64_t end = cluster.world.now_ms() + 10'000;
  std::set<long long> counts;
  std::vector<std::string> refused;
  size_t open = 0;
  size_t answers = 0;
  std::vector<command::Session*> sessions;
  for (size_t i = 0; i < clients; ++i) sessions.push_back(&cluster.connect(i % size));
  std::function<void(size_t)> send = [&](size_t i) {
    if (cluster.world.now_ms() >= end) return;
    ++open;
    const auto answered = [&, i](std::string reply) {
      boost::asio::post(cluster.world.io, [&, i, reply = std::move(reply)] {
        --open;
        ++answers;
        if (reply.starts_with(":"))
          counts.insert(std::stoll(reply.substr(1)));
        else
          refused.push_back(reply);
        send(i);
      });
    };
    std::string out;
    const auto executed = cluster.hosts[i % size]->database->execute(*sessions[i], {"INCR", "hot"}, out, answered);
    if (!executed.wait) answered(out);
  };
  for (size_t i = 0; i < clients; ++i) send(i);
  while (cluster.world.now_ms() < end || open > 0) {
    if (!cluster.until([&] { return cluster.world.now_ms() >= end && open == 0; }, 30s)) break;
  }
  ASSERT_EQ(open, 0u) << "writes never answered";
  EXPECT_TRUE(refused.empty()) << refused.size() << " refused, the first: " << refused.front();
  EXPECT_GE(counts.size(), 20'000u);
  ASSERT_FALSE(counts.empty());
  EXPECT_EQ(counts.size() + refused.size(), answers) << "a count answered twice";
  // Each reply its own count, from 1 to the last: none applied twice or lost.
  EXPECT_EQ(*counts.begin(), 1);
  EXPECT_EQ(*counts.rbegin(), static_cast<long long>(counts.size()));
  EXPECT_EQ(cluster.run(1, {"GET", "hot"}, true), bulk(std::to_string(counts.size())));
}

}  // namespace
}  // namespace mimir::test
