//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

// Acceptors kept on disk (0.3.0, Dagda's DurableStore): a node that restarts
// still holds every promise and value it answered for, so it votes at once,
// and a cluster that stops whole loses nothing, as a Valkey server with
// persistence on loses nothing across a restart. On the simulated cluster of
// sim_cluster.h, each node's store on a simulated disk of its own.

#include <gtest/gtest.h>

#include <chrono>
#include <string>
#include <vector>

#include "mimir/test/sim_cluster.h"

namespace mimir::test {
namespace {

using namespace simulated;

// With its store whole, a restarted node has forgotten no vote, so it waits
// for nobody: it votes as soon as it is made.
TEST(ClusterDurable, ANodeThatRestartsWithItsStoreVotesAtOnce) {
  Cluster cluster(61, 10, Acceptors::durable);
  ASSERT_TRUE(cluster.found());
  ASSERT_EQ(cluster.run(0, {"SET", "kept", "before"}), "+OK\r\n");
  cluster.down(2);
  cluster.nodes.start(2);
  ASSERT_TRUE(cluster.until([&] { return cluster.hosts[2] != nullptr; })) << "node 2 never came back";
  EXPECT_TRUE(cluster.ready(2)) << "node 2 restarted with its store and still waits to catch up";
  ASSERT_TRUE(cluster.joined());
  EXPECT_EQ(cluster.run(2, {"GET", "kept"}, true), bulk("before"));
}

// Every node stops, then every node starts: no peer holds anything the others
// forgot, so only what each kept on its disk brings the data back. Every key,
// a counter's count and a lock's owner are all there, on every node.
TEST(ClusterDurable, EveryKeySurvivesARestartOfTheWholeCluster) {
  Cluster cluster(62, 10, Acceptors::durable);
  ASSERT_TRUE(cluster.found());
  constexpr size_t keys = 30;
  for (size_t k = 0; k < keys; ++k) ASSERT_EQ(cluster.run(k % size, {"SET", "key:" + std::to_string(k), "value " + std::to_string(k)}), "+OK\r\n") << k;
  for (size_t n = 1; n <= 10; ++n) ASSERT_EQ(cluster.run(n % size, {"INCR", "count"}), ":" + std::to_string(n) + "\r\n");
  ASSERT_EQ(cluster.run(1, {"SET", "lock", "owner", "NX"}), "+OK\r\n");

  cluster.restart_all();
  ASSERT_TRUE(cluster.joined());
  ASSERT_TRUE(cluster.until([&] { return cluster.ready(0) && cluster.ready(1) && cluster.ready(2); })) << "the cluster never voted again";

  for (size_t at = 0; at < size; ++at) {
    for (size_t k = 0; k < keys; ++k)
      EXPECT_EQ(cluster.run(at, {"GET", "key:" + std::to_string(k)}, true), bulk("value " + std::to_string(k))) << "node " << at << ", key " << k;
    EXPECT_EQ(cluster.run(at, {"GET", "count"}, true), bulk("10")) << "node " << at;
    EXPECT_EQ(cluster.run(at, {"SET", "lock", "taken", "NX"}), "$-1\r\n") << "node " << at << " gave the lock twice";
    EXPECT_EQ(cluster.run(at, {"GET", "lock"}, true), bulk("owner")) << "node " << at;
  }
  EXPECT_EQ(cluster.run(2, {"INCR", "count"}), ":11\r\n");
}

// A plain read asks nobody else: it is answered from the node's own view. So
// a node that comes back with its store has its view back too, as a Valkey
// server has its keys once it has loaded them. Thirty seconds after it votes
// again is far longer than any fill of these keys may take. DBSIZE answers
// only from a whole view, so it shows the view was filled, not read through.
TEST(ClusterDurable, ANodeThatRestartsWithItsStoreAnswersPlainReadsFromIt) {
  Cluster cluster(63, 10, Acceptors::durable);
  ASSERT_TRUE(cluster.found());
  ASSERT_EQ(cluster.run(0, {"SET", "kept", "before"}), "+OK\r\n");
  ASSERT_EQ(cluster.run(1, {"RPUSH", "list", "a", "b", "c"}), ":3\r\n");
  cluster.down(2);
  cluster.nodes.start(2);
  ASSERT_TRUE(cluster.until([&] { return cluster.hosts[2] != nullptr; })) << "node 2 never came back";
  ASSERT_TRUE(cluster.joined());
  ASSERT_TRUE(cluster.until([&] { return cluster.ready(2); })) << "node 2 never voted again";
  (void)cluster.until([] { return false; }, 30s);
  EXPECT_EQ(cluster.run(2, {"GET", "kept"}), bulk("before"));
  EXPECT_EQ(cluster.run(2, {"LLEN", "list"}), ":3\r\n");
  EXPECT_EQ(cluster.run(2, {"DBSIZE"}), ":2\r\n");
}

// The same when every node stopped: each view comes back, every key, with
// the time each had left to live.
TEST(ClusterDurable, PlainReadsFindEveryKeyAfterARestartOfTheWholeCluster) {
  Cluster cluster(64, 10, Acceptors::durable);
  ASSERT_TRUE(cluster.found());
  constexpr size_t keys = 30;
  for (size_t k = 0; k < keys; ++k) ASSERT_EQ(cluster.run(k % size, {"SET", "key:" + std::to_string(k), "value " + std::to_string(k)}), "+OK\r\n") << k;
  ASSERT_EQ(cluster.run(1, {"SET", "brief", "value", "EX", "86400"}), "+OK\r\n");

  cluster.restart_all();
  ASSERT_TRUE(cluster.joined());
  ASSERT_TRUE(cluster.until([&] { return cluster.ready(0) && cluster.ready(1) && cluster.ready(2); })) << "the cluster never voted again";
  (void)cluster.until([] { return false; }, 30s);

  for (size_t at = 0; at < size; ++at) {
    EXPECT_EQ(cluster.run(at, {"DBSIZE"}), ":" + std::to_string(keys + 1) + "\r\n") << "node " << at;
    for (size_t k = 0; k < keys; ++k)
      EXPECT_EQ(cluster.run(at, {"GET", "key:" + std::to_string(k)}), bulk("value " + std::to_string(k))) << "node " << at << ", key " << k;
    const auto left = cluster.run(at, {"TTL", "brief"});
    ASSERT_GT(left.size(), 3u) << "node " << at;
    const long seconds = std::stol(left.substr(1));
    EXPECT_GT(seconds, 86000) << "node " << at << ": " << left;
    EXPECT_LE(seconds, 86400) << "node " << at << ": " << left;
  }
}

// What a store holds is what its node accepted, not what the cluster decided
// since. A node that was down while keys were made, changed and deleted
// answers plain reads with what was decided, never with what its disk kept.
TEST(ClusterDurable, ANodeThatMissedWritesWhileDownAnswersWithThemAfterItsRestart) {
  Cluster cluster(65, 10, Acceptors::durable);
  ASSERT_TRUE(cluster.found());
  ASSERT_EQ(cluster.run(0, {"SET", "changed", "old"}), "+OK\r\n");
  ASSERT_EQ(cluster.run(1, {"SET", "gone", "here"}), "+OK\r\n");
  ASSERT_EQ(cluster.run(2, {"SET", "same", "kept"}), "+OK\r\n");
  // Node 2 has the three on its disk before it stops.
  for (const auto* key : {"changed", "gone", "same"}) ASSERT_NE(cluster.run(2, {"GET", key}, true), "$-1\r\n") << key;
  cluster.down(2);
  ASSERT_EQ(cluster.run(0, {"SET", "changed", "new"}), "+OK\r\n");
  ASSERT_EQ(cluster.run(1, {"DEL", "gone"}), ":1\r\n");
  ASSERT_EQ(cluster.run(1, {"SET", "made", "later"}), "+OK\r\n");
  cluster.nodes.start(2);
  ASSERT_TRUE(cluster.until([&] { return cluster.hosts[2] != nullptr; })) << "node 2 never came back";
  ASSERT_TRUE(cluster.joined());
  ASSERT_TRUE(cluster.until([&] { return cluster.ready(2); })) << "node 2 never voted again";
  (void)cluster.until([] { return false; }, 30s);
  EXPECT_EQ(cluster.run(2, {"GET", "changed"}), bulk("new"));
  EXPECT_EQ(cluster.run(2, {"GET", "gone"}), "$-1\r\n");
  EXPECT_EQ(cluster.run(2, {"GET", "made"}), bulk("later"));
  EXPECT_EQ(cluster.run(2, {"GET", "same"}), bulk("kept"));
  EXPECT_EQ(cluster.run(2, {"DBSIZE"}), ":3\r\n");
}

}  // namespace
}  // namespace mimir::test
