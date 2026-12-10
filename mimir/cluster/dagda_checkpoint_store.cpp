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
  // Those that fit, and the shards of those that do not.
  std::vector<CheckpointWrite> checkpoints;
  std::vector<dannan::agree::Slot> too_large;
  std::vector<dagda::store::ObjectId> ids;
  dannan::contract::TimePoint until;
  boost::asio::any_io_executor executor;
  Written done;

  // Ends the turn. Every call is from a completion already posted to the
  // caller's executor, or posts itself.
  void finish(bool written, std::string why) {
    done(CheckpointsWritten{written, std::move(why), written ? std::move(too_large) : std::vector<dannan::agree::Slot>{}});
  }
};

DagdaCheckpointStore::DagdaCheckpointStore(dagda::Context& store, dannan::identity::NodeId self, dannan::Time& time, size_t largest)
    : _store(store), _self(self), _time(time), _largest(largest) {}

void DagdaCheckpointStore::write(std::vector<CheckpointWrite> checkpoints, std::chrono::milliseconds deadline, boost::asio::any_io_executor executor,
                                 Written done) {
  auto turn = std::make_shared<Turn>();
  for (auto& checkpoint : checkpoints) {
    if (checkpoint.bytes.size() > _largest)
      turn->too_large.push_back(checkpoint.shard);
    else
      turn->checkpoints.push_back(std::move(checkpoint));
  }
  turn->until = _time.now() + deadline;
  turn->executor = executor;
  turn->done = std::move(done);
  with_space(deadline, executor, [this, turn](std::optional<dagda::heads::SpaceId> opened, std::string why) {
    if (!opened) return turn->finish(false, why);
    if (turn->checkpoints.empty()) return turn->finish(true, {});
    put(turn, 0);
  });
}

std::optional<std::chrono::milliseconds> DagdaCheckpointStore::left(dannan::contract::TimePoint until) const {
  const auto now = _time.now();
  if (now >= until) return std::nullopt;
  const auto rest = std::chrono::duration_cast<std::chrono::milliseconds>(until - now);
  if (rest.count() <= 0) return std::nullopt;
  return rest;
}

void DagdaCheckpointStore::with_space(std::chrono::milliseconds deadline, boost::asio::any_io_executor executor,
                                      std::function<void(std::optional<dagda::heads::SpaceId>, std::string)> then) {
  // Hop onto the caller's executor first, so no completion is ever inline.
  boost::asio::post(executor, [this, deadline, executor, then = std::move(then)] {
    std::optional<dagda::heads::SpaceId> held;
    {
      dannan::contract::Lock lock(_mutex);
      held = _space;
    }
    if (held) return then(held, {});
    _store.registers().open(checkpoint_space, dagda::Context::Registers::defaults(), deadline, executor, [this, then](dagda::SpaceOpened opened) {
      if (!opened.opened) return then(std::nullopt, "opening " + std::string(checkpoint_space) + ": " + opened.why);
      {
        dannan::contract::Lock lock(_mutex);
        _space = opened.space;
      }
      then(opened.space, {});
    });
  });
}

// One object at a time: a turn's bytes are already in memory, and the commit
// waits for every one of them whatever the order.
void DagdaCheckpointStore::put(std::shared_ptr<Turn> turn, size_t next) {
  if (next == turn->checkpoints.size()) return commit(turn);
  const auto rest = left(turn->until);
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
    boost::asio::post(turn->executor, [turn, shard, why = std::string(e.what())] {
      turn->finish(false, "shard " + std::to_string(shard) + "'s checkpoint is refused: " + why);
    });
  }
}

void DagdaCheckpointStore::commit(std::shared_ptr<Turn> turn) {
  const auto rest = left(turn->until);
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

struct DagdaCheckpointStore::Listing {
  size_t peers = 0;
  dannan::contract::TimePoint until;
  boost::asio::any_io_executor executor;
  Converged done;
  dagda::heads::SpaceId space;
  dagda::heads::HeadIdentity at;
  dannan::sched::Cursor<std::string> from;
  Named named;
};

void DagdaCheckpointStore::converge(size_t peers, std::chrono::milliseconds deadline, boost::asio::any_io_executor executor, Converged done) {
  auto listing = std::make_shared<Listing>();
  listing->peers = peers;
  listing->until = _time.now() + deadline;
  listing->executor = executor;
  listing->done = std::move(done);
  with_space(deadline, executor, [this, listing](std::optional<dagda::heads::SpaceId> opened, std::string why) {
    if (!opened) return listing->done(CheckpointsConverged{false, why});
    listing->space = *opened;
    const auto rest = left(listing->until);
    if (!rest) return listing->done(CheckpointsConverged{false, "the deadline passed opening " + std::string(checkpoint_space)});
    // Fresh: every name a majority of the holders took before now is covered
    // here, or the answer is not caught up. After a whole-cluster restart a
    // node answers caught up with no peer compared, before its peers have
    // opened the space, so the peers compared are counted too.
    _store.heads().caught_up(listing->space, dagda::heads::Freshness::fresh, *rest, listing->executor, [this, listing](dagda::CaughtUp caught) {
      if (!caught.finished) return listing->done(CheckpointsConverged{false, "the names cannot be compared: " + caught.why});
      if (!caught.caught_up) return listing->done(CheckpointsConverged{false, "the names are not caught up with the other nodes'"});
      if (caught.peers_compared < listing->peers)
        return listing->done(CheckpointsConverged{false, "the names were compared with " + std::to_string(caught.peers_compared) + " other nodes, of the " +
                                                             std::to_string(listing->peers) + " needed"});
      listing->at = caught.at;
      list(listing);
    });
  });
}

// A page at a time, at the head compared, until the end.
void DagdaCheckpointStore::list(std::shared_ptr<Listing> listing) {
  const auto rest = left(listing->until);
  if (!rest) return listing->done(CheckpointsConverged{false, "the deadline passed listing checkpoints"});
  _store.registers().list_at(listing->space, listing->at, {}, listing->from, 1024, *rest, listing->executor, [this, listing](dagda::RegisterList page) {
    if (!page.finished) return listing->done(CheckpointsConverged{false, "listing checkpoints: " + page.why});
    for (const auto& [key, named] : page.page.items) {
      const auto parsed = parse_checkpoint_key(key);
      if (!parsed || named.refs.empty()) continue;
      listing->named[parsed->second].emplace_back(parsed->first, named.refs.front());
    }
    if (!page.page.complete()) {
      if (page.page.next == listing->from) return listing->done(CheckpointsConverged{false, "listing checkpoints made no progress"});
      listing->from = page.page.next;
      return list(listing);
    }
    {
      dannan::contract::Lock lock(_mutex);
      _named = std::move(listing->named);
    }
    listing->done(CheckpointsConverged{true, {}});
  });
}

struct DagdaCheckpointStore::Reading {
  dannan::agree::Slot shard = 0;
  dannan::contract::TimePoint until;
  boost::asio::any_io_executor executor;
  ShardRead done;
  std::vector<std::pair<dannan::identity::NodeId, dagda::store::ObjectId>> named;
  ShardCheckpoints read;

  void fail(std::string why) {
    read.read = false;
    read.why = std::move(why);
    read.checkpoints.clear();
    done(std::move(read));
  }
};

void DagdaCheckpointStore::read_shard(dannan::agree::Slot shard, std::chrono::milliseconds deadline, boost::asio::any_io_executor executor, ShardRead done) {
  auto reading = std::make_shared<Reading>();
  reading->shard = shard;
  reading->until = _time.now() + deadline;
  reading->executor = executor;
  reading->done = std::move(done);
  bool converged = false;
  {
    dannan::contract::Lock lock(_mutex);
    converged = _named.has_value();
    if (converged && _named->contains(shard)) reading->named = _named->at(shard);
  }
  boost::asio::post(executor, [this, reading, converged] {
    if (!converged) return reading->fail("no converged view of the checkpoints to read");
    fetch(reading);
  });
}

// One object at a time: a shard's checkpoints from every node are in memory
// together, and no more.
void DagdaCheckpointStore::fetch(std::shared_ptr<Reading> reading) {
  const auto next = reading->read.checkpoints.size();
  if (next == reading->named.size()) {
    reading->read.read = true;
    return reading->done(std::move(reading->read));
  }
  const auto rest = left(reading->until);
  if (!rest) return reading->fail("the deadline passed reading shard " + std::to_string(reading->shard) + "'s checkpoints");
  const auto [node, id] = reading->named[next];
  _store.objects().read(id, dagda::store::ReadOptions{}, *rest, reading->executor, [this, reading, node](dagda::store::ReadResult result) {
    const auto from = dannan::identity::to_string(node);
    if (result.end != dagda::store::ReadEnd::served || !result.object)
      return reading->fail("shard " + std::to_string(reading->shard) + "'s checkpoint from " + from + " cannot be read");
    auto checkpoint = decode_checkpoint(result.object->bytes);
    if (!checkpoint || checkpoint->shard != reading->shard)
      return reading->fail("shard " + std::to_string(reading->shard) + "'s checkpoint from " + from + " is not one");
    reading->read.checkpoints.push_back(NodeCheckpoint{node, std::move(*checkpoint)});
    fetch(reading);
  });
}

}  // namespace mimir::cluster
