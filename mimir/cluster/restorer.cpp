//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

#include "mimir/cluster/restorer.h"

#include <algorithm>
#include <map>
#include <optional>
#include <string>
#include <utility>

namespace mimir::cluster {

namespace agree = dannan::agree;

agree::Held merge_checkpoints(const std::vector<NodeCheckpoint>& checkpoints) {
  agree::Held out;
  // Each name's chosen state and the node it came from, by the name's bytes as
  // a string: GCC 14 misreads a map keyed by a byte vector as an overread.
  std::map<std::string, std::pair<const agree::AcceptorState*, const dannan::identity::NodeId*>> chosen;
  const NodeCheckpoint* record = nullptr;
  const auto served_version = [](const agree::SlotState& slot) { return slot.served ? std::optional<uint64_t>(slot.served->version) : std::nullopt; };
  for (const auto& from : checkpoints) {
    const auto& held = from.checkpoint.held;
    out.floor = std::max(out.floor, held.floor);
    if (!record || std::pair(held.slot.promised, served_version(held.slot)) >
                       std::pair(record->checkpoint.held.slot.promised, served_version(record->checkpoint.held.slot)))
      record = &from;
    for (size_t i = 0; i < held.names.size() && i < held.states.size(); ++i) {
      const auto& state = held.states[i];
      auto [at, added] = chosen.try_emplace(std::string(held.names[i].begin(), held.names[i].end()), &state, &from.node);
      if (added) continue;
      const auto& [kept, by] = at->second;
      if (state.accepted > kept->accepted || (state.accepted == kept->accepted && from.node > *by)) at->second = {&state, &from.node};
    }
  }
  if (record) out.slot = record->checkpoint.held.slot;
  out.names.reserve(chosen.size());
  out.states.reserve(chosen.size());
  for (const auto& [name, pick] : chosen) {
    auto state = *pick.first;
    state.promised = std::max(state.promised, state.accepted);
    state.summary.clear();
    state.delta.reset();
    state.base = {};
    state.has_value = holds_value(state);
    out.names.emplace_back(name.begin(), name.end());
    out.states.push_back(std::move(state));
  }
  return out;
}

struct Restorer::State {
  State(agree::MemoryStore& s, uint32_t n, CheckpointStore& k, size_t p, dannan::Time& t, dannan::status::ScopedLogger l, RestorerSettings given)
      : store(s), shards(n), checkpoints(k), peers(p), time(t), logger(std::move(l)), settings(given) {}

  agree::MemoryStore& store;
  const uint32_t shards;
  CheckpointStore& checkpoints;
  const size_t peers;
  dannan::Time& time;
  dannan::status::ScopedLogger logger;
  const RestorerSettings settings;

  // Held while a completion checks `open` and calls a collaborator, and by
  // stop(): once stop() returns, no call into one starts. Every collaborator
  // posts its completions, so none is called back under it.
  mutable dannan::contract::Mutex mutex;
  bool open DANNAN_GUARDED_BY(mutex) = true;
  std::function<void()> done DANNAN_GUARDED_BY(mutex);
  // This attempt's highest floor so far, the last shard kept and what was
  // kept there, and how many names have been kept.
  agree::Ballot floor DANNAN_GUARDED_BY(mutex);
  std::optional<std::pair<agree::Slot, agree::Held>> last DANNAN_GUARDED_BY(mutex);
  uint64_t names DANNAN_GUARDED_BY(mutex) = 0;
};

Restorer::Restorer(agree::MemoryStore& store, uint32_t shards, CheckpointStore& checkpoints, size_t peers, dannan::Time& time,
                   dannan::status::ScopedLogger logger, RestorerSettings settings)
    : _state(std::make_shared<State>(store, shards, checkpoints, peers, time, std::move(logger), settings)) {}

Restorer::~Restorer() { stop(); }

void Restorer::stop() {
  dannan::contract::Lock lock(_state->mutex);
  _state->open = false;
}

void Restorer::run(std::function<void()> done) {
  {
    dannan::contract::Lock lock(_state->mutex);
    if (_state->done || !_state->open) return;
    _state->done = std::move(done);
  }
  attempt(_state);
}

void Restorer::again(const std::shared_ptr<State>& state, const std::string& why) {
  state->logger.warn("restore from checkpoints not done, trying again: " + why);
  dannan::contract::Lock lock(state->mutex);
  if (!state->open) return;
  state->time.after(state->settings.retry, [state] { attempt(state); });
}

void Restorer::attempt(const std::shared_ptr<State>& state) {
  dannan::contract::Lock lock(state->mutex);
  if (!state->open) return;
  state->floor = {};
  state->last.reset();
  state->names = 0;
  state->checkpoints.converge(state->peers, state->settings.deadline, state->time.executor(), [state](CheckpointsConverged converged) {
    if (!converged.converged) return again(state, converged.why);
    restore_shard(state, 0);
  });
}

void Restorer::restore_shard(const std::shared_ptr<State>& state, agree::Slot shard) {
  dannan::contract::Lock lock(state->mutex);
  if (!state->open) return;
  if (shard < state->shards) {
    state->checkpoints.read_shard(shard, state->settings.deadline, state->time.executor(), [state, shard](ShardCheckpoints read) {
      if (!read.read) return again(state, "shard " + std::to_string(shard) + ": " + read.why);
      if (read.checkpoints.empty()) return restore_shard(state, shard + 1);
      auto held = merge_checkpoints(read.checkpoints);
      dannan::contract::Lock merged(state->mutex);
      if (!state->open) return;
      // keep() sets the store's one floor from each Held, the last kept
      // winning: every keep carries the highest seen so far, and the last
      // shard is kept again below if a later one was higher.
      state->floor = std::max(state->floor, held.floor);
      held.floor = state->floor;
      state->names += held.names.size();
      state->last = std::pair(shard, held);
      state->store.keep(shard, held, [state, shard](agree::AcceptorStore::Kept kept) {
        if (!kept.kept) return again(state, "shard " + std::to_string(shard) + " was not kept");
        restore_shard(state, shard + 1);
      });
    });
    return;
  }
  if (state->last && state->last->second.floor < state->floor) {
    auto [slot, held] = *state->last;
    held.floor = state->floor;
    state->last->second.floor = state->floor;
    state->store.keep(slot, held, [state, slot](agree::AcceptorStore::Kept kept) {
      if (!kept.kept) return again(state, "shard " + std::to_string(slot) + " was not kept");
      restore_shard(state, state->shards);
    });
    return;
  }
  state->logger.info("restored " + std::to_string(state->names) + " names from checkpoints");
  auto done = std::move(state->done);
  state->done = nullptr;
  if (done) state->time.after(std::chrono::milliseconds(0), std::move(done));
}

}  // namespace mimir::cluster
