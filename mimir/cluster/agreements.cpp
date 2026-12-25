//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

#include "mimir/cluster/agreements.h"

#include <algorithm>
#include <map>
#include <optional>
#include <utility>
#include <vector>

#include "dannan/agree/transaction.h"
#include "dannan/agree/wire.h"
#include "dannan/net/codec.h"
#include "mimir/cluster/register.h"

namespace mimir::cluster {

namespace agree = dannan::agree;

namespace {

std::span<const uint8_t> bytes_of(std::string_view text) { return {reinterpret_cast<const uint8_t*>(text.data()), text.size()}; }
std::string text_of(std::span<const uint8_t> bytes) { return {reinterpret_cast<const char*>(bytes.data()), bytes.size()}; }

// A register's version, as Mimir's record holds it: Dannan's encoding of the
// ballot (agree::version_of), bytes that order as ballots do.
std::string version_text(const agree::Ballot& ballot) {
  auto bytes = agree::version_of(ballot);
  return text_of(bytes);
}

inline constexpr size_t version_size = 8 + 16 + 16;
// Valkey's proto-max-bulk-len bounds a key.
inline constexpr size_t max_key = 512ull * 1024 * 1024;

}  // namespace

void Agreements::register_types(dannan::Context& context) {
  dannan::net::Registration notice;
  notice.name = "mimir.commit_notice";
  context.routes().add(commit_notice, notice);
  dannan::net::Registration names;
  names.name = "mimir.shard_names";
  names.lanes = dannan::net::Lanes::both;
  names.frames = dannan::net::Frames::any;
  context.routes().add(shard_names, names);
}

Agreements::Agreements(Space& served, agree::Registers& registers, std::chrono::milliseconds deadline, size_t page, std::chrono::milliseconds wait,
                       std::chrono::milliseconds repair_wait)
    : _space(served),
      _registers(registers),
      _log(served.context().logger("mimir.agree")),
      _deadline(deadline),
      _page(std::clamp<size_t>(page, 1, shard_names_page)),
      _wait(wait),
      _repair_wait(repair_wait) {
  _space.context().routes().bind(commit_notice,
                                 [hook = _hook](const dannan::membership::NodeRecord&, dannan::sched::FrameType, const dannan::net::Message& request) {
                                   // Untrusted bytes: every length is bounded before anything is kept.
                                   try {
                                     dannan::net::Reader in(request.payload);
                                     const auto db = in.u16();
                                     const auto key = text_of(in.view_bytes(max_key));
                                     const auto version = text_of(in.view_bytes(version_size));
                                     const bool carried = in.u8() != 0;
                                     std::optional<agree::Bytes> bytes;
                                     if (carried && in.remaining()) bytes = in.bytes(notice_record_limit);
                                     in.finish();
                                     if (version.size() != version_size) return dannan::net::Handled::failed(400, "bad_notice", "a version is 40 bytes");
                                     if (!carried) {
                                       hook->behind(db, key, version);
                                       return dannan::net::Handled::processed();
                                     }
                                     // A transaction's intent, readable here or not: the view
                                     // keeps what it holds and the key is read strictly.
                                     if (bytes && agree::is_intent(*bytes)) {
                                       hook->hold(db, key, version);
                                       return dannan::net::Handled::processed();
                                     }
                                     const auto record = decode_value(bytes);
                                     if (!record) return dannan::net::Handled::failed(400, "bad_notice", "the record cannot be read");
                                     hook->settle(db, key, version);
                                     Committed committed;
                                     {
                                       dannan::contract::Lock lock(hook->mutex);
                                       committed = hook->committed;
                                     }
                                     if (committed) committed(db, key, version, *record);
                                     return dannan::net::Handled::processed();
                                   } catch (const dannan::net::DecodeError&) {
                                     return dannan::net::Handled::failed(400, "bad_notice", "the notice cannot be read");
                                   }
                                 });
  // A restarted peer's catch-up: a page of the names this node has voted on in
  // a shard, after the last name the peer was given. Every name, one only
  // promised and one deleted included: a promise kept here may still take the
  // accept it was given for, and count with a vote the peer forgot. A page
  // resumes from a name, not an index, so a name removed between pages cannot
  // shift one past the peer. A node catching up itself has none to give.
  _space.context().routes().bind_deferred(
      shard_names, [this](const dannan::membership::NodeRecord&, dannan::sched::FrameType, const dannan::net::Message& request, dannan::net::Answer& answer) {
        try {
          dannan::net::Reader in(request.payload);
          const uint32_t slot = in.u32();
          std::optional<agree::Name> after;
          if (in.u8() != 0) after = in.bytes(max_key + 2);
          in.finish();
          if (!_space.store().ready()) return dannan::net::Handled::failed(503, "not_ready", "this node is catching up itself");
          auto give = std::make_shared<dannan::net::Answer>(std::move(answer));
          _space.store().load(slot, {}, true, false, [give, after, page = _page](const agree::Held& held) {
            std::vector<agree::Name> names;
            for (const auto& name : held.names)
              if (!after || agree::name_before(*after, name)) names.push_back(name);
            const bool more = names.size() > page;
            const size_t count = std::min(names.size(), page);
            std::partial_sort(names.begin(), names.begin() + static_cast<std::ptrdiff_t>(count), names.end(), agree::name_before);
            dannan::net::Writer out;
            out.u8(more ? 1 : 0);
            out.u32(static_cast<uint32_t>(count));
            for (size_t i = 0; i < count; ++i) out.bytes(names[i]);
            (*give)(dannan::net::Message{dannan::net::message::ok, out.take(), {}});
          });
          return dannan::net::Handled::deferred();
        } catch (const dannan::net::DecodeError&) {
          return dannan::net::Handled::failed(400, "bad_request", "the request cannot be read");
        }
      });
}

struct Agreements::Recovery {
  std::function<void()> done;
  uint32_t shard = 0;
  // The genesis set but this node, and the one a shard's asking starts from.
  std::vector<dannan::identity::NodeId> peers;
  size_t first = 0;
  // How many of them must give their names: enough to meet every majority this
  // node may have voted in.
  size_t enough = 0;
  // The shard so far: the peers that gave all their names, the last name given
  // by the one asked now, and every name together.
  size_t answered = 0;
  std::optional<agree::Name> after;
  std::vector<agree::Name> names;
  // The shards whose view has been filled from this node's store.
  size_t filled = 0;
  // Of the shard's names, how many are read, and how many a round reads.
  size_t read = 0;
  size_t batch = fill_batch;
  // The store kept its state: nothing is installed in it, and the view is
  // filled from what a majority holds. The names whose decided record did not
  // decode; and the set that serves the shard, once a read was refused
  // naming it.
  bool kept = false;
  std::vector<agree::Name> refused;
  std::optional<agree::ReplicaSet> serving;
  // The stored names whose records did not decode, by shard, until each is
  // repaired, and when the repair began.
  std::map<agree::Slot, std::vector<agree::Name>> damaged;
  std::optional<dannan::contract::TimePoint> repair_began;
};

void Agreements::recover(std::function<void()> done) {
  auto recovery = std::make_shared<Recovery>();
  recovery->done = std::move(done);
  const auto self = _space.context().identity().id();
  const auto& genesis = _space.context().agreement().table().genesis.nodes;
  for (const auto& node : genesis)
    if (node != self) recovery->peers.push_back(node);
  if (_space.store().ready()) {
    recovery->kept = true;
    // A commit this node is not in is on a majority of the others: all of
    // them but one fewer than a majority meet it (one of two others, of three).
    const size_t majority = genesis.size() / 2 + 1;
    recovery->enough = recovery->peers.size() >= majority ? recovery->peers.size() - majority + 1 : 0;
    {
      dannan::contract::Lock lock(_unsure_mutex);
      for (uint32_t shard = 0; shard < _space.shards(); ++shard) _unsure.insert(shard);
    }
    _space.context().time().after(std::chrono::milliseconds(0), [this, open = _open, recovery] {
      if (*open) recover_shard(recovery);
    });
    return;
  }
  if (recovery->peers.empty()) return finish_recovery(recovery);
  // Of n nodes a majority is n/2 + 1; with this node in it, any n - n/2 of the
  // others include one more of it.
  recovery->enough = std::min(recovery->peers.size(), genesis.size() - genesis.size() / 2);
  _space.context().time().after(_wait, [this, open = _open, recovery] {
    if (*open) recover_shard(recovery);
  });
}

void Agreements::recover_shard(std::shared_ptr<Recovery> recovery) {
  if (recovery->shard >= _space.shards()) return finish_recovery(recovery);
  recovery->answered = 0;
  recovery->after.reset();
  recovery->names.clear();
  if (recovery->kept) return own_names(std::move(recovery));
  gather_names(std::move(recovery));
}

void Agreements::own_names(std::shared_ptr<Recovery> recovery) {
  recovery->read = 0;
  recovery->refused.clear();
  recovery->serving.reset();
  const auto shard = static_cast<agree::Slot>(recovery->shard);
  _space.store().load(shard, {}, true, false, [this, open = _open, recovery](agree::Held held) {
    if (!*open) return;
    recovery->names = std::move(held.names);
    gather_names(recovery);
  });
}

void Agreements::read_batch(std::shared_ptr<Recovery> recovery) {
  const auto shard = static_cast<agree::Slot>(recovery->shard);
  if (recovery->read >= recovery->names.size()) {
    if (recovery->refused.empty()) {
      dannan::contract::Lock lock(_unsure_mutex);
      _unsure.erase(shard);
      _repair_failed.erase(shard);
    } else {
      _damaged_records += recovery->refused.size();
      {
        dannan::contract::Lock lock(_unsure_mutex);
        _repair_failed.insert(shard);
      }
      _log.error("shard " + std::to_string(shard) + ": " + std::to_string(recovery->refused.size()) +
                 " record(s) a majority holds did not decode and were left out of the view; its keys are read from a majority, and a read of the whole "
                 "keyspace answers LOADING");
    }
    ++recovery->shard;
    return recover_shard(std::move(recovery));
  }
  const size_t count = std::min(recovery->batch, recovery->names.size() - recovery->read);
  const auto from = recovery->names.begin() + static_cast<std::ptrdiff_t>(recovery->read);
  std::vector<agree::Name> names(from, from + static_cast<std::ptrdiff_t>(count));
  const auto set = recovery->serving ? *recovery->serving : _registers.serving(shard);
  auto& context = _space.context();
  context.agreement().read(std::string(space), shard, names, set.nodes, set.version, {}, std::chrono::seconds(10), context.time().executor(),
                           [this, open = _open, recovery, shard, names, count](agree::Outcome outcome) {
                             if (!*open) return;
                             if (!outcome.committed) {
                               if (outcome.serving) recovery->serving = *outcome.serving;
                               // Fewer names at the next try: a round carries what its names' values
                               // come to, and one name's value is the least a round can carry.
                               recovery->batch = std::max<size_t>(1, count / 2);
                               _space.context().time().after(std::chrono::seconds(1), [this, open, recovery] {
                                 if (*open) read_batch(recovery);
                               });
                               return;
                             }
                             Committed committed;
                             {
                               dannan::contract::Lock lock(_hook->mutex);
                               committed = _hook->committed;
                             }
                             // What the read decided, at the read's ballot: a commit after it has a
                             // higher one, and the view keeps the newer of the two whichever comes
                             // first. A name with no value is a key that is not there.
                             for (size_t i = 0; i < names.size() && i < outcome.values.size(); ++i) {
                               if (!outcome.values[i]) continue;
                               if (const auto why = fill(shard, names[i], outcome.ballot, *outcome.values[i], committed)) {
                                 keep_aside(shard, names[i], *outcome.values[i], *why);
                                 recovery->refused.push_back(names[i]);
                               }
                             }
                             recovery->read += count;
                             recovery->batch = std::min(fill_batch, recovery->batch * 2);
                             read_batch(recovery);
                           });
}

void Agreements::retry_shard(std::shared_ptr<Recovery> recovery) {
  // From the next peer, so one that is down is not always among those asked.
  ++recovery->first;
  _space.context().time().after(std::chrono::seconds(1), [this, open = _open, recovery] {
    if (*open) recover_shard(recovery);
  });
}

void Agreements::gather_names(std::shared_ptr<Recovery> recovery) {
  if (recovery->answered >= recovery->enough) return read_names(std::move(recovery));
  auto& context = _space.context();
  const auto& peer = recovery->peers[(recovery->first + recovery->answered) % recovery->peers.size()];
  std::optional<dannan::membership::NodeRecord> record;
  for (auto& node : context.nodes().active())
    if (node.id == peer) record = std::move(node);
  if (!record) return retry_shard(std::move(recovery));
  dannan::net::Writer out;
  out.u32(recovery->shard);
  out.u8(recovery->after ? 1 : 0);
  if (recovery->after) out.bytes(*recovery->after);
  (void)context.routes().call(*record, shard_names, out.take(), dannan::sched::FrameType::control, std::chrono::seconds(5), context.time().executor(),
                              [this, open = _open, recovery](dannan::net::CallOutcome outcome) {
                                if (!*open) return;
                                if (!outcome.reply || dannan::net::refusal_of(*outcome.reply)) return retry_shard(recovery);
                                try {
                                  dannan::net::Reader in(outcome.reply->payload);
                                  const bool more = in.u8() != 0;
                                  const uint32_t count = in.u32();
                                  // More to come after no names would ask the same page for ever.
                                  if (count > shard_names_page || (more && count == 0)) return retry_shard(recovery);
                                  for (uint32_t i = 0; i < count; ++i) recovery->names.push_back(in.bytes(max_key + 2));
                                  in.finish();
                                  if (more) {
                                    recovery->after = recovery->names.back();
                                  } else {
                                    recovery->after.reset();
                                    ++recovery->answered;
                                  }
                                } catch (const dannan::net::DecodeError&) {
                                  return retry_shard(recovery);
                                }
                                gather_names(recovery);
                              });
}

void Agreements::read_names(std::shared_ptr<Recovery> recovery) {
  auto& names = recovery->names;
  std::sort(names.begin(), names.end(), agree::name_before);
  names.erase(std::unique(names.begin(), names.end()), names.end());
  if (recovery->kept) {
    // A transaction's own record is Dannan's, and no key of the view's.
    std::erase_if(names, [](const agree::Name& name) { return agree::is_reserved(name); });
    return read_batch(std::move(recovery));
  }
  recovery->read = 0;
  install_batch(std::move(recovery));
}

void Agreements::install_batch(std::shared_ptr<Recovery> recovery) {
  const size_t count = std::min(recovery->batch, recovery->names.size() - recovery->read);
  const auto from = recovery->names.begin() + static_cast<std::ptrdiff_t>(recovery->read);
  std::vector<agree::Name> names(from, from + static_cast<std::ptrdiff_t>(count));
  auto& agreement = _space.context().agreement();
  const auto& genesis = agreement.table().genesis;
  // A shard with no names is caught up too: its record and floors are.
  agreement.catch_up(std::string(space), recovery->shard, std::move(names), genesis.nodes, genesis.version, std::chrono::seconds(10),
                     _space.context().time().executor(), [this, open = _open, recovery, count](agree::Outcome caught) {
                       if (!*open) return;
                       if (!caught.committed) {
                         // What is installed stays, and the names stay whole: no vote this node
                         // forgot can add one now. Fewer at the next try, down to one.
                         recovery->batch = std::max<size_t>(1, count / 2);
                         _space.context().time().after(std::chrono::seconds(1), [this, open, recovery] {
                           if (*open) install_batch(recovery);
                         });
                         return;
                       }
                       recovery->read += count;
                       recovery->batch = std::min(fill_batch, recovery->batch * 2);
                       if (recovery->read < recovery->names.size()) return install_batch(recovery);
                       ++recovery->shard;
                       recover_shard(recovery);
                     });
}

void Agreements::finish_recovery(const std::shared_ptr<Recovery>& recovery) {
  // A store that kept its state never stopped voting: there is nothing to
  // fill from it and nothing to tell it.
  if (recovery->kept) {
    if (recovery->done) _space.context().time().after(std::chrono::milliseconds(0), recovery->done);
    return;
  }
  // This node's view, a shard at a time from what its store now holds; then
  // it votes.
  if (recovery->filled >= _space.shards()) {
    // A damaged record is repaired while this node still abstains, so its
    // acceptor never offers it.
    if (!recovery->damaged.empty()) return repair(recovery);
    if (recovery->repair_began) {
      const auto took = std::chrono::duration_cast<std::chrono::milliseconds>(_space.context().time().now() - *recovery->repair_began);
      _log.info("store repair finished in " + std::to_string(took.count()) + " ms; this node votes again");
    }
    _space.store().caught_up();
    if (recovery->done) _space.context().time().after(std::chrono::milliseconds(0), recovery->done);
    return;
  }
  const auto shard = static_cast<agree::Slot>(recovery->filled++);
  _space.store().load(shard, {}, true, true, [this, open = _open, recovery, shard](agree::Held held) {
    if (!*open) return;
    Committed committed;
    {
      dannan::contract::Lock lock(_hook->mutex);
      committed = _hook->committed;
    }
    // A promise or a tombstone holds no value. What the store gives is outside
    // input (the design's section 3a): a name or record that does not decode
    // is left out, its slot's keys are read from a majority, and it is
    // repaired before this node votes (section 8).
    std::vector<agree::Name> refused;
    for (size_t i = 0; committed && i < held.names.size() && i < held.states.size(); ++i) {
      const auto& state = held.states[i];
      if (!state.value || !agree::holds_value(state)) continue;
      if (const auto why = fill(shard, held.names[i], state.accepted, *state.value, committed)) {
        keep_aside(shard, held.names[i], *state.value, *why);
        refused.push_back(held.names[i]);
      }
    }
    if (!refused.empty()) {
      {
        dannan::contract::Lock lock(_unsure_mutex);
        _unsure.insert(shard);
      }
      _damaged_records += refused.size();
      _log.warn("shard " + std::to_string(shard) + ": " + std::to_string(refused.size()) +
                " stored record(s) did not decode and were left out of the view; its keys are read from a majority until it is repaired");
      recovery->damaged[shard] = std::move(refused);
    }
    finish_recovery(recovery);
  });
}

bool Agreements::key_settled(const std::string& key) const {
  {
    // Held in any database: read strictly in all of them.
    dannan::contract::Lock lock(_hook->mutex);
    const auto at = _hook->strict.lower_bound({key, 0});
    if (at != _hook->strict.end() && at->first.first == key) return false;
  }
  dannan::contract::Lock lock(_unsure_mutex);
  return _unsure.empty() || !_unsure.contains(shard_of(key, _space.shards()));
}

bool Agreements::view_whole() const {
  dannan::contract::Lock lock(_unsure_mutex);
  return _unsure.empty();
}

Agreements::StoreHealth Agreements::store_health() const {
  StoreHealth health;
  health.damaged_records = _damaged_records.load();
  health.repairs = _repairs.load();
  dannan::contract::Lock lock(_unsure_mutex);
  health.repair_failed.assign(_repair_failed.begin(), _repair_failed.end());
  health.damaged_not_kept = _not_kept.load();
  return health;
}

void Agreements::keep_damaged(size_t records, size_t bytes) {
  dannan::contract::Lock lock(_unsure_mutex);
  _kept_records = records;
  _kept_bytes = bytes;
}

std::vector<Agreements::DamagedRecord> Agreements::damaged_records() const {
  dannan::contract::Lock lock(_unsure_mutex);
  return _kept;
}

void Agreements::keep_aside(agree::Slot shard, const agree::Name& name, const agree::Bytes& value, std::string why) {
  DamagedRecord kept;
  kept.shard = shard;
  if (const auto parsed = parse_name(name)) {
    kept.db = parsed->first;
    kept.key = parsed->second;
  }
  kept.name = text_of(name);
  kept.length = value.size();
  kept.why = std::move(why);
  dannan::contract::Lock lock(_unsure_mutex);
  // The same record refused again (a second recovery) is kept once, as now.
  for (auto& held : _kept) {
    if (held.name != kept.name) continue;
    kept.bytes = text_of(std::span<const uint8_t>(value).first(std::min(value.size(), _kept_bytes)));
    held = std::move(kept);
    return;
  }
  if (_kept.size() >= _kept_records) {
    ++_not_kept;
    _log.warn("shard " + std::to_string(shard) + ": a damaged record of " + std::to_string(value.size()) +
              " bytes was not kept aside: " + std::to_string(_kept.size()) + " are kept already (mimir-damaged-records-kept)");
    return;
  }
  kept.bytes = text_of(std::span<const uint8_t>(value).first(std::min(value.size(), _kept_bytes)));
  _kept.push_back(std::move(kept));
}

// A transaction's record, under Dannan's reserved prefix, is Dannan's and no
// key of Mimir's (no database reaches its first two bytes). An intent is no
// damage: its kept value goes to the view and the key is read strictly, and
// one this build cannot read is logged, never served (the transactions
// addendum, sections 6 and 7).
std::optional<std::string> Agreements::fill(agree::Slot shard, const agree::Name& name, const agree::Ballot& ballot, const agree::Bytes& value,
                                            const Committed& committed) {
  if (agree::is_reserved(name)) return std::nullopt;
  const auto parsed = parse_name(name);
  if (!parsed) return "the name does not parse";
  if (parsed->second.size() > max_key) return "the key is longer than proto-max-bulk-len";
  const auto& [db, key] = *parsed;
  const auto version = version_text(ballot);
  if (agree::is_intent(value)) {
    _hook->hold(db, key, version);
    std::optional<Record> kept;
    try {
      const auto intent = agree::decode_intent(value);
      if (intent && intent->kept) {
        kept = decode(*intent->kept);
        if (!kept) _log.warn("shard " + std::to_string(shard) + ": a key's intent keeps a value that is no record; the key is read strictly");
      }
    } catch (const std::runtime_error& error) {
      _log.warn("shard " + std::to_string(shard) + ": a key's intent cannot be read (" + error.what() + "); the key is read strictly");
    }
    if (kept && committed) committed(db, key, version, *kept);
    return std::nullopt;
  }
  const auto record = decode(value);
  if (!record) return "the record does not decode";
  if (committed) committed(db, key, version, *record);
  return std::nullopt;
}

void Agreements::Hook::hold(size_t db, const std::string& key, const std::string& version) {
  dannan::contract::Lock lock(mutex);
  auto& held = strict[{key, db}];
  held = std::max(held, version);
}

void Agreements::Hook::behind(size_t db, const std::string& key, const std::string& version) {
  // Versions are fixed-length bytes that order as ballots: held one below,
  // the commit announced itself settles the key.
  std::string below = version;
  for (auto at = below.rbegin(); at != below.rend(); ++at) {
    const bool borrow = *at == '\0';
    *at = static_cast<char>(static_cast<unsigned char>(*at) - 1);
    if (!borrow) break;
  }
  // No version is below the least: hold at it.
  if (below > version) below = version;
  hold(db, key, below);
}

void Agreements::Hook::settle(size_t db, const std::string& key, const std::string& version) {
  dannan::contract::Lock lock(mutex);
  const auto at = strict.find({key, db});
  if (at != strict.end() && version > at->second) strict.erase(at);
}

void Agreements::repair(std::shared_ptr<Recovery> recovery) {
  if (!recovery->repair_began) {
    recovery->repair_began = _space.context().time().now();
    recovery->batch = fill_batch;
    size_t records = 0;
    for (const auto& [shard, names] : recovery->damaged) records += names.size();
    _log.warn("store repair began: " + std::to_string(records) + " record(s) in " + std::to_string(recovery->damaged.size()) +
              " shard(s); this node does not vote until they are read from a majority of the others");
  }
  const auto shard = recovery->damaged.begin()->first;
  const auto& waiting = recovery->damaged.begin()->second;
  const size_t count = std::min(recovery->batch, waiting.size());
  const std::vector<agree::Name> names(waiting.begin(), waiting.begin() + static_cast<std::ptrdiff_t>(count));
  auto& agreement = _space.context().agreement();
  const auto& genesis = agreement.table().genesis;
  // Read at a majority of the others and installed whole over the damaged
  // state, a batch at a time, as a restarted node catches up (Dannan's
  // catch_up).
  agreement.catch_up(std::string(space), shard, names, genesis.nodes, genesis.version, std::chrono::seconds(10), _space.context().time().executor(),
                     [this, open = _open, recovery, shard, names](agree::Outcome caught) {
                       if (!*open) return;
                       if (!caught.committed) {
                         // Fewer at the next try, down to one.
                         recovery->batch = std::max<size_t>(1, names.size() / 2);
                         return repair_later(recovery);
                       }
                       _space.store().load(shard, names, false, true, [this, open, recovery, shard, count = names.size()](agree::Held held) {
                         if (!*open) return;
                         Committed committed;
                         {
                           dannan::contract::Lock lock(_hook->mutex);
                           committed = _hook->committed;
                         }
                         // A name absent at the majority holds no value, and
                         // the view never had it. One still not decoding is
                         // a store that did not take the record.
                         std::vector<agree::Name> still;
                         for (size_t i = 0; i < held.names.size() && i < held.states.size(); ++i) {
                           const auto& state = held.states[i];
                           if (!state.value || !agree::holds_value(state)) continue;
                           if (fill(shard, held.names[i], state.accepted, *state.value, committed)) still.push_back(held.names[i]);
                         }
                         // Those go behind the rest of the shard's, and only a
                         // batch that repaired none waits.
                         auto& left = recovery->damaged[shard];
                         left.erase(left.begin(), left.begin() + static_cast<std::ptrdiff_t>(count));
                         left.insert(left.end(), still.begin(), still.end());
                         recovery->batch = std::min(fill_batch, recovery->batch * 2);
                         if (still.size() >= count) return repair_later(recovery);
                         if (!left.empty()) return repair(recovery);
                         recovery->damaged.erase(shard);
                         {
                           dannan::contract::Lock lock(_unsure_mutex);
                           _unsure.erase(shard);
                           _repair_failed.erase(shard);
                         }
                         ++_repairs;
                         _log.info("shard " + std::to_string(shard) + " repaired from a majority of the others");
                         finish_recovery(recovery);
                       });
                     });
}

void Agreements::repair_later(std::shared_ptr<Recovery> recovery) {
  auto& time = _space.context().time();
  const bool overdue = time.now() - *recovery->repair_began >= _repair_wait;
  if (overdue) {
    std::string shards;
    {
      dannan::contract::Lock lock(_unsure_mutex);
      _repair_failed.clear();
      for (const auto& [shard, names] : recovery->damaged) {
        _repair_failed.insert(shard);
        shards += (shards.empty() ? "" : ",") + std::to_string(shard);
      }
    }
    // Said at every try past the bound, so a node that can never repair is
    // plain in its log, not only in INFO.
    _log.error("store repair has not finished in " + std::to_string(_repair_wait.count()) + " ms (shards " + shards +
               "); this node still does not vote, a read of the whole keyspace answers LOADING, and it is tried again every " +
               std::to_string(_repair_wait.count()) + " ms");
  }
  time.after(overdue ? _repair_wait : std::chrono::milliseconds(1000), [this, open = _open, recovery] {
    if (*open) repair(recovery);
  });
}

Agreements::~Agreements() {
  close();
  _space.context().routes().unbind(shard_names);
  _space.context().routes().unbind(commit_notice);
  dannan::contract::Lock lock(_hook->mutex);
  _hook->committed = nullptr;
}

void Agreements::on_committed(Committed committed) {
  dannan::contract::Lock lock(_hook->mutex);
  _hook->committed = std::move(committed);
}

std::string Agreements::operation_id() {
  // The node, this process's durability epoch, and a count: never the same
  // twice, across the cluster and across restarts (40 bytes).
  auto& identity = _space.context().identity();
  const auto node = identity.id();
  const auto epoch = identity.durability_epoch();
  std::string id(node.bytes.begin(), node.bytes.end());
  id.append(epoch.bytes.begin(), epoch.bytes.end());
  const uint64_t count = _next.fetch_add(1);
  for (int shift = 56; shift >= 0; shift -= 8) id.push_back(static_cast<char>(count >> shift));
  return id;
}

void Agreements::change(size_t db, const std::string& key, Change change, std::function<void(Outcome)> done) {
  _registers.change(
      name_of(static_cast<uint16_t>(db), key),
      [open = _open, change = std::move(change)](std::optional<agree::Bytes> current) {
        agree::Changed out;
        // Every one of Mimir's changes finds its own operation in the record.
        out.repeatable = true;
        const auto record = decode_value(current);
        if (!record || !*open) {
          // Not a record, or no one left to change it: left as it is; the
          // outcome says why.
          out.values.push_back(std::move(current));
          return out;
        }
        auto changed = change(*record);
        out.values.push_back(encode(changed.record));
        out.result.assign(changed.result.begin(), changed.result.end());
        return out;
      },
      _deadline, _space.context().time().executor(),
      [this, open = _open, db, key, done = std::move(done)](agree::Outcome outcome) {
        if (!*open) return;
        Outcome out;
        out.committed = outcome.committed;
        out.unknown = outcome.unknown;
        out.why = outcome.why;
        const auto record = outcome.committed ? decode_value(outcome.values.empty() ? std::nullopt : outcome.values[0]) : std::nullopt;
        if (outcome.committed && !record) {
          // The register holds no record: nothing was changed.
          out.committed = false;
          out.why = "the key's stored record cannot be read";
        } else if (outcome.committed) {
          out.record = *record;
          out.result.assign(outcome.result.begin(), outcome.result.end());
          out.version = version_text(outcome.ballot);
          notify(db, key, out.version, out.record);
          _hook->settle(db, key, out.version);
        }
        done(std::move(out));
      });
}

void Agreements::read(size_t db, const std::string& key, std::function<void(Outcome)> done) {
  _registers.read(name_of(static_cast<uint16_t>(db), key), _deadline, _space.context().time().executor(),
                  [open = _open, hook = _hook, db, key, done = std::move(done)](agree::Outcome outcome) {
                    if (!*open) return;
                    Outcome out;
                    out.committed = outcome.committed;
                    out.why = outcome.why;
                    if (outcome.committed) {
                      const auto record = decode_value(outcome.values.empty() ? std::nullopt : outcome.values[0]);
                      out.version = version_text(outcome.ballot);
                      if (record) {
                        out.record = *record;
                        hook->settle(db, key, out.version);
                      } else {
                        out.committed = false;
                        out.why = "the key's stored record cannot be read";
                      }
                    }
                    done(std::move(out));
                  });
}

void Agreements::change_keys(std::vector<Name>, ChangeKeys, std::function<void(KeysOutcome)> done) {
  KeysOutcome refused;
  refused.why = "a change of several keys waits for Dannan's atomic commit across replica sets (ruling 35)";
  _space.context().time().after(std::chrono::milliseconds(0), [open = _open, done = std::move(done), refused] {
    if (*open) done(refused);
  });
}

void Agreements::notify(size_t db, const std::string& key, const std::string& version, const Record& record) {
  auto& context = _space.context();
  // The set the change was made on, as this node last learned it.
  const auto replicas = _registers.serving(shard_of(key, _space.shards())).nodes;
  const auto self = context.identity().id();
  const auto bytes = encode(record);
  const bool carried = !bytes || bytes->size() <= notice_record_limit;
  dannan::net::Writer out;
  out.u16(static_cast<uint16_t>(db));
  out.bytes(bytes_of(key));
  out.bytes(bytes_of(version));
  out.u8(carried ? 1 : 0);
  if (carried && bytes) out.bytes(*bytes);
  const auto payload = out.take();
  for (const auto& peer : context.nodes().active()) {
    if (peer.id == self || std::find(replicas.begin(), replicas.end(), peer.id) == replicas.end()) continue;
    // Best effort: a notice lost leaves that replica's view stale (ruling 5).
    (void)context.routes().call(peer, commit_notice, payload, dannan::sched::FrameType::control, std::chrono::seconds(2), context.time().executor(),
                                [](dannan::net::CallOutcome) {});
  }
}

}  // namespace mimir::cluster
