//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

#include <gtest/gtest.h>

#include <boost/asio/io_context.hpp>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "mimir/cluster/checkpoint.h"
#include "mimir/cluster/checkpointer.h"
#include "mimir/test/checkpoint_fakes.h"

// The Checkpointer against a fake store and a time that moves only when told
// (TODO/2026-12-08-checkpoints.md, "When a node checkpoints"; design tests 1
// and 7 at this level).
namespace mimir::cluster {
namespace {

namespace agree = dannan::agree;
namespace asio = boost::asio;

using test::FakeCheckpoints;
using test::HeldTime;
using test::id_of;

agree::Ballot ballot(uint64_t counter) { return agree::Ballot{counter, id_of(1), id_of(2)}; }

struct Bed {
  asio::io_context io;
  HeldTime time{io};
  FakeCheckpoints checkpoints;
  agree::MemoryStore store{io.get_executor(), true};
  std::set<agree::Slot> changed;
  CheckpointerSettings settings{std::chrono::milliseconds(1000), std::chrono::milliseconds(7000)};
  Checkpointer checkpointer{store,
                            [this] {
                              std::vector<agree::Slot> out(changed.begin(), changed.end());
                              changed.clear();
                              return out;
                            },
                            checkpoints,
                            time,
                            dannan::status::ScopedLogger(dannan::status::null_sink(), "checkpoints"),
                            settings};

  void run() {
    io.restart();
    io.run();
  }
  // `key` in database 0 of `shard` holds `value`, accepted at `counter`, and
  // the shard is marked changed as Space marks it.
  void put(agree::Slot shard, const std::string& key, const std::string& value, uint64_t counter) {
    agree::Held held;
    held.names = {name_of(0, key)};
    agree::AcceptorState state;
    state.promised = ballot(counter);
    state.accepted = ballot(counter);
    state.value = Bytes(value.begin(), value.end());
    state.has_value = true;
    held.states = {state};
    bool kept = false;
    store.keep(shard, held, [&kept](agree::AcceptorStore::Kept k) { kept = k.kept; });
    run();
    ASSERT_TRUE(kept);
    changed.insert(shard);
  }
  // One turn: the timer held fires, and everything it starts runs.
  void turn() {
    time.fire();
    run();
  }
};

TEST(ClusterCheckpointer, TheFirstTurnIsOneIntervalAway) {
  Bed bed;
  bed.checkpointer.start();
  ASSERT_EQ(bed.time.delays.size(), 1u);
  EXPECT_EQ(bed.time.delays[0], std::chrono::milliseconds(1000));
  EXPECT_TRUE(bed.checkpoints.writes.empty());
}

TEST(ClusterCheckpointer, AChangedShardIsWrittenInTheNextTurn) {
  Bed bed;
  bed.put(3, "k", "v", 9);
  bed.checkpointer.start();
  bed.turn();
  ASSERT_EQ(bed.checkpoints.writes.size(), 1u);
  ASSERT_EQ(bed.checkpoints.writes[0].size(), 1u);
  const auto& written = bed.checkpoints.writes[0][0];
  EXPECT_EQ(written.shard, 3u);
  EXPECT_EQ(written.names, 1u);
  EXPECT_EQ(written.highest, ballot(9));
  EXPECT_EQ(bed.checkpoints.deadlines[0], std::chrono::milliseconds(7000));
  // The bytes are the shard's whole state.
  const auto back = decode_checkpoint(written.bytes);
  ASSERT_TRUE(back);
  EXPECT_EQ(back->shard, 3u);
  ASSERT_EQ(back->held.names.size(), 1u);
  EXPECT_EQ(back->held.names[0], name_of(0, "k"));
  EXPECT_EQ(back->held.states[0].value, Bytes({'v'}));
  EXPECT_EQ(back->held.states[0].accepted, ballot(9));

  const auto status = bed.checkpointer.status();
  EXPECT_EQ(status.writes, 1u);
  EXPECT_EQ(status.checkpoints, 1u);
  EXPECT_EQ(status.failures, 0u);
  EXPECT_EQ(status.dirty, 0u);
  EXPECT_EQ(status.last_written_ms, bed.time.wall);
  // And the next turn is booked.
  EXPECT_EQ(bed.time.held.size(), 1u);
}

TEST(ClusterCheckpointer, ATurnWithNothingChangedWritesNothing) {
  Bed bed;
  bed.put(3, "k", "v", 9);
  bed.checkpointer.start();
  bed.turn();
  bed.turn();
  EXPECT_EQ(bed.checkpoints.writes.size(), 1u);
  EXPECT_EQ(bed.time.held.size(), 1u);
}

TEST(ClusterCheckpointer, EveryChangedShardGoesInOneWrite) {
  Bed bed;
  bed.put(5, "a", "1", 3);
  bed.put(1, "b", "2", 4);
  bed.put(2, "c", "3", 5);
  bed.checkpointer.start();
  bed.turn();
  ASSERT_EQ(bed.checkpoints.writes.size(), 1u);
  ASSERT_EQ(bed.checkpoints.writes[0].size(), 3u);
  EXPECT_EQ(bed.checkpoints.writes[0][0].shard, 1u);
  EXPECT_EQ(bed.checkpoints.writes[0][1].shard, 2u);
  EXPECT_EQ(bed.checkpoints.writes[0][2].shard, 5u);
}

// Design test 7.
TEST(ClusterCheckpointer, AFailedWriteKeepsItsShardsForTheNextTurn) {
  Bed bed;
  bed.put(3, "k", "v", 9);
  bed.checkpoints.refuse = "no majority of copies";
  bed.checkpointer.start();
  bed.turn();
  auto status = bed.checkpointer.status();
  EXPECT_EQ(status.failures, 1u);
  EXPECT_EQ(status.writes, 0u);
  EXPECT_EQ(status.dirty, 1u);
  EXPECT_EQ(status.last_error, "no majority of copies");
  EXPECT_FALSE(status.last_written_ms);

  // Nothing new changed, and the shard is written again.
  bed.checkpoints.refuse.clear();
  bed.turn();
  ASSERT_EQ(bed.checkpoints.writes.size(), 1u);
  EXPECT_EQ(bed.checkpoints.writes[0][0].shard, 3u);
  status = bed.checkpointer.status();
  EXPECT_EQ(status.failures, 1u);
  EXPECT_EQ(status.writes, 1u);
  EXPECT_EQ(status.dirty, 0u);
  EXPECT_TRUE(status.last_error.empty());
}

// A shard past the store's largest object does not hold the others back, and
// is not written again until it changes.
TEST(ClusterCheckpointer, AShardTooLargeIsCountedAndWaitsForItsNextChange) {
  Bed bed;
  bed.put(3, "k", "v", 9);
  bed.put(4, "big", "v", 9);
  bed.checkpoints.too_large = {4};
  bed.checkpointer.start();
  bed.turn();
  ASSERT_EQ(bed.checkpoints.writes.size(), 1u);
  ASSERT_EQ(bed.checkpoints.writes[0].size(), 1u);
  EXPECT_EQ(bed.checkpoints.writes[0][0].shard, 3u);
  auto status = bed.checkpointer.status();
  EXPECT_EQ(status.writes, 1u);
  EXPECT_EQ(status.checkpoints, 1u);
  EXPECT_EQ(status.dirty, 0u);
  EXPECT_EQ(status.too_large, 1u);

  bed.turn();
  EXPECT_EQ(bed.checkpoints.writes.size(), 1u);

  // It shrinks, and is kept.
  bed.checkpoints.too_large.clear();
  bed.put(4, "big", "", 10);
  bed.turn();
  ASSERT_EQ(bed.checkpoints.writes.size(), 2u);
  ASSERT_EQ(bed.checkpoints.writes[1].size(), 1u);
  EXPECT_EQ(bed.checkpoints.writes[1][0].shard, 4u);
  status = bed.checkpointer.status();
  EXPECT_EQ(status.checkpoints, 2u);
  EXPECT_EQ(status.too_large, 0u);
}

TEST(ClusterCheckpointer, AStoreNotReadyWritesNothingAndLosesNoChange) {
  asio::io_context io;
  HeldTime time{io};
  FakeCheckpoints checkpoints;
  agree::MemoryStore store{io.get_executor(), false};
  std::vector<agree::Slot> changed{4};
  size_t asked = 0;
  Checkpointer checkpointer{store,
                            [&] {
                              ++asked;
                              return std::exchange(changed, {});
                            },
                            checkpoints, time, dannan::status::ScopedLogger(dannan::status::null_sink(), "checkpoints")};
  checkpointer.start();
  time.fire();
  io.run();
  EXPECT_TRUE(checkpoints.writes.empty());
  // The changed shards stay where they were marked.
  EXPECT_EQ(asked, 0u);
  store.set_ready();
  time.fire();
  io.restart();
  io.run();
  ASSERT_EQ(checkpoints.writes.size(), 1u);
  EXPECT_EQ(checkpoints.writes[0][0].shard, 4u);
  EXPECT_EQ(checkpoints.writes[0][0].names, 0u);
}

TEST(ClusterCheckpointer, NothingRunsAfterStop) {
  Bed bed;
  bed.put(3, "k", "v", 9);
  bed.checkpointer.start();
  bed.checkpointer.stop();
  bed.turn();
  EXPECT_TRUE(bed.checkpoints.writes.empty());
  EXPECT_TRUE(bed.time.held.empty());
}

TEST(ClusterCheckpointer, AWriteInFlightAtStopCompletesIntoNothing) {
  Bed bed;
  bed.put(3, "k", "v", 9);
  bed.checkpointer.start();
  // The turn runs as far as the write, whose completion is posted, not run.
  bed.time.fire();
  bed.io.restart();
  while (bed.checkpoints.writes.empty() && bed.io.run_one() > 0) {
  }
  ASSERT_EQ(bed.checkpoints.writes.size(), 1u);
  bed.checkpointer.stop();
  bed.run();
  EXPECT_EQ(bed.checkpointer.status().writes, 0u);
  EXPECT_TRUE(bed.time.held.empty());
}

}  // namespace
}  // namespace mimir::cluster
