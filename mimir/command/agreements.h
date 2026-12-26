//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "mimir/cluster/register.h"

// What the database needs of the cluster (stage 3, step 3): one key's record
// changed by agreement on a majority of its replicas. The cluster's own
// implementation is cluster::Agreements; a database without one runs every
// command on its own keyspace (the unit tests' single node).
namespace mimir::command {

class Agreements {
 public:
  virtual ~Agreements() = default;

  // A fresh operation id: unique across the cluster and its restarts, at most
  // cluster::max_operation_id bytes. Thread-safe.
  virtual std::string operation_id() = 0;

  // A change's outcome, made from the record it was given.
  struct Changed {
    cluster::Record record;
    // Carried back to the proposer from the attempt that committed.
    std::string result;
  };
  using Change = std::function<Changed(const cluster::Record& current)>;

  // Why the cluster would not decide, as its contract names it: a client's
  // answer is chosen by this, never by reading `why`. `unnamed`: the layer
  // below gave only words.
  enum class Refused {
    unnamed,
    not_founded,     // no cluster has been founded here
    joining,         // this node is not a member yet
    arriving,        // this node is taking up its copy of the key's shard
    no_majority,     // too few of the shard's copies are in reach
    not_caught_up,   // no copy in reach may answer for a majority yet
    stores_lost,     // the shard's copies are gone until an operator acts
    change_pending,  // the key is part of a change not yet settled
  };

  struct Outcome {
    bool committed = false;
    // Not committed, but an accept may have been taken: whether it took
    // effect is not known (a repeatable change may be proposed again).
    bool unknown = false;
    // Committed: the record as committed, and the committing attempt's result.
    cluster::Record record;
    std::string result;
    // Committed: the commit's version, bytes ordered as the key's commits are.
    std::string version;
    // Not committed: why, by name and in words.
    Refused refused = Refused::unnamed;
    std::string why;
  };

  // Changes the record of `key` in database `db` by agreement. `change` is
  // given the record as a majority holds it (empty for a key never written)
  // and may run more than once across retries; it must be repeatable, finding
  // its own operation in the record. `done` is posted once, never called
  // inline. Thread-safe; waits on nothing.
  virtual void change(size_t db, const std::string& key, Change change, std::function<void(Outcome)> done) = 0;

  // A change of several keys at once, atomically (rulings 22 and 29): each
  // name's record as a majority holds it, in the order named, and the new
  // record of each, in the same order. Repeatable as `change` is. `done` is
  // posted once, never called inline. Thread-safe; waits on nothing.
  struct Name {
    size_t db = 0;
    std::string key;
    bool operator==(const Name&) const = default;
  };
  struct ChangedKeys {
    std::vector<cluster::Record> records;
    std::string result;
  };
  using ChangeKeys = std::function<ChangedKeys(const std::vector<cluster::Record>& current)>;
  struct KeysOutcome {
    bool committed = false;
    bool unknown = false;
    // Committed: each name's record as committed, and its commit's version.
    std::vector<cluster::Record> records;
    std::vector<std::string> versions;
    std::string result;
    Refused refused = Refused::unnamed;
    std::string why;
  };
  virtual void change_keys(std::vector<Name> names, ChangeKeys change, std::function<void(KeysOutcome)> done) = 0;
  // Whether change_keys can commit: the cluster's capability, not a node's.
  // Until Dannan's atomic commit across replica sets (its item 26) the
  // cluster's cannot, and a write of several keys is refused (ruling 35).
  virtual bool several_keys() const = 0;
  // Whether this node's acceptors vote: false while a restarted node catches
  // up. Thread-safe; waits on nothing.
  virtual bool voting() const { return true; }
  // Whether this node's view may answer for `key` by itself: false for a key
  // in a slot whose stored records did not all decode when the view was
  // filled (0.3.0's design, section 3a), so its reads are confirmed with a
  // majority. Thread-safe; waits on nothing.
  virtual bool key_settled(const std::string& /*key*/) const { return true; }
  // Whether every slot's view is whole, so a read of the whole view may be
  // answered. Thread-safe; waits on nothing.
  virtual bool view_whole() const { return true; }
  // What this node found wrong in its store, and its repairs (0.3.0's design,
  // section 8): the records that did not decode since it started, the slots
  // repaired, and the slots whose repair has not finished in its bound.
  struct StoreHealth {
    uint64_t damaged_records = 0;
    uint64_t repairs = 0;
    std::vector<uint32_t> repair_failed;
    // The damaged records refused past the number kept aside.
    uint64_t damaged_not_kept = 0;
  };
  // Thread-safe; waits on nothing.
  virtual StoreHealth store_health() const { return {}; }
  // A stored record that did not decode, kept aside in memory for diagnosis
  // (0.3.0's design, section 8): never served, only shown by MIMIR DAMAGED.
  // `db` and `key` are absent when the name itself does not parse; `bytes` is
  // at most the byte bound, `length` the whole record's.
  struct DamagedRecord {
    uint32_t shard = 0;
    std::optional<size_t> db;
    std::optional<std::string> key;
    std::string name;
    uint64_t length = 0;
    std::string why;
    std::string bytes;
  };
  // How many damaged records are kept aside and how much of each, from the
  // settings mimir-damaged-records-kept and mimir-damaged-record-bytes; a
  // record past the number is counted and logged, not kept. Thread-safe;
  // waits on nothing.
  virtual void keep_damaged(size_t /*records*/, size_t /*bytes*/) {}
  // The records kept aside, oldest first. Thread-safe; waits on nothing.
  virtual std::vector<DamagedRecord> damaged_records() const { return {}; }
  // Whether this node's clock agrees with its peers': false while it is off
  // from more than half of them by more than Dannan's bound. Thread-safe;
  // waits on nothing.
  virtual bool clock_in_bounds() const { return true; }

  // A strict read of `key`'s record (ruling 5): committed with the record a
  // majority holds, or not committed and why. `done` is posted once.
  virtual void read(size_t db, const std::string& key, std::function<void(Outcome)> done) = 0;

  // A commit another node made (ruling 32's commit notice): the key, the
  // commit's version, and the record committed.
  using Committed = std::function<void(size_t db, const std::string& key, const std::string& version, const cluster::Record& record)>;
  // Tells `committed` of the commits other nodes make to keys this node
  // replicates, on any thread, in any order (the version orders them). Set
  // once, before the first proposal.
  virtual void on_committed(Committed committed) = 0;

  // No callback given before this returns runs after it: a speculation leaves
  // its register as it is, an outcome is dropped. The database closes its
  // agreements as it goes, since a node stopping may still end a run after
  // the database has gone. Repeatable; thread-safe.
  virtual void close() {}
};

}  // namespace mimir::command
