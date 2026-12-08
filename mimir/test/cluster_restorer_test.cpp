//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

#include <gtest/gtest.h>

#include <boost/asio/io_context.hpp>
#include <string>
#include <utility>
#include <vector>

#include "mimir/cluster/checkpoint.h"
#include "mimir/cluster/restorer.h"
#include "mimir/test/checkpoint_fakes.h"

// The merge and the Restorer against a fake store and a time that moves only
// when told (TODO/2026-12-08-checkpoints.md, "When a node restores").
namespace mimir::cluster {
namespace {

namespace agree = dannan::agree;
namespace asio = boost::asio;

using test::FakeCheckpoints;
using test::HeldTime;
using test::id_of;

agree::Ballot ballot(uint64_t counter, uint8_t node = 1) { return agree::Ballot{counter, id_of(node), id_of(node)}; }

agree::AcceptorState state_of(const std::string& value, const agree::Ballot& promised, const agree::Ballot& accepted) {
  agree::AcceptorState state;
  state.promised = promised;
  state.accepted = accepted;
  state.value = Bytes(value.begin(), value.end());
  state.has_value = true;
  return state;
}

// Node `node`'s checkpoint of `shard`: each key at its value and ballot.
NodeCheckpoint from(uint8_t node, agree::Slot shard, std::vector<std::pair<std::string, agree::AcceptorState>> keys, agree::Ballot floor = {}) {
  NodeCheckpoint out;
  out.node = id_of(node);
  out.checkpoint.shard = shard;
  out.checkpoint.held.floor = floor;
  for (auto& [key, state] : keys) {
    out.checkpoint.held.names.push_back(name_of(0, key));
    out.checkpoint.held.states.push_back(std::move(state));
  }
  return out;
}

const agree::AcceptorState* find(const agree::Held& held, const std::string& key) {
  const auto name = name_of(0, key);
  for (size_t i = 0; i < held.names.size(); ++i)
    if (held.names[i] == name) return &held.states[i];
  return nullptr;
}

Bytes bytes(const std::string& s) { return Bytes(s.begin(), s.end()); }

TEST(ClusterRestorer, EachNameTakesTheHighestAcceptedState) {
  const auto merged = merge_checkpoints({
      from(1, 3, {{"a", state_of("old", ballot(4), ballot(4))}, {"b", state_of("b1", ballot(9), ballot(9))}}),
      from(2, 3, {{"a", state_of("new", ballot(6), ballot(6))}, {"c", state_of("c2", ballot(2), ballot(2))}}),
  });
  ASSERT_EQ(merged.names.size(), 3u);
  ASSERT_EQ(merged.states.size(), 3u);
  EXPECT_EQ(find(merged, "a")->value, bytes("new"));
  EXPECT_EQ(find(merged, "b")->value, bytes("b1"));
  EXPECT_EQ(find(merged, "c")->value, bytes("c2"));
}

TEST(ClusterRestorer, AnAcceptedTieGoesToTheHigherNode) {
  const auto at = ballot(5);
  const auto low_first = merge_checkpoints({from(3, 0, {{"k", state_of("low", at, at)}}), from(7, 0, {{"k", state_of("high", at, at)}})});
  const auto high_first = merge_checkpoints({from(7, 0, {{"k", state_of("high", at, at)}}), from(3, 0, {{"k", state_of("low", at, at)}})});
  EXPECT_EQ(find(low_first, "k")->value, bytes("high"));
  EXPECT_EQ(find(high_first, "k")->value, bytes("high"));
}

// A promise is never below what was accepted, and nothing of a delta or a
// summary survives: values are whole.
TEST(ClusterRestorer, AMergedStateIsWholeAndPromisedAtLeastItsAccepted) {
  auto state = state_of("v", ballot(2), ballot(8));
  state.summary = bytes("stale");
  state.delta = bytes("delta");
  state.base = ballot(1);
  const auto merged = merge_checkpoints({from(1, 0, {{"k", state}})});
  const auto* got = find(merged, "k");
  ASSERT_NE(got, nullptr);
  EXPECT_EQ(got->promised, ballot(8));
  EXPECT_EQ(got->accepted, ballot(8));
  EXPECT_TRUE(got->summary.empty());
  EXPECT_FALSE(got->delta.has_value());
  EXPECT_EQ(got->base, agree::Ballot{});
  EXPECT_TRUE(got->has_value);
}

TEST(ClusterRestorer, TheFloorIsTheHighestAndTheSlotRecordTheMostPromised) {
  auto one = from(1, 0, {}, ballot(3));
  auto two = from(2, 0, {}, ballot(9));
  auto three = from(3, 0, {}, ballot(5));
  one.checkpoint.held.slot.promised = ballot(4);
  one.checkpoint.held.slot.served = agree::ReplicaSet::of({id_of(1)}, 1);
  two.checkpoint.held.slot.promised = ballot(7);
  two.checkpoint.held.slot.served = agree::ReplicaSet::of({id_of(1), id_of(2)}, 2);
  three.checkpoint.held.slot.promised = ballot(7);
  three.checkpoint.held.slot.served = agree::ReplicaSet::of({id_of(1), id_of(2), id_of(3)}, 3);
  const auto merged = merge_checkpoints({one, two, three});
  EXPECT_EQ(merged.floor, ballot(9));
  EXPECT_EQ(merged.slot.promised, ballot(7));
  ASSERT_TRUE(merged.slot.served);
  EXPECT_EQ(merged.slot.served->version, 3u);
}

struct Bed {
  asio::io_context io;
  HeldTime time{io};
  FakeCheckpoints checkpoints;
  agree::MemoryStore store{io.get_executor(), false};
  RestorerSettings settings{std::chrono::milliseconds(60000), std::chrono::milliseconds(1000)};
  Restorer restorer{store, 4, checkpoints, 2, time, dannan::status::ScopedLogger(dannan::status::null_sink(), "restore"), settings};
  int done = 0;

  void run() {
    io.restart();
    io.run();
  }
  void start() {
    restorer.run([this] { ++done; });
    run();
  }
  // Fires every timer held, and runs what they start.
  void fire() {
    time.fire();
    run();
  }
  agree::Held held(agree::Slot shard) {
    agree::Held out;
    store.load(shard, {}, true, true, [&out](agree::Held h) { out = std::move(h); });
    run();
    return out;
  }
};

TEST(ClusterRestorer, EveryShardIsMergedAndKeptThenDoneIsPostedOnce) {
  Bed bed;
  bed.checkpoints.named[1] = {from(1, 1, {{"a", state_of("one", ballot(3), ballot(3))}}), from(2, 1, {{"a", state_of("two", ballot(4), ballot(4))}})};
  bed.checkpoints.named[3] = {from(2, 3, {{"b", state_of("bee", ballot(2), ballot(2))}})};
  bed.start();
  ASSERT_EQ(bed.checkpoints.peers_asked, std::vector<size_t>{2});
  EXPECT_EQ(bed.checkpoints.shards_read, (std::vector<agree::Slot>{0, 1, 2, 3}));
  EXPECT_EQ(bed.done, 0);
  ASSERT_EQ(bed.time.delays, std::vector<std::chrono::milliseconds>{std::chrono::milliseconds(0)});
  bed.fire();
  EXPECT_EQ(bed.done, 1);
  bed.fire();
  EXPECT_EQ(bed.done, 1);

  const auto one = bed.held(1);
  ASSERT_NE(find(one, "a"), nullptr);
  EXPECT_EQ(find(one, "a")->value, bytes("two"));
  const auto three = bed.held(3);
  ASSERT_NE(find(three, "b"), nullptr);
  EXPECT_EQ(find(three, "b")->value, bytes("bee"));
  EXPECT_TRUE(bed.held(0).names.empty());
  EXPECT_TRUE(bed.held(2).names.empty());
  // The store is left for the caller to set ready.
  EXPECT_FALSE(bed.store.ready());
}

// The store's one floor is the last kept: it ends at the highest any
// checkpoint carried, even when an earlier shard carried it.
TEST(ClusterRestorer, TheStoreEndsAtTheHighestFloor) {
  Bed bed;
  bed.checkpoints.named[0] = {from(1, 0, {{"a", state_of("x", ballot(1), ballot(1))}}, ballot(20))};
  bed.checkpoints.named[2] = {from(1, 2, {{"b", state_of("y", ballot(1), ballot(1))}}, ballot(5))};
  bed.start();
  bed.fire();
  ASSERT_EQ(bed.done, 1);
  EXPECT_EQ(bed.held(2).floor, ballot(20));
  EXPECT_EQ(bed.held(0).floor, ballot(20));
}

TEST(ClusterRestorer, AFailedConvergeIsTriedAgainUntilItSucceeds) {
  Bed bed;
  bed.checkpoints.refuse_converge = "not caught up";
  bed.checkpoints.named[0] = {from(1, 0, {{"a", state_of("x", ballot(1), ballot(1))}})};
  bed.start();
  EXPECT_TRUE(bed.checkpoints.shards_read.empty());
  ASSERT_EQ(bed.time.delays, std::vector<std::chrono::milliseconds>{std::chrono::milliseconds(1000)});
  bed.fire();
  EXPECT_EQ(bed.checkpoints.peers_asked.size(), 2u);
  EXPECT_EQ(bed.done, 0);
  bed.checkpoints.refuse_converge.clear();
  bed.fire();
  EXPECT_EQ(bed.checkpoints.peers_asked.size(), 3u);
  bed.fire();
  EXPECT_EQ(bed.done, 1);
  ASSERT_NE(find(bed.held(0), "a"), nullptr);
}

// A shard that cannot be read starts the restore again from a fresh view.
TEST(ClusterRestorer, AFailedReadStartsAgainFromConverging) {
  Bed bed;
  bed.checkpoints.refuse_read = "an object is missing";
  bed.start();
  EXPECT_EQ(bed.checkpoints.shards_read, std::vector<agree::Slot>{0});
  EXPECT_EQ(bed.done, 0);
  bed.checkpoints.refuse_read.clear();
  bed.fire();
  EXPECT_EQ(bed.checkpoints.peers_asked.size(), 2u);
  EXPECT_EQ(bed.checkpoints.shards_read, (std::vector<agree::Slot>{0, 0, 1, 2, 3}));
  bed.fire();
  EXPECT_EQ(bed.done, 1);
}

TEST(ClusterRestorer, NothingRunsAfterStop) {
  Bed bed;
  bed.checkpoints.refuse_converge = "not caught up";
  bed.start();
  bed.restorer.stop();
  bed.checkpoints.refuse_converge.clear();
  bed.fire();
  bed.fire();
  EXPECT_EQ(bed.checkpoints.peers_asked.size(), 1u);
  EXPECT_EQ(bed.done, 0);
}

TEST(ClusterRestorer, AStepInFlightAtStopCompletesIntoNothing) {
  Bed bed;
  bed.checkpoints.named[0] = {from(1, 0, {{"a", state_of("x", ballot(1), ballot(1))}})};
  bed.restorer.run([&bed] { ++bed.done; });
  bed.restorer.stop();
  bed.run();
  bed.fire();
  EXPECT_TRUE(bed.checkpoints.shards_read.empty());
  EXPECT_EQ(bed.done, 0);
  EXPECT_TRUE(bed.held(0).names.empty());
}

}  // namespace
}  // namespace mimir::cluster
