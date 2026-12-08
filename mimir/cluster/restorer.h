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
#include <vector>

#include "dannan/agree/memory_store.h"
#include "dannan/context.h"
#include "dannan/status/log.h"
#include "mimir/cluster/checkpoint_store.h"

// Restores this node's acceptor state from every node's checkpoints after the
// whole cluster lost it (TODO/2026-12-08-checkpoints.md, "When a node
// restores"). Agreements::recover() runs it only when every genesis member
// answers not ready. It fixes one view of the checkpoints, then for each
// shard merges every node's checkpoint name by name and keeps the result,
// whole values, in the store. A step that fails starts again from the view a
// little later; it never gives up.
namespace mimir::cluster {

// One shard's state from every node's checkpoint of it: each name at the state
// with the highest accepted ballot, ties to the higher node id, its promised
// never below its accepted; the slot's record from the checkpoint with the
// highest slot promised, then the highest served version; the highest floor.
// Values are whole: no delta and no summary, which the store makes again.
dannan::agree::Held merge_checkpoints(const std::vector<NodeCheckpoint>& checkpoints);

struct RestorerSettings {
  // How long converging, and each shard's read, may take.
  std::chrono::milliseconds deadline{std::chrono::seconds(60)};
  // How long after a failed step the restore starts again.
  std::chrono::milliseconds retry{std::chrono::seconds(1)};
};

class Restorer {
 public:
  // Keeps into `store`, `shards` shards of it, what `checkpoints` holds,
  // converging with at least `peers` other nodes first, and waits on `time`.
  // Each outlives this.
  Restorer(dannan::agree::MemoryStore& store, uint32_t shards, CheckpointStore& checkpoints, size_t peers, dannan::Time& time,
           dannan::status::ScopedLogger logger, RestorerSettings settings = {});
  // Stops, as stop().
  ~Restorer();
  Restorer(const Restorer&) = delete;
  Restorer& operator=(const Restorer&) = delete;

  // Restores every shard, then posts `done` to the time's executor, once. The
  // store is left not ready: the caller fills its view and sets it ready.
  // Once only.
  void run(std::function<void()> done);
  // Nothing more after this; a step in flight completes into nothing.
  // Idempotent. Thread-safe; waits on nothing.
  void stop();

 private:
  struct State;
  static void attempt(const std::shared_ptr<State>& state);
  static void restore_shard(const std::shared_ptr<State>& state, dannan::agree::Slot shard);
  static void again(const std::shared_ptr<State>& state, const std::string& why);

  std::shared_ptr<State> _state;
};

}  // namespace mimir::cluster
