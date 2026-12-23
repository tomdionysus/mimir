//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

// A write is applied once, or its outcome is told as unknown (0.2.2). A key's
// record forgets an operation 120 s after it, by a later write's clock; a try
// that comes after that must not be applied as if it were the first. Two nodes
// over one store of records, each with its own clocks, and a hook between one
// try and the next, where a node sleeps and the other writes.

#include <gtest/gtest.h>

#include <algorithm>
#include <boost/asio/io_context.hpp>
#include <boost/asio/post.hpp>
#include <chrono>
#include <cstdint>
#include <deque>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "dannan/net/codec.h"
#include "dannan/test/fixtures/crypto_fakes.h"
#include "dannan/test/fixtures/stepped_time.h"
#include "mimir/cluster/register.h"
#include "mimir/command/agreements.h"
#include "mimir/command/database.h"
#include "mimir/test/fixtures/bed.h"

namespace mimir::command {
namespace {

using namespace std::chrono_literals;

const std::string unknown = "-CLUSTERDOWN whether this write was applied is not known\r\n";
const std::string clock_refused = "-CLUSTERDOWN this node's clock does not agree with the cluster's; nothing was written\r\n";

// 0.2.1's record, its decoding and its ageing, as released: what a node not
// yet upgraded does with a record a newer one wrote. Never brought up to date.
namespace v021 {

struct Applied {
  std::string id;
  uint64_t issued_ms = 0;
  std::string reply;
};

struct Record {
  std::optional<std::string> payload;
  std::optional<uint64_t> expires_at;
  std::vector<Applied> applied;
  uint64_t serial = 0;
  bool quicklist = false;
};

constexpr uint64_t horizon_ms = 120'000;
constexpr size_t most = 1024;

std::string text_of(std::span<const uint8_t> bytes) { return {reinterpret_cast<const char*>(bytes.data()), bytes.size()}; }
std::span<const uint8_t> bytes_of(std::string_view text) { return {reinterpret_cast<const uint8_t*>(text.data()), text.size()}; }

cluster::Bytes encode(const Record& record) {
  dannan::net::Writer out;
  out.u8(1);
  out.u8(static_cast<uint8_t>((record.payload ? 1 : 0) | (record.expires_at ? 2 : 0) | (record.quicklist ? 4 : 0)));
  out.u64(record.serial);
  if (record.expires_at) out.u64(*record.expires_at);
  if (record.payload) out.bytes(bytes_of(*record.payload));
  out.u32(static_cast<uint32_t>(record.applied.size()));
  for (const auto& op : record.applied) {
    out.bytes(bytes_of(op.id));
    out.u64(op.issued_ms);
    out.bytes(bytes_of(op.reply));
  }
  return out.take();
}

std::optional<Record> decode(std::span<const uint8_t> bytes) {
  try {
    dannan::net::Reader in(bytes);
    if (in.u8() != 1) return std::nullopt;
    const uint8_t flags = in.u8();
    if (flags & ~7) return std::nullopt;
    Record record;
    record.quicklist = (flags & 4) != 0;
    record.serial = in.u64();
    if (flags & 2) record.expires_at = in.u64();
    if (flags & 1) record.payload = text_of(in.view_bytes(512ull * 1024 * 1024));
    const uint32_t count = in.u32();
    if (count > most) return std::nullopt;
    for (uint32_t i = 0; i < count; ++i) {
      Applied op;
      op.id = text_of(in.view_bytes(64));
      op.issued_ms = in.u64();
      op.reply = text_of(in.view_bytes(512ull * 1024 * 1024));
      record.applied.push_back(std::move(op));
    }
    in.finish();
    if (!record.payload && record.applied.empty()) return std::nullopt;
    return record;
  } catch (const dannan::net::DecodeError&) {
    return std::nullopt;
  }
}

bool note_applied(Record& record, Applied applied) {
  const auto live = [&applied](const Applied& op) { return op.issued_ms + horizon_ms >= applied.issued_ms; };
  if (static_cast<size_t>(std::count_if(record.applied.begin(), record.applied.end(), live)) >= most) return false;
  std::erase_if(record.applied, [&live](const Applied& op) { return !live(op); });
  record.applied.push_back(std::move(applied));
  return true;
}

}  // namespace v021

// The issue time of the entry that holds the bar and the count of drops: the
// greatest that 0.2.1's test of age does not wrap.
constexpr uint64_t never_dropped_ms = std::numeric_limits<uint64_t>::max() - v021::horizon_ms;

// The records of a cluster, as the bytes its nodes store.
struct Store {
  std::map<std::pair<size_t, std::string>, std::optional<cluster::Bytes>> values;
  uint64_t commits = 0;

  cluster::Record record(size_t db, const std::string& key) {
    auto held = cluster::decode_value(values[{db, key}]);
    if (!held) ADD_FAILURE() << "the record of " << key << " cannot be read";
    return held.value_or(cluster::Record{});
  }
  std::string commit(size_t db, const std::string& key, const cluster::Record& record) {
    values[{db, key}] = cluster::encode(record);
    return version(++commits);
  }
  // Versions order as commits do: a fixed-width count.
  static std::string version(uint64_t n) {
    std::string out(8, '\0');
    for (int i = 7; i >= 0; --i, n >>= 8) out[static_cast<size_t>(i)] = static_cast<char>(n & 0xff);
    return out;
  }

  // The record as a 0.2.1 node reads it.
  std::optional<v021::Record> older(size_t db, const std::string& key) {
    const auto& value = values[{db, key}];
    return value ? v021::decode(*value) : std::optional<v021::Record>(v021::Record{});
  }
  // The entries in it that 0.2.1 never drops.
  std::vector<v021::Applied> bars(size_t db, const std::string& key) {
    const auto read = older(db, key);
    if (!read) {
      ADD_FAILURE() << "0.2.1 cannot read the record of " << key;
      return {};
    }
    std::vector<v021::Applied> out;
    for (const auto& op : read->applied)
      if (op.issued_ms == never_dropped_ms) out.push_back(op);
    return out;
  }
  // The string a key holds, as GET answers it.
  std::string value(size_t db, const std::string& key) {
    const auto held = record(db, key);
    if (!held.payload) return test::nil();
    test::Bed scratch;
    EXPECT_EQ(scratch.run({"RESTORE", "x", "0", *held.payload}), test::ok());
    return scratch.run({"GET", "x"});
  }
};

// A try whose accept went out and whose answers were missed.
struct Lost {
  // Whether a majority took the accept.
  bool taken = true;
  // What happens before the next try.
  std::function<void()> meanwhile;
  // Told to the database as unknown, for it to propose again; or tried again
  // within the one change, as Dannan does.
  bool told = false;
  // Nothing is lost: this try commits, and the next fate is the next try's.
  bool commits = false;
};

class Agreed final : public Agreements {
 public:
  Agreed(boost::asio::io_context& io, Store& store, std::string node) : _io(io), _store(store), _node(std::move(node)) {}

  std::string operation_id() override { return _node + "-" + std::to_string(_next++); }

  void change(size_t db, const std::string& key, Change change, std::function<void(Outcome)> done) override {
    change_keys(
        {{db, key}},
        [change = std::move(change)](const std::vector<cluster::Record>& bases) {
          auto changed = change(bases.front());
          return ChangedKeys{{std::move(changed.record)}, std::move(changed.result)};
        },
        [done = std::move(done)](KeysOutcome several) {
          Outcome outcome;
          outcome.committed = several.committed;
          outcome.unknown = several.unknown;
          outcome.why = several.why;
          outcome.result = several.result;
          if (several.committed) {
            outcome.record = several.records.front();
            outcome.version = several.versions.front();
          }
          done(std::move(outcome));
        });
  }

  void change_keys(std::vector<Name> names, ChangeKeys change, std::function<void(KeysOutcome)> done) override {
    ++proposals;
    boost::asio::post(_io, [this, names = std::move(names), change = std::move(change), done = std::move(done)] {
      KeysOutcome outcome;
      for (;;) {
        std::vector<cluster::Record> bases;
        for (const auto& [db, key] : names) bases.push_back(_store.record(db, key));
        auto changed = change(bases);
        std::optional<Lost> loss;
        if (!lost.empty()) {
          loss = std::move(lost.front());
          lost.pop_front();
          if (loss->commits) loss.reset();
        }
        std::vector<std::string> versions;
        if (!loss || loss->taken)
          for (size_t i = 0; i < names.size(); ++i) versions.push_back(_store.commit(names[i].db, names[i].key, changed.records.at(i)));
        if (!loss) {
          outcome.committed = true;
          outcome.records = std::move(changed.records);
          outcome.versions = std::move(versions);
          outcome.result = std::move(changed.result);
          break;
        }
        if (loss->meanwhile) loss->meanwhile();
        if (loss->told) {
          outcome.unknown = true;
          outcome.why = "the answers were lost";
          break;
        }
      }
      if (keep_last)
        late = [this, names, change] {
          std::vector<cluster::Record> bases;
          for (const auto& [db, key] : names) bases.push_back(_store.record(db, key));
          auto changed = change(bases);
          for (size_t i = 0; i < names.size(); ++i) _store.commit(names[i].db, names[i].key, changed.records.at(i));
        };
      boost::asio::post(_io, [done, outcome] { done(outcome); });
    });
  }
  bool several_keys() const override { return true; }
  bool clock_in_bounds() const override { return in_bounds; }

  void read(size_t db, const std::string& key, std::function<void(Outcome)> done) override {
    boost::asio::post(_io, [this, db, key, done = std::move(done)] {
      Outcome outcome;
      outcome.committed = true;
      outcome.record = _store.record(db, key);
      outcome.version = Store::version(++_store.commits);
      done(std::move(outcome));
    });
  }
  void on_committed(Committed committed) override { _committed = std::move(committed); }
  // The notice of the key's last commit reaches this node.
  void hear(size_t db, const std::string& key) { _committed(db, key, Store::version(_store.commits), _store.record(db, key)); }

  // The next tries' fates, in turn; none: a try commits.
  std::deque<Lost> lost;
  // Keep each change after its outcome, as a try still in the network: late
  // runs it again and commits what it gives.
  bool keep_last = false;
  std::function<void()> late;
  bool in_bounds = true;
  int proposals = 0;

 private:
  boost::asio::io_context& _io;
  Store& _store;
  const std::string _node;
  uint64_t _next = 1;
  Committed _committed;
};

struct Node {
  Node(Store& store, const std::string& name) : agreed(std::make_shared<Agreed>(io, store, name)) {
    DatabaseSettings settings;
    settings.databases = 2;
    settings.agreements = agreed;
    settings.time = &steady;
    settings.entropy = &entropy;
    settings.latency_tracking = false;
    database = std::make_unique<Database>(wall, settings);
    session.id = database->next_client_id();
  }

  void settle() {
    io.restart();
    io.run();
  }

  std::string run(const std::vector<std::string>& args) {
    for (;;) {
      std::string out;
      std::optional<std::string> woken;
      const auto executed = database->execute(session, args, out, [&woken](std::string reply) { woken = std::move(reply); });
      if (!executed.wait) return out;
      settle();
      if (executed.postponed && woken && woken->empty()) continue;
      return woken.value_or("<no reply>");
    }
  }

  // Running: both its clocks go on. Suspended: its wall clock alone, put right
  // as it wakes. Paused, as a virtual machine may be: neither.
  void running(std::chrono::milliseconds by) {
    wall.advance(by);
    steady.advance(by);
  }
  void suspended(std::chrono::milliseconds by) { wall.advance(by); }

  boost::asio::io_context io;
  dannan::test::SteppedWall wall;
  dannan::test::SteppedTime steady;
  dannan::test::SeededEntropy entropy{1};
  std::shared_ptr<Agreed> agreed;
  std::unique_ptr<Database> database;
  Session session;
};

struct Two {
  Store store;
  Node a{store, "a"};
  Node b{store, "b"};

  void pass(std::chrono::milliseconds by) {
    a.running(by);
    b.running(by);
  }

  // `args` on node a: taken, its answers lost, and tried again after
  // `meanwhile`. The client is told the outcome is unknown, and the late try
  // has changed nothing the cluster holds.
  void unknown_after(const std::vector<std::string>& args, const std::function<void()>& meanwhile, bool told = false) {
    std::map<std::pair<size_t, std::string>, std::optional<cluster::Bytes>> before;
    a.agreed->lost.push_back({true,
                              [&] {
                                meanwhile();
                                before = store.values;
                              },
                              told});
    EXPECT_EQ(a.run(args), unknown) << args[0];
    EXPECT_TRUE(store.values == before) << args[0] << "'s late try changed what the cluster holds";
  }
};

// Clocks together: the node sleeps past the 120 s, and the other writes.
TEST(CommandAppliedOnce, AWriteForgottenWhileItsNodeSleptIsNotAppliedAgain) {
  Two two;
  two.unknown_after({"INCR", "n"}, [&] {
    two.a.suspended(121s);
    two.b.running(121s);
    EXPECT_EQ(two.b.run({"INCR", "n"}), ":2\r\n");
  });
  EXPECT_EQ(two.store.value(0, "n"), test::bulk("2"));
}

// Paused, it wakes with its clocks where they stood: only what the record says
// was dropped can tell it.
TEST(CommandAppliedOnce, AWriteForgottenWhileItsNodeWasPausedIsNotAppliedAgain) {
  for (const bool told : {false, true}) {
    Two two;
    two.unknown_after(
        {"INCR", "n"},
        [&] {
          two.b.running(121s);
          EXPECT_EQ(two.b.run({"INCR", "n"}), ":2\r\n");
        },
        told);
    EXPECT_EQ(two.store.value(0, "n"), test::bulk("2"));
  }
}

TEST(CommandAppliedOnce, ClocksFurtherApartThanTheWindowDoNotApplyAWriteTwice) {
  Two two;
  two.b.running(115s);
  two.unknown_after({"INCR", "n"}, [&] {
    two.pass(10s);
    EXPECT_EQ(two.b.run({"INCR", "n"}), ":2\r\n");
  });
  EXPECT_EQ(two.store.value(0, "n"), test::bulk("2"));
}

// A try that finds its operation still held answers as the first did, however
// late: it was applied, and is known to have been.
TEST(CommandAppliedOnce, AWriteStillHeldAnswersItsFirstReplyHoweverLate) {
  Two two;
  two.a.agreed->lost.push_back({true, [&] {
                                  two.pass(30s);
                                  two.a.agreed->in_bounds = false;
                                  EXPECT_EQ(two.b.run({"INCR", "n"}), ":2\r\n");
                                }});
  EXPECT_EQ(two.a.run({"INCR", "n"}), ":1\r\n");
  EXPECT_EQ(two.store.value(0, "n"), test::bulk("2"));
}

// A node that knows its clock is wrong writes nothing; the others go on.
TEST(CommandAppliedOnce, ANodeWhoseClockIsOutOfBoundsWritesNothing) {
  Two two;
  two.b.running(1h);
  two.b.agreed->in_bounds = false;
  for (const std::vector<std::string>& args :
       {std::vector<std::string>{"INCR", "n"}, {"MSET", "n", "1", "m", "2"}, {"ACL", "SETUSER", "someone", "on"}, {"CONFIG", "SET", "lua-time-limit", "7"}})
    EXPECT_EQ(two.b.run(args), clock_refused) << args[0];
  EXPECT_EQ(two.b.agreed->proposals, 0);
  EXPECT_EQ(two.b.run({"GET", "n"}), test::nil());
  EXPECT_EQ(two.a.run({"INCR", "n"}), ":1\r\n");
  two.b.agreed->in_bounds = true;
  EXPECT_EQ(two.b.run({"INCR", "n"}), ":2\r\n");
}

TEST(CommandAppliedOnce, AClockFoundOutOfBoundsBetweenTriesLeavesTheOutcomeUnknown) {
  Two two;
  two.a.agreed->lost.push_back({false, [&] { two.a.agreed->in_bounds = false; }});
  EXPECT_EQ(two.a.run({"INCR", "n"}), unknown);
  EXPECT_EQ(two.store.value(0, "n"), test::nil());
}

// A node an hour fast, unnoticed, drops its own writes, so the bar stands an
// hour ahead. That blocks nobody: a first try has never been sent, and a later
// one with nothing dropped since was not applied.
TEST(CommandAppliedOnce, ABarFarAheadBlocksNoNewWrite) {
  Two two;
  two.b.running(1h);
  EXPECT_EQ(two.b.run({"INCR", "n"}), ":1\r\n");
  two.pass(121s);
  EXPECT_EQ(two.b.run({"INCR", "n"}), ":2\r\n");
  EXPECT_EQ(two.a.run({"INCR", "n"}), ":3\r\n");
  two.a.agreed->lost.push_back({false, [&] { two.pass(1s); }});
  EXPECT_EQ(two.a.run({"INCR", "n"}), ":4\r\n");
  // Lost and told so, then proposed again.
  two.a.agreed->lost.push_back({false, [&] { two.pass(1s); }, true});
  EXPECT_EQ(two.a.run({"INCR", "n"}), ":5\r\n");
}

// The same bar, and a try of a write that it did drop: on a node whose clock
// is right, and on one paused for over 240 s whose clock stands in the past,
// to which the bar looks as a fast node's would.
TEST(CommandAppliedOnce, ABarFarAheadStillStopsALateTry) {
  for (const bool paused : {false, true}) {
    Two two;
    two.b.running(1h);
    two.unknown_after({"INCR", "n"}, [&] {
      for (const char* reply : {":2\r\n", ":3\r\n"}) {
        two.b.running(125s);
        if (!paused) two.a.suspended(125s);
        EXPECT_EQ(two.b.run({"INCR", "n"}), reply);
      }
    });
    EXPECT_EQ(two.store.value(0, "n"), test::bulk("3")) << (paused ? "paused" : "clock right");
  }
}

// Something was dropped between the tries, but older than this write: it is
// not what was dropped, so it was not applied, and goes on.
TEST(CommandAppliedOnce, ATryNewerThanWhatWasDroppedGoesOn) {
  Two two;
  EXPECT_EQ(two.a.run({"INCR", "n"}), ":1\r\n");
  two.pass(121s);
  two.a.agreed->lost.push_back({false, [&] {
                                  two.pass(1s);
                                  EXPECT_EQ(two.b.run({"INCR", "n"}), ":2\r\n");
                                }});
  EXPECT_EQ(two.a.run({"INCR", "n"}), ":3\r\n");
}

// A try after its 15 s applies nothing, whichever clock shows it, with no
// other write to have dropped anything; and so does one whose issue time its
// wall clock, set back, now has in the future.
TEST(CommandAppliedOnce, ATryPastItsTimeAppliesNothing) {
  struct Case {
    const char* name;
    std::chrono::milliseconds wall;
    std::chrono::milliseconds steady;
    bool applied;
  };
  for (const auto& [name, wall, steady, applied] :
       {Case{"the wall clock alone", 15001ms, 0ms, false}, Case{"the steady clock alone", 0ms, 15001ms, false}, Case{"set back past 5 s", -5001ms, 0ms, false},
        Case{"15 s exactly", 15000ms, 15000ms, true}, Case{"set back 5 s exactly", -5000ms, 0ms, true}}) {
    Two two;
    two.a.agreed->lost.push_back({false, [&] {
                                    two.a.wall.advance(wall);
                                    two.a.steady.advance(steady);
                                  }});
    EXPECT_EQ(two.a.run({"INCR", "n"}), applied ? ":1\r\n" : unknown) << name;
    EXPECT_EQ(two.store.value(0, "n"), applied ? test::bulk("1") : test::nil()) << name;
  }
}

// A blocking pop is an operation from when it is served, not from when it
// began to wait.
TEST(CommandAppliedOnce, ABlockingPopThatWaitedLongIsServed) {
  Two two;
  std::string out;
  std::optional<std::string> woken;
  const auto executed = two.a.database->execute(two.a.session, {"BLPOP", "l", "0"}, out, [&woken](std::string reply) { woken = std::move(reply); });
  ASSERT_TRUE(executed.wait);
  two.a.settle();
  ASSERT_FALSE(woken);
  two.pass(300s);
  EXPECT_EQ(two.b.run({"RPUSH", "l", "x"}), ":1\r\n");
  two.a.agreed->hear(0, "l");
  two.a.settle();
  EXPECT_EQ(woken.value_or("<no reply>"), test::array({test::bulk("l"), test::bulk("x")}));
}

// What was dropped is remembered whatever becomes of the key: each way it can
// go writes the next record, and the late try must still find the bar there.
TEST(CommandAppliedOnce, WhatWasDroppedOutlivesTheKey) {
  struct Way {
    const char* name;
    std::function<void(Two&)> go;
  };
  const auto by = [](std::vector<std::string> args) {
    return [args = std::move(args)](Two& two) {
      const auto reply = two.b.run(args);
      EXPECT_NE(reply.substr(0, 1), "-") << reply;
    };
  };
  const std::vector<Way> ways{
      {"deleted", by({"DEL", "n"})},
      {"written over", by({"SET", "n", "9"})},
      {"renamed", by({"RENAME", "n", "m"})},
      {"moved", by({"MOVE", "n", "1"})},
      {"its database flushed", by({"FLUSHDB"})},
      {"all flushed", by({"FLUSHALL"})},
      {"swapped", by({"SWAPDB", "0", "1"})},
      {"expired",
       [](Two& two) {
         EXPECT_EQ(two.b.run({"PEXPIRE", "n", "100"}), ":1\r\n");
         two.b.running(200ms);
         EXPECT_EQ(two.b.run({"GET", "n"}), test::nil());
         two.b.settle();
         EXPECT_FALSE(two.store.record(0, "n").payload);
       }},
      {"migrated",
       [](Two& two) {
         MigrateJob job;
         job.items.push_back({"n", two.store.record(0, "n").payload.value_or(""), 0});
         std::optional<std::string> reply;
         two.b.database->finish_migrate(two.b.session, job, {{"+OK", "+OK"}, false, false}, [&reply](std::string bytes) { reply = std::move(bytes); });
         two.b.settle();
         EXPECT_EQ(reply.value_or("<no reply>"), test::ok());
         EXPECT_FALSE(two.store.record(0, "n").payload);
       }},
  };
  for (const auto& [name, go] : ways) {
    SCOPED_TRACE(name);
    Two two;
    two.unknown_after({"INCR", "n"}, [&] {
      two.b.running(121s);
      EXPECT_EQ(two.b.run({"INCR", "n"}), ":2\r\n");
      go(two);
    });
    EXPECT_EQ(two.store.bars(0, "n").size(), 1u);
  }
}

// The named orders (TODO/2026-12-11-named-orders.md), each made by a lost try
// and what happens before the next, never by chance.

// Order 1: a write is taken, its answers lost, another node's write commits on
// top, and the first is tried again. Each counts once, and each client is told
// its own result: the record is read before a write is applied.
TEST(CommandAppliedOnce, ARetryAfterAnotherWriteAppliesEachOnce) {
  for (const bool told : {false, true}) {
    SCOPED_TRACE(told ? "told unknown" : "tried within the change");
    Two two;
    two.a.agreed->lost.push_back({true, [&] { EXPECT_EQ(two.b.run({"INCRBY", "n", "10"}), ":15\r\n"); }, told});
    EXPECT_EQ(two.a.run({"INCRBY", "n", "5"}), ":5\r\n");
    EXPECT_EQ(two.store.value(0, "n"), test::bulk("15"));
  }
}

// Order 4: the release script commits and its answers are lost, another client
// takes the lock, and the release is tried again. The new owner keeps it, and
// the first is told 1: the record holds for scripts as for commands.
TEST(CommandAppliedOnce, AReleaseTriedAgainAfterTheLockChangedHandsKeepsTheNewOwner) {
  const std::string release = "if redis.call('GET', KEYS[1]) == ARGV[1] then return redis.call('DEL', KEYS[1]) else return 0 end";
  Two two;
  ASSERT_EQ(two.a.run({"SET", "lock", "a", "NX"}), test::ok());
  two.a.agreed->lost.push_back({true, [&] { EXPECT_EQ(two.b.run({"SET", "lock", "b", "NX"}), test::ok()); }});
  EXPECT_EQ(two.a.run({"EVAL", release, "1", "lock", "a"}), ":1\r\n");
  EXPECT_EQ(two.store.value(0, "lock"), test::bulk("b"));
}

// Order 10, its first half: the key is deleted between the tries. The retry is
// told its first result and the key stays gone: the record does not go with
// the key.
TEST(CommandAppliedOnce, ARetryAfterTheKeyWasDeletedLeavesItGone) {
  Two two;
  two.a.agreed->lost.push_back({true, [&] { EXPECT_EQ(two.b.run({"DEL", "n"}), ":1\r\n"); }});
  EXPECT_EQ(two.a.run({"INCRBY", "n", "5"}), ":5\r\n");
  EXPECT_EQ(two.store.value(0, "n"), test::nil());
}

// Order 11: an expiry is judged at the time the write was issued, by the clock
// of the node that took it. A node behind finds the lock held, a node ahead
// finds it expired; and a try made later keeps the expiry the first set.
TEST(CommandAppliedOnce, AnExpiryIsJudgedByTheIssuingNodesClockAtItsIssue) {
  {
    Two two;
    two.b.running(11s);
    ASSERT_EQ(two.a.run({"SET", "k", "a", "NX", "PX", "10000"}), test::ok());
    EXPECT_EQ(two.a.run({"SET", "k", "c", "NX"}), test::nil()) << "the node behind";
    EXPECT_EQ(two.b.run({"SET", "k", "b", "NX"}), test::ok()) << "the node ahead";
    EXPECT_EQ(two.store.value(0, "k"), test::bulk("b"));
  }
  for (const bool taken : {false, true}) {
    SCOPED_TRACE(taken ? "the first try taken" : "the first try not taken");
    Two two;
    const auto issued = two.a.wall.unix_ms();
    two.a.agreed->lost.push_back({taken, [&] { two.a.running(3s); }});
    EXPECT_EQ(two.a.run({"SET", "k", "a", "NX", "PX", "10000"}), test::ok());
    EXPECT_EQ(two.store.record(0, "k").expires_at, std::optional<uint64_t>(issued + 10'000));
  }
}

// Order 12: a result the value does not fix. The retry is told the result
// that was committed, and nothing more is taken: the reply is kept in the
// record.
TEST(CommandAppliedOnce, ARetryIsToldTheResultThatWasCommitted) {
  for (const std::vector<std::string>& pop : {std::vector<std::string>{"SPOP", "s"}, {"EVAL", "return redis.call('SPOP', KEYS[1])", "1", "s"}}) {
    SCOPED_TRACE(pop[0]);
    Two two;
    ASSERT_EQ(two.a.run({"SADD", "s", "x", "y", "z"}), ":3\r\n");
    two.a.agreed->lost.push_back({true, {}});
    const auto taken = two.a.run(pop);
    ASSERT_EQ(taken.substr(0, 1), "$") << taken;
    two.b.agreed->hear(0, "s");
    two.b.settle();
    EXPECT_EQ(two.b.run({"SCARD", "s"}), ":2\r\n");
    EXPECT_EQ(two.b.run({"SISMEMBER", "s", taken.substr(taken.find("\r\n") + 2, 1)}), ":0\r\n") << "the member told is still there";
  }
}

// The keyspace events a node pushes to a pattern subscriber, as "channel message".
struct Heard {
  explicit Heard(Node& node) {
    session.id = node.database->next_client_id();
    session.push = [this](std::string bytes) {
      std::vector<std::string> parts;
      for (size_t at = 0; (at = bytes.find('$', at)) != std::string::npos;) {
        const size_t end = bytes.find("\r\n", at);
        const size_t n = std::stoul(bytes.substr(at + 1, end - at - 1));
        parts.push_back(bytes.substr(end + 2, n));
        at = end + 2 + n;
      }
      if (parts.size() == 4 && parts[0] == "pmessage") events.push_back(parts[2] + " " + parts[3]);
    };
    EXPECT_EQ(node.run({"CONFIG", "SET", "notify-keyspace-events", "KEA"}), test::ok());
    std::string out;
    node.database->execute(session, {"PSUBSCRIBE", "__key*@*__:*"}, out, [](std::string) {});
    node.settle();
  }
  std::vector<std::string> take() { return std::exchange(events, {}); }

  Session session;
  std::vector<std::string> events;
};

// Order 14: a write tried again raises one event, on the node that took it,
// once it knows the write committed. A node that hears of the commit by notice
// raises none, and a write whose outcome stays unknown raises none anywhere.
TEST(CommandAppliedOnce, AWriteTriedAgainRaisesOneEvent) {
  const std::vector<std::string> once{"__keyspace@0__:n incrby", "__keyevent@0__:incrby n"};
  for (const std::vector<std::string>& write : {std::vector<std::string>{"INCRBY", "n", "5"}, {"EVAL", "return redis.call('INCRBY', KEYS[1], 5)", "1", "n"}}) {
    SCOPED_TRACE(write[0]);
    for (const bool taken : {false, true}) {
      SCOPED_TRACE(taken ? "the first try taken" : "the first try not taken");
      Two two;
      Heard on_a(two.a);
      Heard on_b(two.b);
      two.a.agreed->lost.push_back({taken, [&] { two.pass(1s); }});
      EXPECT_EQ(two.a.run(write), ":5\r\n");
      EXPECT_EQ(on_a.take(), once);
      two.b.agreed->hear(0, "n");
      two.b.settle();
      EXPECT_EQ(on_b.take(), std::vector<std::string>{}) << "a node that heard by notice announced it";
    }
    // Taken and told unknown to the database, which proposes again and finds
    // it applied: known after all, and announced once.
    {
      Two two;
      Heard on_a(two.a);
      two.a.agreed->lost.push_back({true, {}, true});
      EXPECT_EQ(two.a.run(write), ":5\r\n");
      EXPECT_EQ(on_a.take(), once) << "told unknown, then found applied";
    }
    // Taken, and forgotten by its record before the retry: the write stands,
    // its outcome stays unknown, and nobody announces it.
    // A script's body is shared once it has run, by a load of its own; loaded
    // first, the late try is the only thing that could change the store.
    Two two;
    if (write[0] == "EVAL") {
      EXPECT_EQ(two.a.run({"SCRIPT", "LOAD", write[1]}), test::bulk(sha1_hex(write[1])));
    }
    Heard on_a(two.a);
    Heard on_b(two.b);
    two.unknown_after(write, [&] {
      two.b.running(121s);
      EXPECT_EQ(two.b.run({"INCR", "n"}), ":6\r\n");
    });
    EXPECT_EQ(on_a.take(), std::vector<std::string>{}) << "an unknown outcome was announced";
    // INCR's event is "incrby", as Valkey's is.
    EXPECT_EQ(on_b.take(), once);
    EXPECT_EQ(two.store.value(0, "n"), test::bulk("6"));
    if (write[0] == "EVAL") {
      // The body is held once, by the one load: loading it first hid no second.
      size_t scripts = 0;
      for (const auto& [at, held] : two.store.values)
        if (at.first == 0xffff && at.second.starts_with("script:")) ++scripts;
      EXPECT_EQ(scripts, 1u);
      const auto script = two.store.record(0xffff, "script:" + sha1_hex(write[1]));
      EXPECT_EQ(script.payload, std::optional<std::string>(write[1]));
      EXPECT_EQ(script.applied.size(), 1u) << "the body was loaded more than once";
    }
  }
}

// MIGRATE's removal of a key it moved is an operation too: tried late, it must
// not take out a value written since, the same though it be.
TEST(CommandAppliedOnce, ALateRemovalLeavesWhatWasWrittenSince) {
  Two two;
  EXPECT_EQ(two.a.run({"SET", "n", "v"}), test::ok());
  MigrateJob job;
  job.items.push_back({"n", two.store.record(0, "n").payload.value_or(""), 0});
  two.a.agreed->lost.push_back({true, [&] {
                                  two.b.running(121s);
                                  EXPECT_EQ(two.b.run({"SET", "n", "v"}), test::ok());
                                }});
  two.a.database->finish_migrate(two.a.session, job, {{"+OK", "+OK"}, false, false}, [](std::string) {});
  two.a.settle();
  EXPECT_TRUE(two.a.agreed->lost.empty());
  EXPECT_EQ(two.store.value(0, "n"), test::bulk("v"));
}

// MIGRATE answers from its removal's outcome, never before it (M3 2.5): a
// removal that leaves the key, here because a write came first, is an error
// naming the key, not an OK with the key on both sides. Enabled with M3's
// MIGRATE.
TEST(ClusterMigrate, DISABLED_MigrateAnswersAnErrorWhenRemovingTheMovedKeyFails) {
  Two two;
  EXPECT_EQ(two.a.run({"SET", "n", "v"}), test::ok());
  MigrateJob job;
  job.items.push_back({"n", two.store.record(0, "n").payload.value_or(""), 0});
  two.a.agreed->lost.push_back({true, [&] {
                                  two.b.running(121s);
                                  EXPECT_EQ(two.b.run({"SET", "n", "v"}), test::ok());
                                }});
  std::optional<std::string> answered;
  two.a.database->finish_migrate(two.a.session, job, {{"+OK", "+OK"}, false, false}, [&](std::string reply) { answered = std::move(reply); });
  two.a.settle();
  EXPECT_EQ(two.store.value(0, "n"), test::bulk("v"));
  EXPECT_EQ(answered,
            std::optional<std::string>("-ERR MIGRATE: key 'n' changed while it was moving; the target has its earlier value and it is kept here\r\n"));
}

// The users, the settings and the function libraries are records as keys are:
// a late change must not undo one made since.
TEST(CommandAppliedOnce, TheClustersOwnRecordsFollowTheRule) {
  const auto library = [](const std::string& name) { return "#!lua name=" + name + "\nserver.register_function('" + name + "_f', function() return 1 end)"; };
  const std::vector<std::pair<std::vector<std::string>, std::vector<std::string>>> changes{
      {{"ACL", "SETUSER", "someone", "on"}, {"ACL", "SETUSER", "someone", "off"}},
      {{"CONFIG", "SET", "lua-time-limit", "7"}, {"CONFIG", "SET", "lua-time-limit", "9"}},
      {{"FUNCTION", "LOAD", library("one")}, {"FUNCTION", "LOAD", library("two")}},
  };
  for (const auto& [late, since] : changes) {
    Two two;
    two.unknown_after(late, [&, &change = since] {
      two.b.running(121s);
      const auto reply = two.b.run(change);
      EXPECT_NE(reply.substr(0, 1), "-") << reply;
    });
  }
}

// A script's body gets no bar: a 0.2.1 node reads the newest issue time in its
// record as when it was last loaded. Loaded twice, it is the same body.
TEST(CommandAppliedOnce, AScriptsRecordHasNoBar) {
  Two two;
  const std::string body = "return 'hi'";
  const auto sha = test::bulk(sha1_hex(body));
  two.a.agreed->lost.push_back({true, [&] {
                                  two.b.running(121s);
                                  EXPECT_EQ(two.b.run({"SCRIPT", "LOAD", body}), sha);
                                }});
  EXPECT_EQ(two.a.run({"SCRIPT", "LOAD", body}), sha);
  EXPECT_TRUE(two.store.bars(0xffff, "script:" + sha1_hex(body)).empty());
}

// Of several keys, an operation is in all of its records or was in none: one
// that still holds it answers for those that have dropped it.
TEST(CommandAppliedOnce, AnOperationHeldInOneOfItsRecordsWasApplied) {
  for (const char* dropped : {"from", "to"}) {
    Two two;
    EXPECT_EQ(two.a.run({"RPUSH", "from", "1", "2", "3"}), ":3\r\n");
    two.a.agreed->lost.push_back({true, [&] {
                                    two.b.running(121s);
                                    EXPECT_NE(two.b.run({"RPUSH", dropped, "x"}).substr(0, 1), "-");
                                  }});
    EXPECT_EQ(two.a.run({"LMOVE", "from", "to", "LEFT", "RIGHT"}), test::bulk("1")) << dropped;
    EXPECT_EQ(two.store.bars(0, dropped).size(), 1u) << dropped;
    two.b.agreed->hear(0, "from");
    two.b.agreed->hear(0, "to");
    EXPECT_EQ(two.b.run({"LLEN", "from"}), dropped == std::string("from") ? ":3\r\n" : ":2\r\n") << dropped;
    EXPECT_EQ(two.b.run({"LLEN", "to"}), dropped == std::string("to") ? ":2\r\n" : ":1\r\n") << dropped;
  }
}

TEST(CommandAppliedOnce, AnOperationDroppedFromAllItsRecordsIsNotAppliedAgain) {
  Two two;
  EXPECT_EQ(two.a.run({"RPUSH", "from", "1", "2", "3"}), ":3\r\n");
  two.unknown_after({"LMOVE", "from", "to", "LEFT", "RIGHT"}, [&] {
    two.b.running(121s);
    EXPECT_EQ(two.b.run({"RPUSH", "from", "x"}), ":3\r\n");
    EXPECT_EQ(two.b.run({"RPUSH", "to", "x"}), ":2\r\n");
  });
}

// A cluster is upgraded one node at a time: 0.2.1 reads the record, never
// drops the bar, and writes it back as it was.
TEST(CommandAppliedOnce, AnOlderNodeKeepsTheBar) {
  Two two;
  EXPECT_EQ(two.a.run({"INCR", "n"}), ":1\r\n");
  EXPECT_EQ(two.b.run({"INCR", "n"}), ":2\r\n");
  EXPECT_TRUE(two.store.bars(0, "n").empty()) << "nothing has been dropped";
  two.unknown_after({"INCR", "n"}, [&] {
    two.b.running(121s);
    EXPECT_EQ(two.b.run({"INCR", "n"}), ":4\r\n");
    const auto bar = two.store.bars(0, "n");
    ASSERT_EQ(bar.size(), 1u);
    auto record = two.store.older(0, "n");
    ASSERT_TRUE(record);
    // Every other entry is far past its time by this write's clock.
    ASSERT_TRUE(v021::note_applied(*record, {"older-1", two.b.wall.unix_ms() + 3'600'000, "+OK\r\n"}));
    EXPECT_EQ(record->applied.size(), 2u);
    ++record->serial;
    two.store.values[{0, "n"}] = v021::encode(*record);
    const auto kept = two.store.bars(0, "n");
    ASSERT_EQ(kept.size(), 1u);
    EXPECT_EQ(kept[0].id, bar[0].id);
    EXPECT_EQ(kept[0].reply, bar[0].reply);
  });
  EXPECT_EQ(two.store.value(0, "n"), test::bulk("4"));
}

// A record 0.2.1 filled is read and written. Set to 0.2.1's bound of 1,024,
// the bar takes one of the places, so the first write that drops anything
// needs two to have aged.
TEST(CommandAppliedOnce, ARecordAnOlderNodeFilledIsReadAndWritten) {
  Two two;
  EXPECT_EQ(two.a.run({"CONFIG", "SET", "mimir-max-applied", "1024"}), test::ok());
  EXPECT_EQ(two.a.run({"SET", "n", "0"}), test::ok());
  auto full = two.store.older(0, "n");
  ASSERT_TRUE(full);
  full->applied.clear();
  const uint64_t start = two.a.wall.unix_ms();
  for (size_t i = 0; i < v021::most; ++i) full->applied.push_back({"older-" + std::to_string(i), start + i, "+OK\r\n"});
  two.store.values[{0, "n"}] = v021::encode(*full);

  const std::string refused = "-ERR too many writes to this key are in flight (mimir-max-applied is 1024); try again\r\n";
  two.pass(120s);
  EXPECT_EQ(two.a.run({"INCR", "n"}), refused) << "none has aged";
  two.pass(1ms);
  EXPECT_EQ(two.a.run({"INCR", "n"}), refused) << "one has aged, and the bar needs its place";
  two.pass(1ms);
  EXPECT_EQ(two.a.run({"INCR", "n"}), ":1\r\n") << "two have aged";
  const auto written = two.store.older(0, "n");
  ASSERT_TRUE(written);
  EXPECT_EQ(written->applied.size(), v021::most);
  EXPECT_EQ(two.store.bars(0, "n").size(), 1u);
  // With the bar there, one aged entry makes the place.
  two.pass(1ms);
  EXPECT_EQ(two.b.run({"INCR", "n"}), ":2\r\n");
  EXPECT_EQ(two.store.older(0, "n")->applied.size(), v021::most);
  EXPECT_EQ(two.store.value(0, "n"), test::bulk("2"));
}

// A key takes writes as fast as they come (the capability principle): a node's
// finished operations leave the record when it next writes the key, so its
// steady writes never meet the bound on operations in flight. 3,000 in 30 s
// from one node, then from two in turn.
TEST(CommandAppliedOnce, AKeyWrittenFasterThanTheBoundInItsHorizonTakesEveryWrite) {
  {
    Two two;
    for (int i = 1; i <= 3'000; ++i) {
      two.pass(10ms);
      ASSERT_EQ(two.a.run({"INCR", "n"}), ":" + std::to_string(i) + "\r\n") << "write " << i;
    }
    EXPECT_EQ(two.store.value(0, "n"), test::bulk("3000"));
  }
  {
    Two two;
    for (int i = 1; i <= 3'000; ++i) {
      two.pass(10ms);
      auto& node = i % 2 ? two.a : two.b;
      ASSERT_EQ(node.run({"INCR", "n"}), ":" + std::to_string(i) + "\r\n") << "write " << i;
    }
    EXPECT_EQ(two.store.value(0, "n"), test::bulk("3000"));
  }
}

// A node forgets an operation of its own once no try of it can apply it: the
// final reply given, a later write of the node's, then a late try of the
// first, which changes nothing (a batched write's batch is emptied at its
// final outcome: the maintainer, 2026-12-23). Once the try is gone, the next
// write has forgotten it. The forgetting was red first.
TEST(CommandAppliedOnce, ANodeForgetsItsOwnOperationOnlyOnceNoTryOfItCanRun) {
  Two two;
  two.a.agreed->keep_last = true;
  two.pass(10ms);
  EXPECT_EQ(two.a.run({"INCR", "n"}), ":1\r\n");
  two.a.agreed->keep_last = false;
  const std::string first = two.store.record(0, "n").applied.at(0).id;
  two.pass(10ms);
  EXPECT_EQ(two.a.run({"INCR", "n"}), ":2\r\n");
  ASSERT_TRUE(two.a.agreed->late);
  two.a.agreed->late();
  EXPECT_EQ(two.store.value(0, "n"), test::bulk("2")) << "a late try was applied twice";
  two.a.agreed->late = nullptr;
  two.pass(10ms);
  EXPECT_EQ(two.a.run({"INCR", "n"}), ":3\r\n");
  const auto record = two.store.record(0, "n");
  EXPECT_FALSE(record.find(first)) << "kept after no try of it could run";
  EXPECT_EQ(record.applied.size(), 1u) << "the node's finished operations are kept";
  EXPECT_EQ(record.drops, 0u) << "a forgotten operation is not a drop";
}

// The operations of a node's that a record keeps after each of its writes: the
// last alone (m4-write-rate 3.1).
TEST(CommandAppliedOnce, ARecordKeepsOnlyItsNodesOpenOperations) {
  Two two;
  for (int i = 1; i <= 2'000; ++i) {
    two.pass(10ms);
    ASSERT_EQ(two.a.run({"INCR", "n"}), ":" + std::to_string(i) + "\r\n") << "write " << i;
    ASSERT_EQ(two.store.record(0, "n").applied.size(), 1u) << "after write " << i;
  }
}

// X's answers are lost and it is proposed again; meanwhile Y, from the same
// node, commits to the key. X is open, so Y keeps it, and X's retry finds it.
TEST(CommandAppliedOnce, AnOpenOperationIsNeverForgottenByItsOwnNode) {
  Two two;
  Session other;
  other.id = two.a.database->next_client_id();
  two.a.agreed->lost.push_back({true, nullptr, true});
  std::optional<std::string> x, y;
  std::string out;
  ASSERT_TRUE(two.a.database->execute(two.a.session, {"INCR", "n"}, out, [&x](std::string reply) { x = std::move(reply); }).wait);
  ASSERT_TRUE(two.a.database->execute(other, {"INCR", "n"}, out, [&y](std::string reply) { y = std::move(reply); }).wait);
  two.a.settle();
  EXPECT_EQ(x, ":1\r\n");
  EXPECT_EQ(y, ":2\r\n");
  EXPECT_EQ(two.store.value(0, "n"), test::bulk("2"));
}

// b's X is taken and its answers lost; a writes the key 100 times before X is
// tried again, which finds X and answers its first reply.
TEST(CommandAppliedOnce, ANodeNeverForgetsAnotherNodesOperation) {
  Two two;
  two.b.agreed->lost.push_back({true, [&] {
                                  for (int i = 2; i <= 101; ++i) EXPECT_EQ(two.a.run({"INCR", "n"}), ":" + std::to_string(i) + "\r\n");
                                }});
  EXPECT_EQ(two.b.run({"INCR", "n"}), ":1\r\n");
  EXPECT_EQ(two.store.value(0, "n"), test::bulk("101"));
}

// Forgetting is not dropping: after 1,000 writes from two nodes, nothing has
// been counted dropped.
TEST(CommandAppliedOnce, ForgettingFinishedOperationsLeavesNoDropRecord) {
  Two two;
  for (int i = 1; i <= 1'000; ++i) {
    two.pass(10ms);
    ASSERT_EQ((i % 2 ? two.a : two.b).run({"INCR", "n"}), ":" + std::to_string(i) + "\r\n");
  }
  const auto record = two.store.record(0, "n");
  EXPECT_EQ(record.drops, 0u);
  EXPECT_EQ(record.bar_ms, 0u);
}

// Operations no running node issued (a process before a restart) are not
// forgotten; they stay 120 s, then drop with the bar set, as before.
TEST(CommandAppliedOnce, AnOrphanedEpochsOperationsAgeOutByTheHorizon) {
  Two two;
  const uint64_t issued = two.a.wall.unix_ms();
  cluster::Record orphaned;
  orphaned.applied.push_back({"dead-1", issued, ":1\r\n"});
  two.store.commit(0, "n", orphaned);
  two.pass(10ms);
  EXPECT_EQ(two.a.run({"INCR", "n"}), ":1\r\n");
  EXPECT_TRUE(two.store.record(0, "n").find("dead-1")) << "an orphan was forgotten";
  two.pass(121s);
  EXPECT_EQ(two.a.run({"INCR", "n"}), ":2\r\n");
  const auto record = two.store.record(0, "n");
  EXPECT_FALSE(record.find("dead-1"));
  EXPECT_EQ(record.drops, 1u);
  EXPECT_EQ(record.bar_ms, issued);
}

// A record longer than the setting is still read, installed and served: the
// setting bounds only growing it.
TEST(CommandAppliedOnce, ARecordLongerThanTheBoundIsStillRead) {
  Two two;
  EXPECT_EQ(two.a.run({"SET", "n", "5"}), test::ok());
  auto record = two.store.record(0, "n");
  const uint64_t issued = two.a.wall.unix_ms();
  for (const std::string id : {"dead-1", "dead-2", "dead-3"}) record.applied.push_back({id, issued, ":1\r\n"});
  two.store.commit(0, "n", record);
  EXPECT_EQ(two.a.run({"CONFIG", "SET", "mimir-max-applied", "2"}), test::ok());
  two.b.agreed->hear(0xffff, "config");
  two.b.agreed->hear(0, "n");
  EXPECT_EQ(two.b.run({"GET", "n"}), test::bulk("5"));
  two.pass(10ms);
  EXPECT_EQ(two.b.run({"INCR", "n"}), "-ERR too many writes to this key are in flight (mimir-max-applied is 2); try again\r\n");
  EXPECT_EQ(two.b.run({"GET", "n"}), test::bulk("5"));
}

// mimir-max-applied: 16,384 by default, between 2 and 65,536, the same on
// every node; a write it refuses names it and its value (the capability
// principle: a protective bound Redis lacks is a setting, and says so).
TEST(CommandAppliedOnce, TheBoundOnARecordIsASettingItsRefusalNames) {
  Two two;
  const auto get = [](const std::string& value) { return "*2\r\n$17\r\nmimir-max-applied\r\n" + test::bulk(value); };
  EXPECT_EQ(two.a.run({"CONFIG", "GET", "mimir-max-applied"}), get("16384"));
  for (const std::string bad : {"1", "65537"})
    EXPECT_EQ(two.a.run({"CONFIG", "SET", "mimir-max-applied", bad}),
              "-ERR CONFIG SET failed (possibly related to argument 'mimir-max-applied') - argument must be between 2 and 65536 inclusive\r\n");
  EXPECT_EQ(two.a.run({"CONFIG", "SET", "mimir-max-applied", "3"}), test::ok());
  two.b.agreed->hear(0xffff, "config");  // the settings' record, in the cluster's own database
  EXPECT_EQ(two.b.run({"CONFIG", "GET", "mimir-max-applied"}), get("3"));

  const uint64_t issued = two.a.wall.unix_ms();
  cluster::Record orphaned;
  for (const std::string id : {"dead-1", "dead-2", "dead-3"}) orphaned.applied.push_back({id, issued, ":1\r\n"});
  two.store.commit(0, "n", orphaned);
  two.pass(10ms);
  EXPECT_EQ(two.b.run({"INCR", "n"}), "-ERR too many writes to this key are in flight (mimir-max-applied is 3); try again\r\n");
  EXPECT_EQ(two.a.run({"CONFIG", "SET", "mimir-max-applied", "4"}), test::ok());
  two.b.agreed->hear(0xffff, "config");
  EXPECT_EQ(two.b.run({"INCR", "n"}), ":1\r\n");
}

// Per-register batching (m4-write-rate 3.2): a node keeps one change of a key
// in flight; the writes that come meanwhile go together in the next.

// Connections of one node, each sending a command before any round has run.
struct Crowd {
  Crowd(Node& node_, size_t count) : node(node_), sessions(count), replies(count) {
    for (auto& session : sessions) session.id = node.database->next_client_id();
  }
  void send(size_t i, const std::vector<std::string>& args) {
    std::string out;
    const auto executed = node.database->execute(sessions[i], args, out, [this, i](std::string reply) { replies[i] = std::move(reply); });
    if (!executed.wait) replies[i] = out;
  }
  void send_all(const std::vector<std::string>& args) {
    for (size_t i = 0; i < sessions.size(); ++i) send(i, args);
  }
  // The replies of INCRs: 1 to n, each once.
  bool counted(size_t from = 0) const {
    std::vector<std::string> got;
    for (size_t i = from; i < replies.size(); ++i) got.push_back(replies[i].value_or("<no reply>"));
    std::vector<std::string> want;
    for (size_t n = 1; n <= got.size(); ++n) want.push_back(":" + std::to_string(n) + "\r\n");
    std::sort(got.begin(), got.end());
    std::sort(want.begin(), want.end());
    return got == want;
  }

  Node& node;
  std::vector<Session> sessions;
  std::vector<std::optional<std::string>> replies;
};

TEST(CommandBatch, ConcurrentWritesToOneKeyShareOneRound) {
  Two two;
  Crowd crowd(two.a, 100);
  crowd.send_all({"INCR", "n"});
  two.a.settle();
  EXPECT_LE(two.a.agreed->proposals, 2);
  EXPECT_TRUE(crowd.counted());
  EXPECT_EQ(two.store.value(0, "n"), test::bulk("100"));
}

// The batch's accept taken and its answers lost: proposed again with the
// same operations, every reply is its first and each write counts once.
TEST(CommandBatch, ABatchRetriedAfterAnUnknownOutcomeAppliesEachWriteOnce) {
  Two two;
  two.a.agreed->lost.push_back({.taken = true, .meanwhile = {}, .told = false, .commits = true});
  two.a.agreed->lost.push_back({.taken = true, .meanwhile = {}, .told = true});
  Crowd crowd(two.a, 50);
  crowd.send_all({"INCR", "n"});
  two.a.settle();
  EXPECT_EQ(two.a.agreed->proposals, 3);
  EXPECT_TRUE(crowd.counted());
  EXPECT_EQ(two.store.value(0, "n"), test::bulk("50"));
}

// Not taken and told unknown, past its time: each write of the batch is told
// unknown, and none of them applied.
TEST(CommandBatch, ABatchWhoseOutcomeStaysUnknownTellsEachWrite) {
  Two two;
  two.a.agreed->lost.push_back({.taken = true, .meanwhile = {}, .told = false, .commits = true});
  two.a.agreed->lost.push_back({.taken = false, .meanwhile = [&] { two.a.running(16s); }, .told = true});
  Crowd crowd(two.a, 10);
  crowd.send_all({"INCR", "n"});
  two.a.settle();
  EXPECT_EQ(crowd.replies[0], ":1\r\n");
  for (size_t i = 1; i < 10; ++i) EXPECT_EQ(crowd.replies[i], unknown) << i;
  EXPECT_EQ(two.store.value(0, "n"), test::bulk("1"));
}

TEST(CommandBatch, AnErrorInABatchFailsOnlyItsOwnCommand) {
  Two two;
  Crowd crowd(two.a, 21);
  for (size_t i = 0; i < 21; ++i) crowd.send(i, i == 10 ? std::vector<std::string>{"LPUSH", "n", "x"} : std::vector<std::string>{"INCR", "n"});
  two.a.settle();
  EXPECT_EQ(two.a.agreed->proposals, 2);
  EXPECT_EQ(crowd.replies[10], "-WRONGTYPE Operation against a key holding the wrong kind of value\r\n");
  crowd.replies.erase(crowd.replies.begin() + 10);
  EXPECT_TRUE(crowd.counted());
  EXPECT_EQ(two.store.value(0, "n"), test::bulk("20"));
}

// A lock taken by 50 connections in one round has one owner.
TEST(CommandBatch, OneLockHasOneWinnerInABatch) {
  Two two;
  Crowd crowd(two.a, 51);
  crowd.send(0, {"PEXPIRE", "lock", "1000"});
  for (size_t i = 1; i < 51; ++i) crowd.send(i, {"SET", "lock", "owner-" + std::to_string(i), "NX", "PX", "1000"});
  two.a.settle();
  EXPECT_EQ(two.a.agreed->proposals, 2);
  EXPECT_EQ(crowd.replies[0], ":0\r\n");
  size_t won = 0;
  for (size_t i = 1; i < 51; ++i) {
    if (crowd.replies[i] == test::ok()) {
      ++won;
      EXPECT_EQ(two.store.value(0, "lock"), test::bulk("owner-" + std::to_string(i)));
    } else {
      EXPECT_EQ(crowd.replies[i], test::nil()) << i;
    }
  }
  EXPECT_EQ(won, 1u);
}

// At most 256 writes go in one round; the rest go in the next. Not a limit on
// use: every write is applied.
TEST(CommandBatch, ABatchHoldsAtMost256Writes) {
  Two two;
  Crowd crowd(two.a, 600);
  crowd.send_all({"INCR", "n"});
  two.a.settle();
  // One alone, then 256, 256 and 87.
  EXPECT_EQ(two.a.agreed->proposals, 4);
  EXPECT_TRUE(crowd.counted());
  EXPECT_EQ(two.store.value(0, "n"), test::bulk("600"));
}

// At most 1 MiB of arguments goes in one round, and a write larger than that
// goes alone.
TEST(CommandBatch, ABatchHoldsAtMostAMebibyteOfArguments) {
  Two two;
  const std::string large(400 * 1024, 'x');
  const std::string larger(2 * 1024 * 1024, 'y');
  Crowd crowd(two.a, 7);
  for (size_t i = 0; i < 6; ++i) crowd.send(i, {"APPEND", "v", large});
  crowd.send(6, {"APPEND", "v", larger});
  two.a.settle();
  // One alone, then two, two, one, and the larger alone.
  EXPECT_EQ(two.a.agreed->proposals, 5);
  for (size_t i = 0; i < 6; ++i) EXPECT_EQ(crowd.replies[i], ":" + std::to_string((i + 1) * large.size()) + "\r\n") << i;
  EXPECT_EQ(crowd.replies[6], ":" + std::to_string(6 * large.size() + larger.size()) + "\r\n");
}

// A write that waits behind its key's earlier change past its own time is
// not sent: nothing was written, and its connection is told so.
TEST(CommandBatch, AQueuedWritePastItsTimeIsNotSent) {
  Two two;
  two.a.agreed->lost.push_back({.taken = true, .meanwhile = [&] { two.a.running(16s); }});
  Crowd crowd(two.a, 10);
  crowd.send_all({"INCR", "n"});
  two.a.settle();
  EXPECT_EQ(two.a.agreed->proposals, 1);
  EXPECT_EQ(crowd.replies[0], ":1\r\n");
  for (size_t i = 1; i < 10; ++i)
    EXPECT_EQ(crowd.replies[i], "-CLUSTERDOWN this write waited for its key's earlier writes past its time; nothing was written\r\n") << i;
  EXPECT_EQ(two.store.value(0, "n"), test::bulk("1"));
}

// Each write in a round counts for WATCH, as each would alone.
TEST(CommandBatch, EachWriteInABatchRaisesTheSerial) {
  Two two;
  Crowd crowd(two.a, 30);
  crowd.send_all({"INCR", "n"});
  two.a.settle();
  EXPECT_EQ(two.store.record(0, "n").serial, 30u);
}

// Writes to different keys are not held behind one another.
TEST(CommandBatch, WritesToOtherKeysAreNotHeld) {
  Two two;
  Crowd crowd(two.a, 10);
  for (size_t i = 0; i < 10; ++i) crowd.send(i, {"INCR", "k" + std::to_string(i)});
  two.a.settle();
  EXPECT_EQ(two.a.agreed->proposals, 10);
  for (size_t i = 0; i < 10; ++i) EXPECT_EQ(crowd.replies[i], ":1\r\n");
}

// A connection's pipeline (m4-write-rate 3.3): its run of writes to one key,
// handed to the database together while the key's line is held, goes in one
// change, the replies 1 to 64 in the pipeline's order.
TEST(CommandBatch, APipelineOfWritesToOneKeyIsOneRound) {
  Two two;
  Session session;
  session.id = two.a.database->next_client_id();
  const auto line = two.a.database->batch_key(session, {"INCR", "n"});
  ASSERT_TRUE(line.has_value());
  std::vector<std::optional<std::string>> replies(64);
  two.a.database->hold(*line);
  for (size_t i = 0; i < replies.size(); ++i) {
    std::string out;
    const auto executed = two.a.database->execute(session, {"INCR", "n"}, out, [&replies, i](std::string reply) { replies[i] = std::move(reply); });
    EXPECT_TRUE(executed.wait.has_value());
  }
  two.a.database->release(*line);
  two.a.settle();
  EXPECT_EQ(two.a.agreed->proposals, 1);
  for (size_t i = 0; i < replies.size(); ++i) EXPECT_EQ(replies[i], ":" + std::to_string(i + 1) + "\r\n");
  EXPECT_EQ(two.store.value(0, "n"), test::bulk("64"));
}

// Held while a batch of the key is in flight: the run waits for it, and goes
// whole in the next change.
TEST(CommandBatch, AHeldRunWaitsForTheBatchInFlight) {
  Two two;
  Crowd crowd(two.a, 11);
  crowd.send(0, {"INCR", "n"});
  const auto line = two.a.database->batch_key(crowd.sessions[1], {"INCR", "n"});
  ASSERT_TRUE(line.has_value());
  two.a.database->hold(*line);
  for (size_t i = 1; i < 11; ++i) crowd.send(i, {"INCR", "n"});
  two.a.database->release(*line);
  two.a.settle();
  EXPECT_EQ(two.a.agreed->proposals, 2);
  EXPECT_TRUE(crowd.counted());
  EXPECT_EQ(two.store.value(0, "n"), test::bulk("11"));
}

// Only a plain write of one key joins a run: not a read, a write of several
// keys, a script, a blocking pop, a transaction's command, or a write CLIENT
// PAUSE holds; and the key is the one it names, in the connection's database.
TEST(CommandBatch, OnlyAPlainWriteOfOneKeyJoinsARun) {
  Two two;
  Session session;
  session.id = two.a.database->next_client_id();
  auto& database = *two.a.database;
  const auto line = database.batch_key(session, {"SET", "k", "v"});
  ASSERT_TRUE(line.has_value());
  EXPECT_EQ(line->db, 0u);
  EXPECT_EQ(line->key, "k");
  EXPECT_EQ(database.batch_key(session, {"INCR", "k"}), line);
  EXPECT_FALSE(database.batch_key(session, {"GET", "k"}).has_value());
  EXPECT_FALSE(database.batch_key(session, {"MSET", "a", "1", "b", "2"}).has_value());
  EXPECT_FALSE(database.batch_key(session, {"RPOPLPUSH", "a", "b"}).has_value());
  EXPECT_FALSE(database.batch_key(session, {"EVAL", "return 1", "1", "k"}).has_value());
  EXPECT_FALSE(database.batch_key(session, {"BLPOP", "k", "0"}).has_value());
  EXPECT_FALSE(database.batch_key(session, {"SET", "k"}).has_value());
  EXPECT_FALSE(database.batch_key(session, {"NOSUCH", "k"}).has_value());
  session.db = 3;
  const auto other = database.batch_key(session, {"INCR", "k"});
  ASSERT_TRUE(other.has_value());
  EXPECT_EQ(other->db, 3u);
  session.in_multi = true;
  EXPECT_FALSE(database.batch_key(session, {"INCR", "k"}).has_value());
  session.in_multi = false;
  std::string out;
  Session admin;
  admin.id = database.next_client_id();
  database.execute(admin, {"CLIENT", "PAUSE", "100000", "WRITE"}, out);
  EXPECT_EQ(out, "+OK\r\n");
  EXPECT_FALSE(database.batch_key(session, {"INCR", "k"}).has_value());
}

// INFO's Stats (m4-write-rate 3.2): the changes batched writes went in and
// the writes they carried, so two readings give the rounds a second and the
// mean batch.
TEST(CommandBatch, InfoCountsChangesAndTheirWrites) {
  Two two;
  Session session;
  session.id = two.a.database->next_client_id();
  const auto info = [&two, &session] {
    std::string out;
    two.a.database->execute(session, {"INFO", "stats"}, out);
    return out;
  };
  EXPECT_NE(info().find("mimir_batched_changes:0\r\nmimir_batched_writes:0\r\n"), std::string::npos) << info();
  const auto line = two.a.database->batch_key(session, {"INCR", "n"});
  ASSERT_TRUE(line.has_value());
  two.a.database->hold(*line);
  for (int i = 0; i < 64; ++i) {
    std::string out;
    two.a.database->execute(session, {"INCR", "n"}, out, [](std::string) {});
  }
  two.a.database->release(*line);
  two.a.settle();
  const auto after = info();
  EXPECT_NE(after.find("# Stats\r\n"), std::string::npos) << after;
  EXPECT_NE(after.find("mimir_batched_changes:1\r\nmimir_batched_writes:64\r\n"), std::string::npos) << after;
}

}  // namespace
}  // namespace mimir::command
