//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

#pragma once

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "dannan/agree/memory_store.h"
#include "dannan/context.h"
#include "dannan/contract/thread_safety.h"
#include "dannan/status/log.h"
#include "mimir/cluster/checkpoint_store.h"

// Keeps this node's acceptor state in checkpoints
// (TODO/2026-12-08-checkpoints.md, "When a node checkpoints"). Each turn,
// every `interval` of the node's time, it takes the shards changed since the
// last, loads each one's whole state from the store, and writes them all in
// one CheckpointStore::write. A write that fails keeps its shards for the next
// turn. A store that is not ready (a node catching up or restoring) holds
// nothing worth keeping, and no turn writes from it.
namespace mimir::cluster {

struct CheckpointerSettings {
  // How often a turn runs: the most a change waits to be checkpointed.
  std::chrono::milliseconds interval{1000};
  // How long one turn's write may take.
  std::chrono::milliseconds deadline{std::chrono::seconds(30)};
};

// For INFO's persistence section.
struct CheckpointerStatus {
  // Turns whose write kept every checkpoint, and turns whose write failed.
  uint64_t writes = 0;
  uint64_t failures = 0;
  // Checkpoints kept, every turn together.
  uint64_t checkpoints = 0;
  // Shards changed and not yet kept: those a failed write kept back, and
  // those a turn in flight is writing.
  size_t dirty = 0;
  // Shards whose newest state is too large to checkpoint: each is tried again
  // when it next changes, and a restore finds its last checkpoint that fitted.
  size_t too_large = 0;
  // The node's wall time, Unix milliseconds, of the last write that kept
  // everything; none yet.
  std::optional<uint64_t> last_written_ms;
  // Why the last write failed; empty after a success.
  std::string last_error;
};

class Checkpointer {
 public:
  // The shards changed since the last call, in order (Space::take_changed).
  using Changed = std::function<std::vector<dannan::agree::Slot>()>;

  // Reads `store`, learns what changed from `changed`, writes to
  // `checkpoints`, and runs its turns on `time`. Each outlives this.
  Checkpointer(dannan::agree::MemoryStore& store, Changed changed, CheckpointStore& checkpoints, dannan::Time& time, dannan::status::ScopedLogger logger,
               CheckpointerSettings settings = {});
  // Stops, as stop().
  ~Checkpointer();
  Checkpointer(const Checkpointer&) = delete;
  Checkpointer& operator=(const Checkpointer&) = delete;

  // The first turn, one interval from now. Once only.
  void start();
  // No turn after this; a load or write in flight completes into nothing.
  // Idempotent. Thread-safe; waits on nothing.
  void stop();

  // Thread-safe; waits on nothing.
  CheckpointerStatus status() const;

 private:
  struct State;
  static void turn(const std::shared_ptr<State>& state);
  static void load(const std::shared_ptr<State>& state, std::vector<dannan::agree::Slot> shards, size_t next, std::vector<CheckpointWrite> written);
  static void next_turn(const std::shared_ptr<State>& state);

  // Shared with every completion, which finds it closed once stopped.
  std::shared_ptr<State> _state;
};

}  // namespace mimir::cluster
