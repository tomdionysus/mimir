//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

#pragma once

#include <boost/asio/any_io_executor.hpp>
#include <chrono>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "dannan/agree/caspaxos.h"
#include "dannan/identity/node_id.h"
#include "mimir/cluster/checkpoint.h"
#include "mimir/cluster/register.h"

// Where a node's checkpoints are kept (TODO/2026-12-08-checkpoints.md): the
// port the Checkpointer writes through and the Restorer reads back. Dagda's
// adapter keeps each one as an object and names the newest under the node and
// shard; a test's fake keeps them in memory.
namespace mimir::cluster {

// One shard's checkpoint, encoded, with what its name records beside it.
struct CheckpointWrite {
  dannan::agree::Slot shard = 0;
  Bytes bytes;
  // The highest accepted ballot in the shard, and how many names it holds.
  dannan::agree::Ballot highest;
  uint64_t names = 0;
};

// What a write came to: every checkpoint of the turn kept and named but those
// in `too_large`, or none named, with why.
struct CheckpointsWritten {
  bool written = false;
  std::string why;
  // Shards whose checkpoint is past the most the store keeps as one: writing
  // the same bytes again would never succeed.
  std::vector<dannan::agree::Slot> too_large{};
};

// Whether this node's view of every node's names is fixed for reading.
struct CheckpointsConverged {
  bool converged = false;
  std::string why;
};

// One node's newest checkpoint of a shard, read back.
struct NodeCheckpoint {
  dannan::identity::NodeId node;
  Checkpoint checkpoint;
};

// Every node's newest checkpoint of one shard, or why they could not be read.
struct ShardCheckpoints {
  bool read = false;
  std::string why;
  std::vector<NodeCheckpoint> checkpoints;
};

class CheckpointStore {
 public:
  using Written = std::function<void(CheckpointsWritten)>;
  using Converged = std::function<void(CheckpointsConverged)>;
  using ShardRead = std::function<void(ShardCheckpoints)>;

  virtual ~CheckpointStore() = default;

  // Keeps each checkpoint's bytes durably on a majority of their copies, then
  // names them all as this node's newest in one step: a name never points at
  // bytes not yet kept. One too large to keep is left out, and the rest are
  // written. `done` is posted to `executor` once, by the deadline.
  // Waits on the network and the devices.
  virtual void write(std::vector<CheckpointWrite> checkpoints, std::chrono::milliseconds deadline, boost::asio::any_io_executor executor, Written done) = 0;

  // Fixes the view read_shard() reads: every name any node committed before
  // the call, once this node has compared its names with at least `peers`
  // other nodes that hold them. Not converged, saying why, if it cannot by
  // the deadline. `done` is posted to `executor` once. Waits on the network.
  virtual void converge(size_t peers, std::chrono::milliseconds deadline, boost::asio::any_io_executor executor, Converged done) = 0;
  // Every node's newest checkpoint of `shard` in the view converge() fixed,
  // none for a shard no node checkpointed. Not read, saying why, before a
  // converge(), or if any named checkpoint cannot be read, does not decode or
  // is of another shard. `done` is posted to `executor` once, by the
  // deadline. Waits on the network and the devices.
  virtual void read_shard(dannan::agree::Slot shard, std::chrono::milliseconds deadline, boost::asio::any_io_executor executor, ShardRead done) = 0;
};

}  // namespace mimir::cluster
