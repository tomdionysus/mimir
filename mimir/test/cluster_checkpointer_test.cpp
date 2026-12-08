//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

#include <gtest/gtest.h>

#include <boost/asio/io_context.hpp>
#include <boost/asio/post.hpp>
#include <deque>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "mimir/cluster/checkpoint.h"
#include "mimir/cluster/checkpointer.h"

// The Checkpointer against a fake store and a time that moves only when told
// (TODO/2026-12-08-checkpoints.md, "When a node checkpoints"; design tests 1
// and 7 at this level).
namespace mimir::cluster {
namespace {

namespace agree = dannan::agree;
namespace asio = boost::asio;

class StoodTime final : public dannan::contract::TimeSource {
 public:
  dannan::contract::TimePoint now() const noexcept override { return {}; }
};

// Dannan's Time port: each after() is held until the test fires it.
class HeldTime final : public dannan::Time {
 public:
  explicit HeldTime(asio::io_context& io) : _io(io) {}
  dannan::contract::TimePoint now() const override { return {}; }
  uint64_t unix_ms() const override { return wall; }
  const dannan::contract::TimeSource& source() const override { return _source; }
  asio::any_io_executor executor() const override { return _io.get_executor(); }
  void after(std::chrono::milliseconds delay, std::function<void()> fn) override {
    delays.push_back(delay);
    held.push_back(std::move(fn));
  }
  std::optional<dannan::TrueTime> true_time() const override { return std::nullopt; }

  // Posts every timer held so far.
  void fire() {
    auto due = std::move(held);
    held.clear();
    for (auto& fn : due) asio::post(_io, std::move(fn));
  }

  uint64_t wall = 1'790'000'000'000ull;
  std::vector<std::chrono::milliseconds> delays;
  std::deque<std::function<void()>> held;

 private:
  asio::io_context& _io;
  StoodTime _source;
};

class FakeCheckpoints final : public CheckpointStore {
 public:
  void write(std::vector<CheckpointWrite> checkpoints, std::chrono::milliseconds deadline, asio::any_io_executor executor, Written done) override {
    deadlines.push_back(deadline);
    CheckpointsWritten outcome;
    outcome.written = refuse.empty();
    outcome.why = refuse;
    if (outcome.written) writes.push_back(std::move(checkpoints));
    asio::post(executor, [done = std::move(done), outcome] { done(outcome); });
  }

  std::string refuse;
  std::vector<std::vector<CheckpointWrite>> writes;
  std::vector<std::chrono::milliseconds> deadlines;
};

dannan::identity::NodeId id_of(uint8_t seed) {
  dannan::identity::NodeId id;
  for (size_t i = 0; i < id.bytes.size(); ++i) id.bytes[i] = static_cast<uint8_t>(seed + i);
  return id;
}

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
