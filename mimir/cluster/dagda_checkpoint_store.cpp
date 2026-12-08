//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

#include "mimir/cluster/dagda_checkpoint_store.h"

#include <boost/asio/post.hpp>
#include <stdexcept>
#include <utility>

#include "mimir/cluster/checkpoint.h"

namespace mimir::cluster {

struct DagdaCheckpointStore::Turn {
  std::vector<CheckpointWrite> checkpoints;
  std::vector<dagda::store::ObjectId> ids;
  dannan::contract::TimePoint until;
  boost::asio::any_io_executor executor;
  Written done;

  // Ends the turn. Every call is from a completion already posted to the
  // caller's executor, or posts itself.
  void finish(bool written, std::string why) { done(CheckpointsWritten{written, std::move(why)}); }
};

DagdaCheckpointStore::DagdaCheckpointStore(dagda::Context& store, dannan::identity::NodeId self, dannan::Time& time)
    : _store(store), _self(self), _time(time) {}

void DagdaCheckpointStore::write(std::vector<CheckpointWrite> checkpoints, std::chrono::milliseconds deadline, boost::asio::any_io_executor executor,
                                 Written done) {
  auto turn = std::make_shared<Turn>();
  turn->checkpoints = std::move(checkpoints);
  turn->until = _time.now() + deadline;
  turn->executor = executor;
  turn->done = std::move(done);
  // Hop onto the caller's executor first, so no completion is ever inline.
  boost::asio::post(executor, [this, turn] {
    bool opened = false;
    {
      dannan::contract::Lock lock(_mutex);
      opened = _space.has_value();
    }
    if (!opened) return open(turn);
    put(turn, 0);
  });
}

std::optional<std::chrono::milliseconds> DagdaCheckpointStore::left(const Turn& turn) const {
  const auto now = _time.now();
  if (now >= turn.until) return std::nullopt;
  const auto rest = std::chrono::duration_cast<std::chrono::milliseconds>(turn.until - now);
  if (rest.count() <= 0) return std::nullopt;
  return rest;
}

void DagdaCheckpointStore::open(std::shared_ptr<Turn> turn) {
  const auto rest = left(*turn);
  if (!rest) return turn->finish(false, "the deadline passed opening " + std::string(checkpoint_space));
  _store.registers().open(checkpoint_space, dagda::Context::Registers::defaults(), *rest, turn->executor, [this, turn](dagda::SpaceOpened opened) {
    if (!opened.opened) return turn->finish(false, "opening " + std::string(checkpoint_space) + ": " + opened.why);
    {
      dannan::contract::Lock lock(_mutex);
      _space = opened.space;
    }
    put(turn, 0);
  });
}

// One object at a time: a turn's bytes are already in memory, and the commit
// waits for every one of them whatever the order.
void DagdaCheckpointStore::put(std::shared_ptr<Turn> turn, size_t next) {
  if (next == turn->checkpoints.size()) return commit(turn);
  const auto rest = left(*turn);
  if (!rest) return turn->finish(false, "the deadline passed writing checkpoints");
  dagda::store::WriteOptions options;
  options.ack_level = dagda::store::Durability::replicated;
  const auto shard = turn->checkpoints[next].shard;
  try {
    _store.objects().write(std::move(turn->checkpoints[next].bytes), options, *rest, turn->executor,
                           [this, turn, next, shard](dagda::store::WriteEvidence evidence) {
                             if (!evidence.met)
                               return turn->finish(false, "shard " + std::to_string(shard) + "'s checkpoint is on " + std::to_string(evidence.acknowledged()) +
                                                              " of the " + std::to_string(evidence.sought) + " copies it needs");
                             turn->ids.push_back(evidence.id);
                             put(turn, next + 1);
                           });
  } catch (const std::exception& e) {
    // Bytes past Dagda's largest object (its extent): this shard cannot be
    // checkpointed whole, and no turn will manage it until it shrinks.
    boost::asio::post(turn->executor, [turn, shard, why = std::string(e.what())] {
      turn->finish(false, "shard " + std::to_string(shard) + "'s checkpoint is refused: " + why);
    });
  }
}

void DagdaCheckpointStore::commit(std::shared_ptr<Turn> turn) {
  const auto rest = left(*turn);
  if (!rest) return turn->finish(false, "the deadline passed naming checkpoints");
  dagda::heads::SpaceId names;
  {
    dannan::contract::Lock lock(_mutex);
    names = *_space;
  }
  const uint64_t now = _time.unix_ms();
  std::vector<dagda::heads::RegisterOp> ops;
  ops.reserve(turn->checkpoints.size());
  for (size_t i = 0; i < turn->checkpoints.size(); ++i) {
    const auto& written = turn->checkpoints[i];
    ops.push_back(
        dagda::heads::RegisterOp::put(checkpoint_key(_self, written.shard), encode(CheckpointHead{written.highest, written.names, now}), {turn->ids[i]}));
  }
  _store.registers().commit(names, std::move(ops), *rest, turn->executor, [turn](dagda::RegisterEvidence evidence) {
    if (!evidence.mutation.finished) return turn->finish(false, "naming checkpoints: " + evidence.mutation.why);
    turn->finish(true, {});
  });
}

}  // namespace mimir::cluster
