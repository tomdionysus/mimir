//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

// The restart rule (the design's step 6): a node that lost its acceptors votes
// again only once no vote it forgot can matter, on the simulated cluster of
// sim_cluster.h.

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "dannan/agree/wire.h"
#include "dannan/net/codec.h"
#include "mimir/test/sim_cluster.h"

namespace mimir::test {
namespace {

using namespace simulated;

// A commit needs two nodes of three, so it may stand on the node that then
// loses its memory and one other. The two keys are each missed by a different
// peer, so whichever peer the restarted node asks for names, one of them is a
// name that peer never saw. It must hold both before it votes: with the only
// other holder cut off, its vote would otherwise say a kept write never was.
TEST(ClusterRecovery, AWriteAPeerMissedIsStillHeldAfterTheNodeThatTookItRestarts) {
  Cluster cluster(51);
  ASSERT_TRUE(cluster.found());
  for (const size_t missing : {0, 1}) {
    const auto key = "missed:" + std::to_string(missing);
    cluster.nodes.network().partition({{missing}, {1 - missing, 2}});
    ASSERT_EQ(cluster.run(2, {"SET", key, "kept", "NX"}), "+OK\r\n");
    cluster.nodes.network().heal();
    ASSERT_TRUE(cluster.joined());
    ASSERT_FALSE(cluster.holds_value(missing, key)) << "the scene is not set: node " << missing << " holds " << key;
    ASSERT_TRUE(cluster.holds_value(1 - missing, key)) << "the scene is not set";
  }
  cluster.restart(2);
  ASSERT_TRUE(cluster.joined());
  ASSERT_TRUE(cluster.until([&] { return cluster.ready(2); })) << "node 2 never caught up";
  for (const size_t missing : {0, 1}) {
    const auto key = "missed:" + std::to_string(missing);
    EXPECT_TRUE(cluster.holds_value(2, key)) << key;
    cluster.nodes.network().partition({{1 - missing}, {missing, 2}});
    EXPECT_EQ(cluster.run(2, {"SET", key, "taken twice", "NX"}), "$-1\r\n") << key;
    EXPECT_EQ(cluster.run(2, {"GET", key}, true), bulk("kept")) << key;
    cluster.nodes.network().heal();
    ASSERT_TRUE(cluster.joined());
  }
}

// A name a peer has only promised may still take the accept it promised, late,
// and count with the one the restarted node forgot. So it is caught up like
// any other: read above that promise, which then refuses the accept.
TEST(ClusterRecovery, ANameAPeerHasOnlyPromisedIsCaughtUp) {
  Cluster cluster(52);
  ASSERT_TRUE(cluster.found());
  const std::string key = "promised";
  // Node 0 hears no answer: its prepares are promised and nothing is accepted.
  cluster.nodes.network().block(1, 0);
  cluster.nodes.network().block(2, 0);
  ASSERT_EQ(cluster.run(0, {"SET", key, "v"}).substr(0, 1), "-");
  cluster.nodes.network().heal();
  ASSERT_TRUE(cluster.joined());
  const auto promised = cluster.held(1, key);
  ASSERT_TRUE(promised && promised->promised > agree::Ballot{} && !promised->has_value) << "the scene is not set";
  cluster.restart(2);
  ASSERT_TRUE(cluster.joined());
  ASSERT_TRUE(cluster.until([&] { return cluster.ready(2); })) << "node 2 never caught up";
  const auto caught = cluster.held(2, key);
  ASSERT_TRUE(caught) << "node 2 knows nothing of the name";
  EXPECT_TRUE(caught->promised > promised->promised);
  EXPECT_TRUE(cluster.held(1, key)->promised > promised->promised) << "node 1 would still take the late accept";
}

// A proposer still preparing when a node restarts may count a promise that
// node forgot. It does not vote until every such proposer's deadline has
// passed: ten seconds, a catch-up's own read.
TEST(ClusterRecovery, ANodeDoesNotVoteUntilEveryEarlierProposerHasGivenUp) {
  Cluster cluster(53);
  ASSERT_TRUE(cluster.found());
  ASSERT_EQ(cluster.run(0, {"SET", "k", "v"}), "+OK\r\n");
  cluster.restart(2);
  const auto started = cluster.world.now_ms();
  ASSERT_TRUE(cluster.until([&] { return cluster.ready(2); })) << "node 2 never caught up";
  EXPECT_GT(cluster.world.now_ms() - started, 10'000u);
  EXPECT_EQ(cluster.run(2, {"GET", "k"}, true), bulk("v"));
}

// How many entries of a record's bytes are kept for ever: the one that says
// what the record has dropped (0.2.2), known by the issue time 0.2.1 never
// finds old.
size_t bars_in(const std::optional<agree::AcceptorState>& state) {
  if (!state || !state->value) return 0;
  dannan::net::Writer out;
  out.u64(std::numeric_limits<uint64_t>::max() - 120'000);
  const auto mark = out.take();
  size_t found = 0;
  for (auto at = state->value->begin();; ++at, ++found) {
    at = std::search(at, state->value->end(), mark.begin(), mark.end());
    if (at == state->value->end()) return found;
  }
}

// What a record has dropped is the record's, not a node's: one that lost its
// memory catches up with it, and its own writes carry it on.
TEST(ClusterRecovery, ARestartedNodeHoldsWhatARecordHasDropped) {
  Cluster cluster(54);
  ASSERT_TRUE(cluster.found());
  const std::string key = "n";
  ASSERT_EQ(cluster.run(0, {"INCR", key}), ":1\r\n");
  for (const auto& host : cluster.hosts) host->clock.step(121'000);
  ASSERT_EQ(cluster.run(1, {"INCR", key}), ":2\r\n");
  ASSERT_EQ(bars_in(cluster.held(1, key)), 1u);
  cluster.restart(2);
  ASSERT_TRUE(cluster.joined());
  ASSERT_TRUE(cluster.until([&] { return cluster.ready(2); })) << "node 2 never caught up";
  const auto caught = cluster.held(2, key);
  EXPECT_EQ(bars_in(caught), 1u);
  EXPECT_TRUE(caught && caught->value == cluster.held(1, key)->value);
  // Its clocks started again at the world's: the others' 121 s, and 121 more.
  cluster.hosts[2]->clock.step(242'000);
  ASSERT_EQ(cluster.run(2, {"INCR", key}), ":3\r\n");
  EXPECT_EQ(bars_in(cluster.held(2, key)), 1u);
}

// The first `count` keys of `prefix` that one shard holds.
std::vector<std::string> keys_of_one_shard(const std::string& prefix, size_t count) {
  std::vector<std::string> keys;
  for (size_t i = 0; keys.size() < count; ++i) {
    auto key = prefix + std::to_string(i);
    if (cluster::shard_of(key, shards) == 0) keys.push_back(std::move(key));
  }
  return keys;
}

// Background work always makes progress (law 2): a shard that takes longer to
// read than one read is given is caught up a part at a time, each part kept
// when a later one fails, and the node votes again.
TEST(ClusterRecovery, AShardThatNeedsMoreThanOneDeadlineIsCaughtUp) {
  Cluster cluster(55);
  ASSERT_TRUE(cluster.found());
  const auto keys = keys_of_one_shard("slow:", 150);
  for (const auto& key : keys) ASSERT_EQ(cluster.run(0, {"SET", key, "v"}), "+OK\r\n");
  // The way to node 2 carries the values it asks for one after another, one
  // each 100 ms: the shard's take 15 s, and a read is given 10 s.
  auto& network = cluster.nodes.network();
  const auto values = network.hold({dannan::net::message::agree_fetch, sim::SimNetwork::Leg::answer, std::nullopt, size_t{2}});
  size_t carried = 0;
  std::function<void()> carry = [&] {
    carried += network.release(values, 1);
    cluster.world.after(100, [&] { carry(); });
  };
  carry();
  cluster.restart(2);
  const auto started = cluster.world.now_ms();
  ASSERT_TRUE(cluster.until([&] { return cluster.ready(2); }, 600s)) << "node 2 never caught up; " << carried << " values carried";
  EXPECT_GE(carried, keys.size()) << "the scene is not set: values reached node 2 another way";
  EXPECT_GT(cluster.world.now_ms() - started, 10'000u) << "the scene is not set: one read was enough";
  for (const auto& key : keys) EXPECT_TRUE(cluster.holds_value(2, key)) << key;
}

// One change names at most 4096 registers (Dannan's max_names), and a shard
// may hold any number of keys.
TEST(ClusterRecovery, AShardOfMoreNamesThanOneChangeMayHoldIsCaughtUp) {
  Cluster cluster(56);
  ASSERT_TRUE(cluster.found());
  const auto keys = keys_of_one_shard("many:", agree::max_names + 100);
  for (const auto& key : keys) ASSERT_EQ(cluster.run(0, {"SET", key, "v"}), "+OK\r\n");
  cluster.restart(2);
  ASSERT_TRUE(cluster.until([&] { return cluster.ready(2); }, 600s)) << "node 2 never caught up";
  size_t held = 0;
  for (const auto& key : keys) held += cluster.holds_value(2, key) ? 1 : 0;
  EXPECT_EQ(held, keys.size());
}

}  // namespace
}  // namespace mimir::test
