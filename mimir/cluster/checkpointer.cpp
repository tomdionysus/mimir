//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

#include "mimir/cluster/checkpointer.h"

#include <algorithm>
#include <span>
#include <utility>

#include "mimir/cluster/checkpoint.h"

namespace mimir::cluster {

namespace agree = dannan::agree;

struct Checkpointer::State {
  State(agree::MemoryStore& s, Changed c, CheckpointStore& k, dannan::Time& t, dannan::status::ScopedLogger l, CheckpointerSettings given)
      : store(s), changed(std::move(c)), checkpoints(k), time(t), logger(std::move(l)), settings(given) {}

  agree::MemoryStore& store;
  const Changed changed;
  CheckpointStore& checkpoints;
  dannan::Time& time;
  dannan::status::ScopedLogger logger;
  const CheckpointerSettings settings;

  // Held while a completion checks `open` and calls a collaborator, and by
  // stop(): once stop() returns, no call into one starts. Every collaborator
  // posts its completions, so none is called back under it. Lock order: this,
  // then whatever `changed` takes (Space's set of changed shards).
  mutable dannan::contract::Mutex mutex;
  bool open DANNAN_GUARDED_BY(mutex) = true;
  bool started DANNAN_GUARDED_BY(mutex) = false;
  // Changed and not yet kept: the shards a failed write kept back, and those
  // the turn in flight is writing.
  std::set<agree::Slot> dirty DANNAN_GUARDED_BY(mutex);
  // Too large to keep when last written, and not marked dirty for it.
  std::set<agree::Slot> too_large DANNAN_GUARDED_BY(mutex);
  CheckpointerStatus status DANNAN_GUARDED_BY(mutex);
};

Checkpointer::Checkpointer(agree::MemoryStore& store, Changed changed, CheckpointStore& checkpoints, dannan::Time& time, dannan::status::ScopedLogger logger,
                           CheckpointerSettings settings)
    : _state(std::make_shared<State>(store, std::move(changed), checkpoints, time, std::move(logger), settings)) {}

Checkpointer::~Checkpointer() { stop(); }

void Checkpointer::start() {
  {
    dannan::contract::Lock lock(_state->mutex);
    if (_state->started || !_state->open) return;
    _state->started = true;
  }
  next_turn(_state);
}

void Checkpointer::stop() {
  dannan::contract::Lock lock(_state->mutex);
  _state->open = false;
}

CheckpointerStatus Checkpointer::status() const {
  dannan::contract::Lock lock(_state->mutex);
  auto out = _state->status;
  out.dirty = _state->dirty.size();
  out.too_large = _state->too_large.size();
  return out;
}

void Checkpointer::next_turn(const std::shared_ptr<State>& state) {
  dannan::contract::Lock lock(state->mutex);
  if (!state->open) return;
  state->time.after(state->settings.interval, [state] { turn(state); });
}

void Checkpointer::turn(const std::shared_ptr<State>& state) {
  std::vector<agree::Slot> shards;
  {
    dannan::contract::Lock lock(state->mutex);
    if (!state->open) return;
    // A node catching up or restoring writes nothing; what changes meanwhile
    // waits, marked, for the first turn after it is ready.
    if (state->store.ready()) {
      for (const auto shard : state->changed()) state->dirty.insert(shard);
      shards.assign(state->dirty.begin(), state->dirty.end());
    }
  }
  if (shards.empty()) return next_turn(state);
  load(state, std::move(shards), 0, {});
}

// One shard at a time, each load's completion starting the next: a turn holds
// at most one shard's state beside the checkpoints already encoded.
void Checkpointer::load(const std::shared_ptr<State>& state, std::vector<agree::Slot> shards, size_t next, std::vector<CheckpointWrite> written) {
  dannan::contract::Lock lock(state->mutex);
  if (!state->open) return;
  if (next == shards.size()) {
    state->checkpoints.write(std::move(written), state->settings.deadline, state->time.executor(), [state, shards](CheckpointsWritten outcome) {
      std::vector<agree::Slot> newly;
      {
        dannan::contract::Lock done(state->mutex);
        if (!state->open) return;
        if (outcome.written) {
          for (const auto shard : shards) {
            state->dirty.erase(shard);
            if (std::ranges::find(outcome.too_large, shard) == outcome.too_large.end())
              state->too_large.erase(shard);
            else if (state->too_large.insert(shard).second)
              newly.push_back(shard);
          }
          if (const auto kept = shards.size() - outcome.too_large.size()) {
            ++state->status.writes;
            state->status.checkpoints += kept;
            state->status.last_written_ms = state->time.unix_ms();
          }
          state->status.last_error.clear();
        } else {
          ++state->status.failures;
          state->status.last_error = outcome.why;
        }
      }
      if (!outcome.written) state->logger.warn("checkpoint of " + std::to_string(shards.size()) + " shards not kept, kept for the next turn: " + outcome.why);
      for (const auto shard : newly)
        state->logger.warn("shard " + std::to_string(shard) + " is too large to checkpoint: its changes are in memory only until it shrinks");
      next_turn(state);
    });
    return;
  }
  const auto shard = shards[next];
  state->store.load(shard, std::span<const agree::Name>{}, true, true,
                    [state, shards = std::move(shards), next, written = std::move(written)](agree::Held held) mutable {
                      CheckpointWrite write;
                      write.shard = shards[next];
                      write.highest = highest_accepted(held);
                      write.names = held.names.size();
                      write.bytes = encode(Checkpoint{shards[next], std::move(held)});
                      written.push_back(std::move(write));
                      load(state, std::move(shards), next + 1, std::move(written));
                    });
}

}  // namespace mimir::cluster
