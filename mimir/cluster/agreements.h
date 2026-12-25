//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>

#include "dannan/agree/caspaxos.h"
#include "dannan/agree/registers.h"
#include "dannan/contract/thread_safety.h"
#include "dannan/status/log.h"
#include "mimir/cluster/space.h"
#include "mimir/command/agreements.h"

// The database's agreements over Dannan's (stage 3, steps 3 and 4): a key's
// record is the register named by its database and key, in its shard, changed
// on a majority of the shard's replica set. The set is found, not assumed:
// Dannan's Registers, given from the composition root with slot_of_name,
// starts from the genesis set and follows a refusal that names a newer one.
//
// After a commit the committing node sends a notice to the set's other nodes
// (ruling 32): the key, the commit's version and, when it is small, the record,
// so each serves it to plain reads. A lost notice leaves a replica stale, as
// ruling 5 allows; the version keeps a late one from undoing a newer commit.
// A notice or a stored register holding a transaction's intent leaves the
// key's view as it was (or, from the store, the value the intent kept) and
// the key is read strictly until a newer value is seen. A notice too large to
// carry its record makes the key read strictly there until a value as new is
// seen, so a healthy replica is never left behind for good.
namespace mimir::cluster {

// The commit notice's wire type (Dannan's user types start at 512).
inline constexpr dannan::net::MessageType commit_notice{600};
// A page of the names a node has voted on in a shard, for a restarted peer's
// catch-up: asked with the shard and the last name already given, if any.
inline constexpr dannan::net::MessageType shard_names{601};
inline constexpr size_t shard_names_page = 1000;
// How long a node restarted without its acceptors waits before it asks for any
// name: past the deadline of every proposer that may count a promise this node
// forgot, the longest a catch-up's own read at 10 s, and a margin.
inline constexpr std::chrono::milliseconds recovery_wait = std::chrono::seconds(12);
// How many names a node that restarted reads at a majority in one round, at
// most, as it catches a shard up or, its store kept, fills its view.
inline constexpr size_t fill_batch = 256;
// How long a repair of stored records that did not decode keeps this node
// abstaining before it is said to have failed, and how often it is tried
// again after that (0.3.0's design, section 8).
inline constexpr std::chrono::milliseconds store_repair_wait = std::chrono::seconds(60);
// A record larger than this is not carried by a notice: its replicas read the
// key strictly until they have seen a value as new as the notice's.
inline constexpr size_t notice_record_limit = 64 * 1024;

class Agreements final : public command::Agreements {
 public:
  // The notice's type, on a node not yet started (routes are frozen at start).
  static void register_types(dannan::Context& context);

  // Takes the notice's handler. `registers`: Mimir's space over the node's
  // agreement, placing names by slot_of_name; it outlives this. `page`: how
  // many names this node gives a catching-up peer at a time, at most
  // shard_names_page (smaller in tests). `wait`: recovery_wait, and
  // `repair_wait`: store_repair_wait, shorter only in a test on a real clock.
  Agreements(Space& served, dannan::agree::Registers& registers, std::chrono::milliseconds deadline = std::chrono::seconds(5), size_t page = shard_names_page,
             std::chrono::milliseconds wait = recovery_wait, std::chrono::milliseconds repair_wait = store_repair_wait);
  ~Agreements() override;

  std::string operation_id() override;
  void change(size_t db, const std::string& key, Change change, std::function<void(Outcome)> done) override;
  void read(size_t db, const std::string& key, std::function<void(Outcome)> done) override;
  // Refused, posted, until Dannan's atomic commit across replica sets.
  void change_keys(std::vector<Name> names, ChangeKeys change, std::function<void(KeysOutcome)> done) override;
  bool several_keys() const override { return false; }
  void on_committed(Committed committed) override;
  bool voting() const override { return _space.store().ready(); }
  bool key_settled(const std::string& key) const override;
  bool view_whole() const override;
  StoreHealth store_health() const override;
  void keep_damaged(size_t records, size_t bytes) override;
  std::vector<DamagedRecord> damaged_records() const override;
  // As Dannan judges it, from its clock probes of the peers.
  bool clock_in_bounds() const override { return _space.context().hlc().issuing(); }
  void close() override { _open->store(false); }

  // Catches this node up after a restart that lost its acceptor state (the
  // design's restart rule, step 6). After the wait, for each shard: enough
  // ready peers to meet every majority this node may have voted in (both
  // others of three) give every name they have voted on, one only promised
  // included, and all of them are read at a majority of the others and
  // installed (Dannan's catch_up), at most fill_batch at a time. A batch that
  // fails is tried again a second later with half as many names, and those
  // before it stay installed, so a shard of any size is caught up in the end.
  // Then this node's view is filled from them, and its acceptors vote again.
  // Names that cannot be gathered yet are asked for again a second later. A
  // stored record that does not decode as the view is filled is repaired
  // before this node votes (0.3.0's design, section 8): read from a majority
  // of the others (catch_up again, in the same batches) and written over the
  // damaged one, so this node's acceptor never offers it.
  // A repair not finished in repair_wait is said in the log and INFO, and
  // tried again each repair_wait. `done` is posted once every shard is
  // caught up and repaired.
  //
  // A node whose store kept its state (it is ready) forgot no promise and
  // votes at once, with no wait. Its view is not its store's to fill: a store
  // cannot tell a value it accepted from one that was decided, and holds
  // nothing written while the node was down. So no key is settled, and the
  // view is not whole, until each shard's names (this store's, and those of
  // enough peers to meet every majority this node was not in) have been read
  // at a majority, a strict read of several names, and what the read decided
  // put in the view. Nothing is installed in the store (catch_up would write
  // over an accept taken since). A decided record that does not decode
  // leaves its shard unsure: there is no majority to repair it from. `done`
  // is posted once every shard has been read.
  //
  // Called once, before any command runs, by whoever made this, for a node
  // that started before; never for a new one, which has nothing to recover.
  void recover(std::function<void()> done);

 private:
  struct Recovery;
  void recover_shard(std::shared_ptr<Recovery> recovery);
  void retry_shard(std::shared_ptr<Recovery> recovery);
  void gather_names(std::shared_ptr<Recovery> recovery);
  void read_names(std::shared_ptr<Recovery> recovery);
  void own_names(std::shared_ptr<Recovery> recovery);
  void read_batch(std::shared_ptr<Recovery> recovery);
  void install_batch(std::shared_ptr<Recovery> recovery);
  void finish_recovery(const std::shared_ptr<Recovery>& recovery);
  void repair(std::shared_ptr<Recovery> recovery);
  void repair_later(std::shared_ptr<Recovery> recovery);
  void notify(size_t db, const std::string& key, const std::string& version, const cluster::Record& record);
  void keep_aside(dannan::agree::Slot shard, const dannan::agree::Name& name, const dannan::agree::Bytes& value, std::string why);
  // One register into the view as it is filled, at the ballot it is held or
  // was read at: none, or why it was refused (damage).
  std::optional<std::string> fill(dannan::agree::Slot shard, const dannan::agree::Name& name, const dannan::agree::Ballot& ballot,
                                  const dannan::agree::Bytes& value, const Committed& committed);

  Space& _space;
  dannan::agree::Registers& _registers;
  const dannan::status::ScopedLogger _log;
  const std::chrono::milliseconds _deadline;
  const size_t _page;
  const std::chrono::milliseconds _wait;
  const std::chrono::milliseconds _repair_wait;
  std::atomic<uint64_t> _next{1};
  // Shared with the handler, so a notice racing the destructor finds none.
  struct Hook {
    dannan::contract::Mutex mutex;
    Committed committed DANNAN_GUARDED_BY(mutex);
    // The keys read strictly, by key then database, until a value newer than
    // the version kept is seen: those found holding a transaction's intent
    // (the transactions addendum, section 6), and those told of a commit
    // whose record its notice did not carry.
    std::map<std::pair<std::string, size_t>, std::string> strict DANNAN_GUARDED_BY(mutex);
    void hold(size_t db, const std::string& key, const std::string& version);
    // Until a value at least as new as `version` is seen.
    void behind(size_t db, const std::string& key, const std::string& version);
    void settle(size_t db, const std::string& key, const std::string& version);
  };
  std::shared_ptr<Hook> _hook = std::make_shared<Hook>();
  // Shared with every callback given to Dannan: once closed (or destroyed),
  // none touches this or its caller again.
  std::shared_ptr<std::atomic<bool>> _open = std::make_shared<std::atomic<bool>>(true);
  // The slots whose stored records did not all decode into the view or, on
  // a node that restarted with its store, are not yet read at a majority; and
  // those whose repair has not finished in its bound.
  mutable dannan::contract::Mutex _unsure_mutex;
  std::set<dannan::agree::Slot> _unsure DANNAN_GUARDED_BY(_unsure_mutex);
  std::set<dannan::agree::Slot> _repair_failed DANNAN_GUARDED_BY(_unsure_mutex);
  std::atomic<uint64_t> _damaged_records{0};
  std::atomic<uint64_t> _repairs{0};
  // The damaged records kept aside for MIMIR DAMAGED, and their bounds (set by
  // the database from its settings before recovery).
  std::vector<DamagedRecord> _kept DANNAN_GUARDED_BY(_unsure_mutex);
  size_t _kept_records DANNAN_GUARDED_BY(_unsure_mutex) = 16;
  size_t _kept_bytes DANNAN_GUARDED_BY(_unsure_mutex) = 1048576;
  std::atomic<uint64_t> _not_kept{0};
};

}  // namespace mimir::cluster
