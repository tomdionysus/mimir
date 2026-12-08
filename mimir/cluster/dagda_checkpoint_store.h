//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

#pragma once

#include <memory>
#include <optional>
#include <string>

#include "dagda/context.h"
#include "dannan/context.h"
#include "dannan/contract/thread_safety.h"
#include "dannan/identity/node_id.h"
#include "mimir/cluster/checkpoint_store.h"

// CheckpointStore on Dagda (TODO/2026-12-08-checkpoints.md): each checkpoint
// is an object written `replicated`, and one register commit in the space
// `mimir.checkpoints` then names them all, each under `<node>/<shard>`
// (checkpoint_key), its value the CheckpointHead and its refs the object. The
// space is opened by the first write and kept.
namespace mimir::cluster {

// The register space every node's checkpoints are named in.
inline constexpr char checkpoint_space[] = "mimir.checkpoints";

class DagdaCheckpointStore final : public CheckpointStore {
 public:
  // Writes through `store` as node `self`, timing its deadlines by `time`.
  // Each outlives this.
  DagdaCheckpointStore(dagda::Context& store, dannan::identity::NodeId self, dannan::Time& time);

  // Fails, saying why, on the first object not kept on a majority of its
  // copies, on bytes past Dagda's largest object, or on a commit refused; the
  // objects already written are then named by nothing, and Dagda's collector
  // frees them.
  void write(std::vector<CheckpointWrite> checkpoints, std::chrono::milliseconds deadline, boost::asio::any_io_executor executor, Written done) override;

 private:
  struct Turn;
  void open(std::shared_ptr<Turn> turn);
  void put(std::shared_ptr<Turn> turn, size_t next);
  void commit(std::shared_ptr<Turn> turn);
  // What is left of the turn's deadline; none once it has passed.
  std::optional<std::chrono::milliseconds> left(const Turn& turn) const;

  dagda::Context& _store;
  const dannan::identity::NodeId _self;
  dannan::Time& _time;
  mutable dannan::contract::Mutex _mutex;
  std::optional<dagda::heads::SpaceId> _space DANNAN_GUARDED_BY(_mutex);
};

}  // namespace mimir::cluster
