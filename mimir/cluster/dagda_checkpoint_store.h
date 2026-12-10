//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

#pragma once

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "dagda/context.h"
#include "dannan/context.h"
#include "dannan/contract/thread_safety.h"
#include "dannan/identity/node_id.h"
#include "mimir/cluster/checkpoint_store.h"

// CheckpointStore on Dagda (TODO/2026-12-08-checkpoints.md): each checkpoint
// is an object written `replicated`, and one register commit in the space
// `mimir.checkpoints` then names them all, each under `<node>/<shard>`
// (checkpoint_key), its value the CheckpointHead and its refs the object. The
// space is opened by the first write or converge and kept. converge() waits
// for Dagda's fresh caught-up answer with enough peers compared, then lists
// every name at the head it compared; read_shard() reads the objects named
// there.
namespace mimir::cluster {

// The register space every node's checkpoints are named in.
inline constexpr char checkpoint_space[] = "mimir.checkpoints";

class DagdaCheckpointStore final : public CheckpointStore {
 public:
  // Writes through `store` as node `self`, timing its deadlines by `time`.
  // Each outlives this. `largest` is the most bytes `store` keeps as one
  // object, its extent.
  DagdaCheckpointStore(dagda::Context& store, dannan::identity::NodeId self, dannan::Time& time, size_t largest);

  // Fails, saying why, on the first object not kept on a majority of its
  // copies, or on a commit refused; the
  // objects already written are then named by nothing, and Dagda's collector
  // frees them.
  void write(std::vector<CheckpointWrite> checkpoints, std::chrono::milliseconds deadline, boost::asio::any_io_executor executor, Written done) override;
  // A key that does not name a node and a shard, or names no object, is
  // passed over: it cannot be a checkpoint, and must not stop a restore.
  void converge(size_t peers, std::chrono::milliseconds deadline, boost::asio::any_io_executor executor, Converged done) override;
  void read_shard(dannan::agree::Slot shard, std::chrono::milliseconds deadline, boost::asio::any_io_executor executor, ShardRead done) override;

 private:
  struct Turn;
  struct Listing;
  struct Reading;
  using Named = std::map<dannan::agree::Slot, std::vector<std::pair<dannan::identity::NodeId, dagda::store::ObjectId>>>;
  // The space, opened if it is not yet, posted to `executor`; none, with why.
  void with_space(std::chrono::milliseconds deadline, boost::asio::any_io_executor executor,
                  std::function<void(std::optional<dagda::heads::SpaceId>, std::string)> then);
  void list(std::shared_ptr<Listing> listing);
  void fetch(std::shared_ptr<Reading> reading);
  std::optional<std::chrono::milliseconds> left(dannan::contract::TimePoint until) const;
  void put(std::shared_ptr<Turn> turn, size_t next);
  void commit(std::shared_ptr<Turn> turn);

  dagda::Context& _store;
  const dannan::identity::NodeId _self;
  dannan::Time& _time;
  const size_t _largest;
  mutable dannan::contract::Mutex _mutex;
  std::optional<dagda::heads::SpaceId> _space DANNAN_GUARDED_BY(_mutex);
  // The names the last converge() fixed; none before one has.
  std::optional<Named> _named DANNAN_GUARDED_BY(_mutex);
};

}  // namespace mimir::cluster
