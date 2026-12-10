//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

#pragma once

#include <boost/asio/io_context.hpp>
#include <boost/asio/post.hpp>
#include <deque>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "dannan/context.h"
#include "mimir/cluster/checkpoint_store.h"

// The fakes the Checkpointer's and the Restorer's tests share: a time that
// moves only when told, and a checkpoint store held in memory.
namespace mimir::cluster::test {

class StoodTime final : public dannan::contract::TimeSource {
 public:
  dannan::contract::TimePoint now() const noexcept override { return {}; }
};

// Dannan's Time port: each after() is held until the test fires it.
class HeldTime final : public dannan::Time {
 public:
  explicit HeldTime(boost::asio::io_context& io) : _io(io) {}
  dannan::contract::TimePoint now() const override { return {}; }
  uint64_t unix_ms() const override { return wall; }
  const dannan::contract::TimeSource& source() const override { return _source; }
  boost::asio::any_io_executor executor() const override { return _io.get_executor(); }
  void after(std::chrono::milliseconds delay, std::function<void()> fn) override {
    delays.push_back(delay);
    held.push_back(std::move(fn));
  }
  std::optional<dannan::TrueTime> true_time() const override { return std::nullopt; }

  // Posts every timer held so far.
  void fire() {
    auto due = std::move(held);
    held.clear();
    for (auto& fn : due) boost::asio::post(_io, std::move(fn));
  }

  uint64_t wall = 1'790'000'000'000ull;
  std::vector<std::chrono::milliseconds> delays;
  std::deque<std::function<void()>> held;

 private:
  boost::asio::io_context& _io;
  StoodTime _source;
};

// Writes are kept, but for the shards in `too_large`, or all refused with
// `refuse`; reads answer from `named`, the
// newest checkpoints by shard, or are refused with `refuse_converge` and
// `refuse_read`.
class FakeCheckpoints final : public CheckpointStore {
 public:
  void write(std::vector<CheckpointWrite> checkpoints, std::chrono::milliseconds deadline, boost::asio::any_io_executor executor, Written done) override {
    deadlines.push_back(deadline);
    CheckpointsWritten outcome;
    outcome.written = refuse.empty();
    outcome.why = refuse;
    if (outcome.written) {
      std::vector<CheckpointWrite> kept;
      for (auto& checkpoint : checkpoints) {
        if (too_large.contains(checkpoint.shard))
          outcome.too_large.push_back(checkpoint.shard);
        else
          kept.push_back(std::move(checkpoint));
      }
      writes.push_back(std::move(kept));
    }
    boost::asio::post(executor, [done = std::move(done), outcome] { done(outcome); });
  }

  void converge(size_t peers, std::chrono::milliseconds, boost::asio::any_io_executor executor, Converged done) override {
    peers_asked.push_back(peers);
    CheckpointsConverged outcome{refuse_converge.empty(), refuse_converge};
    boost::asio::post(executor, [done = std::move(done), outcome] { done(outcome); });
  }

  void read_shard(dannan::agree::Slot shard, std::chrono::milliseconds, boost::asio::any_io_executor executor, ShardRead done) override {
    shards_read.push_back(shard);
    ShardCheckpoints outcome;
    outcome.read = refuse_read.empty();
    outcome.why = refuse_read;
    if (outcome.read && named.contains(shard)) outcome.checkpoints = named.at(shard);
    boost::asio::post(executor, [done = std::move(done), outcome = std::move(outcome)] { done(outcome); });
  }

  std::string refuse;
  std::set<dannan::agree::Slot> too_large;
  std::vector<std::vector<CheckpointWrite>> writes;
  std::vector<std::chrono::milliseconds> deadlines;

  std::map<dannan::agree::Slot, std::vector<NodeCheckpoint>> named;
  std::string refuse_converge;
  std::string refuse_read;
  std::vector<size_t> peers_asked;
  std::vector<dannan::agree::Slot> shards_read;
};

inline dannan::identity::NodeId id_of(uint8_t seed) {
  dannan::identity::NodeId id;
  for (size_t i = 0; i < id.bytes.size(); ++i) id.bytes[i] = static_cast<uint8_t>(seed + i);
  return id;
}

}  // namespace mimir::cluster::test
