//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

#pragma once

#include <cstdint>
#include <functional>

// What this node is to its cluster, as the database needs it (the cluster
// model): whether it has a cluster at all, which shards it is behind on, and
// when a shard's replica set was formed again. Deciding and strict reads are
// Agreements'.
namespace mimir::command {

class Standing {
 public:
  virtual ~Standing() = default;

  // Whether this node is of a founded cluster, or keeps the stores of one.
  // False: it holds no store, so nothing that reads or writes data is
  // answered. Thread-safe; waits on nothing.
  virtual bool founded() const = 0;

  // Whether this node's own stores are lost and no member that holds what they
  // held is in reach. True: it can neither answer for the data nor pass a
  // command on. Thread-safe; waits on nothing.
  virtual bool stores_lost() const = 0;

  // Whether the cluster's word on where this node's data is kept has reached
  // it. False: it cannot tell a key it has not heard of from one that is not
  // there. Thread-safe; waits on nothing.
  virtual bool arrived() const = 0;

  // How many shards the cluster has: fixed for its life. Thread-safe; waits on
  // nothing.
  virtual uint32_t shards() const = 0;

  // Whether this node holds all that `shard` held when it last heard from the
  // shard's other members. False: what it answers by itself may be old.
  // Thread-safe; waits on nothing.
  virtual bool caught_up(uint32_t shard) const = 0;
  // Whether caught_up is true of every shard. Thread-safe; waits on nothing.
  virtual bool all_caught_up() const = 0;

  // A shard's replica set was formed again without a majority of the old one:
  // decided writes may have been lost, so no condition read before holds
  // after. Told on any thread, before the first decided answer of the new set.
  // Set once, before the first command.
  virtual void on_reformed(std::function<void(uint32_t shard)> reformed) = 0;

  // No call of on_reformed's handler starts after this returns, and none is
  // running. Repeatable; thread-safe.
  virtual void close() = 0;
};

}  // namespace mimir::command
