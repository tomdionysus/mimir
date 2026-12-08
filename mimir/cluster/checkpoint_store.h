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
#include "mimir/cluster/register.h"

// Where a node's checkpoints are kept (TODO/2026-12-08-checkpoints.md): the
// port the Checkpointer writes through. Dagda's adapter keeps each one as an
// object and names the newest under the node and shard; a test's fake keeps
// them in memory.
namespace mimir::cluster {

// One shard's checkpoint, encoded, with what its name records beside it.
struct CheckpointWrite {
  dannan::agree::Slot shard = 0;
  Bytes bytes;
  // The highest accepted ballot in the shard, and how many names it holds.
  dannan::agree::Ballot highest;
  uint64_t names = 0;
};

// What a write came to: every checkpoint of the turn kept and named, or none
// named, with why.
struct CheckpointsWritten {
  bool written = false;
  std::string why;
};

class CheckpointStore {
 public:
  using Written = std::function<void(CheckpointsWritten)>;

  virtual ~CheckpointStore() = default;

  // Keeps each checkpoint's bytes durably on a majority of their copies, then
  // names them all as this node's newest in one step: a name never points at
  // bytes not yet kept. `done` is posted to `executor` once, by the deadline.
  // Waits on the network and the devices.
  virtual void write(std::vector<CheckpointWrite> checkpoints, std::chrono::milliseconds deadline, boost::asio::any_io_executor executor, Written done) = 0;
};

}  // namespace mimir::cluster
