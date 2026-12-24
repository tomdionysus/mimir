//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

#include <gtest/gtest.h>

#include <boost/asio/io_context.hpp>
#include <boost/asio/post.hpp>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "dannan/contract/time_source.h"
#include "dannan/test/fixtures/crypto_fakes.h"
#include "dannan/test/fixtures/stepped_time.h"
#include "mimir/command/agreements.h"
#include "mimir/command/database.h"
#include "mimir/test/fixtures/bed.h"

namespace mimir::command {
namespace {

// The cluster as one register store on one io context: a change runs on the
// record held and commits, or, told to, is applied and then reported unknown
// (its answers lost), as a partial accept is.
class Registers final : public Agreements {
 public:
  explicit Registers(boost::asio::io_context& io) : _io(io) {}

  std::string operation_id() override { return "op-" + std::to_string(_next++); }

  void change(size_t db, const std::string& key, Change change, std::function<void(Outcome)> done) override {
    // The cluster's own registers (users, libraries, scripts) are counted
    // apart from keys'.
    ++(db == 0xffff ? system_proposals : proposals);
    boost::asio::post(_io, [this, db, key, change = std::move(change), done = std::move(done)] {
      auto& held = records[{db, key}];
      const auto changed = change(held);
      Outcome outcome;
      if (db != 0xffff && drop_next > 0) {
        // Never kept: the change is run again on the record as it was.
        --drop_next;
        outcome.unknown = true;
        outcome.why = "the answers were lost";
        boost::asio::post(_io, [done, outcome] { done(outcome); });
        return;
      }
      held = changed.record;
      if (lose_next > 0) {
        --lose_next;
        outcome.unknown = true;
        outcome.why = "the answers were lost";
      } else if (refuse_next > 0) {
        --refuse_next;
        held = {};
        outcome.why = "no majority of the key's replicas answered";
      } else {
        outcome.committed = true;
        outcome.record = changed.record;
        outcome.result = changed.result;
        outcome.version = version(++_commits);
      }
      boost::asio::post(_io, [done, outcome] { done(outcome); });
    });
  }

  void on_committed(Committed told) override { committed = std::move(told); }

  // As Mimir's cluster is until Dannan's atomic commit: several keys refused.
  // Told to, a cluster that can commit several keys, whose change is refused
  // for want of a majority, or commits with a result that cannot be read.
  enum class Several { unsupported, refused, unreadable };
  Several several = Several::unsupported;
  void change_keys(std::vector<Name>, ChangeKeys, std::function<void(KeysOutcome)> done) override {
    boost::asio::post(_io, [this, done = std::move(done)] {
      KeysOutcome outcome;
      if (several == Several::unreadable) {
        outcome.committed = true;
        outcome.result = "not a result";
      } else {
        outcome.why = several == Several::refused ? "no majority of the keys' replicas answered"
                                                  : "a change of several keys waits for Dannan's atomic commit across replica sets (ruling 35)";
      }
      done(outcome);
    });
  }
  bool several_keys() const override { return several != Several::unsupported; }

  // Told not to vote, this node is catching up.
  bool votes = true;
  bool voting() const override { return votes; }

  void read(size_t db, const std::string& key, std::function<void(Outcome)> done) override {
    ++reads;
    boost::asio::post(_io, [this, db, key, done = std::move(done)] {
      Outcome outcome;
      if (refuse_reads > 0) {
        --refuse_reads;
        outcome.why = "no majority of the key's replicas answered";
        return done(outcome);
      }
      outcome.committed = true;
      outcome.record = records[{db, key}];
      // A read commits too, above every write before it.
      outcome.version = version(++_commits);
      done(outcome);
    });
  }
  int reads = 0;
  int refuse_reads = 0;

  // Versions order as commits do: a fixed-width count.
  static std::string version(uint64_t n) {
    std::string out(8, '\0');
    for (int i = 7; i >= 0; --i, n >>= 8) out[static_cast<size_t>(i)] = static_cast<char>(n & 0xff);
    return out;
  }
  // Another node's commit, told as its notice would.
  void commit_elsewhere(size_t db, const std::string& key, cluster::Record committed_record) {
    auto& held = records[{db, key}];
    committed_record.serial = held.serial + 1;
    held = committed_record;
    committed(db, key, version(++_commits), committed_record);
  }
  uint64_t commits() const { return _commits; }

  cluster::Record& record(size_t db, const std::string& key) { return records[std::make_pair(db, key)]; }
  Committed committed;

  std::map<std::pair<size_t, std::string>, cluster::Record> records;
  int lose_next = 0;
  int refuse_next = 0;
  // Changes of keys to report unknown without keeping them.
  int drop_next = 0;
  int proposals = 0;
  int system_proposals = 0;

 private:
  boost::asio::io_context& _io;
  uint64_t _next = 1;
  uint64_t _commits = 0;
};

// A string's DUMP payload, made by a node of its own.
std::string dump_of(const std::string& value) {
  test::Bed scratch;
  scratch.run({"SET", "x", value});
  const std::string out = scratch.run({"DUMP", "x"});
  // The DUMP payload is the bulk string's body.
  const auto start = out.find("\r\n") + 2;
  return out.substr(start, out.size() - start - 2);
}

class AgreementBed {
 public:
  // On the system's wall clock, or on stepped wall time.
  explicit AgreementBed(bool stepped = false) {
    registers = std::make_shared<Registers>(io);
    DatabaseSettings settings;
    settings.databases = 2;
    settings.agreements = registers;
    settings.time = &steady;
    settings.entropy = &entropy;
    database = std::make_unique<Database>(stepped ? static_cast<const dannan::contract::WallClock&>(wall) : system_wall, settings);
    session.id = database->next_client_id();
  }

  // Everything proposed meanwhile, decided.
  void settle() {
    io.restart();
    io.run();
  }

  dannan::test::SteppedWall wall;
  const dannan::contract::SystemWallClock system_wall;
  dannan::contract::SteadyTimeSource steady;
  dannan::test::SeededEntropy entropy{1};

  // The command's reply, waiting for its agreement if it has one.
  // A postponed command woken with no bytes is run again, as the connection
  // runs it.
  std::string run(std::vector<std::string> args) {
    for (;;) {
      std::string out;
      std::optional<std::string> woken;
      const auto executed = database->execute(session, args, out, [&woken](std::string reply) { woken = std::move(reply); });
      if (!executed.wait) return out;
      io.restart();
      while (!woken && io.run_one() > 0) {
      }
      if (executed.postponed && woken && woken->empty()) continue;
      return woken.value_or("<no reply>");
    }
  }

  boost::asio::io_context io;
  std::shared_ptr<Registers> registers;
  std::unique_ptr<Database> database;
  Session session;
};

TEST(CommandAgreement, AWriteCommitsByAgreementAndIsReadHere) {
  AgreementBed bed;
  EXPECT_EQ(bed.run({"SET", "k", "v"}), "+OK\r\n");
  EXPECT_EQ(bed.registers->proposals, 1);
  const auto& record = bed.registers->record(0, "k");
  ASSERT_TRUE(record.payload);
  ASSERT_EQ(record.applied.size(), 1u);
  // The committed value is this node's view: a read sees it at once.
  EXPECT_EQ(bed.run({"GET", "k"}), "$1\r\nv\r\n");
  EXPECT_EQ(bed.registers->proposals, 1);
}

TEST(CommandAgreement, AWriteRunsOnTheValueTheClusterHolds) {
  AgreementBed bed;
  EXPECT_EQ(bed.run({"INCR", "n"}), ":1\r\n");
  // Another node's write, committed and not yet seen here.
  auto& record = bed.registers->record(0, "n");
  record.payload = dump_of("41");
  EXPECT_EQ(bed.run({"INCR", "n"}), ":42\r\n");
  EXPECT_EQ(bed.run({"GET", "n"}), "$2\r\n42\r\n");
}

TEST(CommandAgreement, ARetryAfterLostAnswersAppliesTheWriteOnce) {
  AgreementBed bed;
  bed.registers->lose_next = 2;
  EXPECT_EQ(bed.run({"INCR", "n"}), ":1\r\n");
  EXPECT_EQ(bed.registers->proposals, 3);
  EXPECT_EQ(bed.run({"GET", "n"}), "$1\r\n1\r\n");
  EXPECT_EQ(bed.registers->record(0, "n").applied.size(), 1u);
}

// A run made again (its first try kept nowhere, its answers lost) calls its
// commands again. Each is counted once, with the run that committed: Valkey
// counts a command a script called when it ran, and it ran once.
TEST(CommandAgreement, ARunMadeAgainCountsWhatItCalledOnce) {
  AgreementBed bed;
  EXPECT_EQ(bed.run({"CONFIG", "SET", "latency-tracking", "yes"}), "+OK\r\n");
  bed.registers->drop_next = 1;
  EXPECT_EQ(bed.run({"EVAL", "return redis.call('INCR',KEYS[1])", "1", "n"}), ":1\r\n");
  EXPECT_EQ(bed.registers->proposals, 2);
  const std::string counted = bed.run({"LATENCY", "HISTOGRAM", "incr"});
  EXPECT_TRUE(counted.starts_with("*2\r\n$4\r\nincr\r\n*4\r\n$5\r\ncalls\r\n:1\r\n")) << counted;
  const std::string script = bed.run({"LATENCY", "HISTOGRAM", "eval"});
  EXPECT_TRUE(script.starts_with("*2\r\n$4\r\neval\r\n*4\r\n$5\r\ncalls\r\n:1\r\n")) << script;
}

TEST(CommandAgreement, AWriteTheClusterCannotDecideIsRefused) {
  AgreementBed bed;
  bed.registers->refuse_next = 1;
  EXPECT_EQ(bed.run({"SET", "k", "v"}), "-CLUSTERDOWN no majority of the key's replicas answered\r\n");
  EXPECT_EQ(bed.run({"GET", "k"}), "$-1\r\n");
}

// A change of several keys the cluster cannot decide is refused with its
// reason; one that commits with a result that cannot be read says so.
TEST(CommandAgreement, AChangeOfSeveralKeysTheClusterCannotDecideIsRefused) {
  AgreementBed bed;
  bed.registers->several = Registers::Several::refused;
  EXPECT_EQ(bed.run({"MSET", "a", "1", "b", "2"}), "-CLUSTERDOWN no majority of the keys' replicas answered\r\n");
  EXPECT_EQ(bed.run({"EXISTS", "a", "b"}), ":0\r\n");
  bed.registers->several = Registers::Several::unreadable;
  EXPECT_EQ(bed.run({"MSET", "a", "1", "b", "2"}), "-ERR the write committed, but its reply cannot be read\r\n");
}

// A write called with no way to wait for its agreement is refused, never run
// unagreed.
TEST(CommandAgreement, AWriteWithNowhereToWaitIsRefused) {
  AgreementBed bed;
  const std::string refused = "-ERR this write needs a connection that can wait for its agreement\r\n";
  for (const std::vector<std::string>& args : {std::vector<std::string>{"SET", "k", "v"}, {"ACL", "SETUSER", "someone"}, {"SCRIPT", "LOAD", "return 1"}}) {
    std::string out;
    bed.database->execute(bed.session, args, out);
    EXPECT_EQ(out, refused) << args[0];
  }
  EXPECT_EQ(bed.registers->proposals + bed.registers->system_proposals, 0);
  // WATCH, with no strict read to wait for, watches this node's view.
  std::string out;
  bed.database->execute(bed.session, {"WATCH", "k"}, out);
  EXPECT_EQ(out, "+OK\r\n");
  EXPECT_EQ(bed.registers->reads, 0);
}

TEST(CommandAgreement, ErrorsAndExpiriesCommitAsTheyWouldRunHere) {
  AgreementBed bed;
  EXPECT_EQ(bed.run({"LPUSH", "l", "a"}), ":1\r\n");
  EXPECT_EQ(bed.run({"INCR", "l"}), "-WRONGTYPE Operation against a key holding the wrong kind of value\r\n");
  EXPECT_EQ(bed.run({"SET", "t", "v", "EX", "100"}), "+OK\r\n");
  const auto ttl = bed.run({"TTL", "t"});
  EXPECT_TRUE(ttl == ":100\r\n" || ttl == ":99\r\n") << ttl;
  ASSERT_TRUE(bed.registers->record(0, "t").expires_at);
  EXPECT_EQ(bed.run({"DEL", "t"}), ":1\r\n");
  EXPECT_FALSE(bed.registers->record(0, "t").payload);
  EXPECT_EQ(bed.run({"EXISTS", "t"}), ":0\r\n");
}

TEST(CommandAgreement, EachDatabaseHasItsOwnRegisters) {
  AgreementBed bed;
  EXPECT_EQ(bed.run({"SET", "k", "zero"}), "+OK\r\n");
  EXPECT_EQ(bed.run({"SELECT", "1"}), "+OK\r\n");
  EXPECT_EQ(bed.run({"SET", "k", "one"}), "+OK\r\n");
  EXPECT_EQ(bed.registers->records.size(), 2u);
  EXPECT_EQ(bed.run({"GET", "k"}), "$3\r\none\r\n");
}

TEST(CommandAgreement, WritesOfSeveralKeysAreRefusedUntilAtomicCommit) {
  AgreementBed bed;
  const std::string several =
      "-ERR this command writes more than one key, which Mimir refuses until Dannan's atomic commit across replica sets (ruling 35)\r\n";
  EXPECT_EQ(bed.run({"MSET", "a", "1", "b", "2"}), several);
  EXPECT_EQ(bed.run({"RENAME", "a", "b"}), several);
  EXPECT_EQ(bed.run({"FLUSHALL"}), several);
  EXPECT_EQ(bed.run({"MOVE", "a", "1"}), several);
  EXPECT_EQ(bed.registers->proposals, 0);
  // Several keys read together are served here.
  EXPECT_EQ(bed.run({"MGET", "a", "b"}), "*2\r\n$-1\r\n$-1\r\n");
}

TEST(CommandAgreement, AScriptCommitsByAgreementOnItsOneDeclaredKey) {
  AgreementBed bed;
  EXPECT_EQ(bed.run({"EVAL", "redis.call('incr', KEYS[1]); return redis.call('incr', KEYS[1])", "1", "n"}), ":2\r\n");
  EXPECT_EQ(bed.registers->proposals, 1);
  EXPECT_EQ(bed.run({"GET", "n"}), "$1\r\n2\r\n");
  // Another key, read or written, is refused inside it.
  const auto other = bed.run({"EVAL", "return redis.call('set', 'other', 1)", "1", "n"});
  EXPECT_NE(other.find("names another: 'other'"), std::string::npos) << other;
  EXPECT_FALSE(bed.registers->record(0, "other").payload);
  // Several keys are several keys.
  EXPECT_EQ(bed.run({"EVAL", "return 1", "2", "a", "b"}),
            "-ERR this command writes more than one key, which Mimir refuses until Dannan's atomic commit across replica sets (ruling 35)\r\n");
}

TEST(CommandAgreement, AScriptThatDeclaresNoKeyRunsHereAndOnlyReads) {
  AgreementBed bed;
  EXPECT_EQ(bed.run({"SET", "x", "v"}), "+OK\r\n");
  const int proposals = bed.registers->proposals;
  EXPECT_EQ(bed.run({"EVAL", "return redis.call('get', 'x')", "0"}), "$1\r\nv\r\n");
  const auto wrote = bed.run({"EVAL", "return redis.call('set', 'x', 'w')", "0"});
  EXPECT_NE(wrote.find("must declare it"), std::string::npos) << wrote;
  EXPECT_EQ(bed.registers->proposals, proposals);
  EXPECT_EQ(bed.run({"GET", "x"}), "$1\r\nv\r\n");
  // A transaction that only reads runs here too.
  EXPECT_EQ(bed.run({"MULTI"}), "+OK\r\n");
  EXPECT_EQ(bed.run({"GET", "x"}), "+QUEUED\r\n");
  EXPECT_EQ(bed.run({"EXEC"}), "*1\r\n$1\r\nv\r\n");
}

TEST(CommandAgreement, ABlockingPopWithSomethingToTakeIsServedAtOnce) {
  AgreementBed bed;
  EXPECT_EQ(bed.run({"RPUSH", "l", "a", "b"}), ":2\r\n");
  EXPECT_EQ(bed.run({"BLPOP", "l", "1"}), "*2\r\n$1\r\nl\r\n$1\r\na\r\n");
  EXPECT_EQ(bed.run({"LRANGE", "l", "0", "-1"}), "*1\r\n$1\r\nb\r\n");
  // Inside a transaction it does not wait.
  EXPECT_EQ(bed.run({"MULTI"}), "+OK\r\n");
  EXPECT_EQ(bed.run({"BLPOP", "empty", "1"}), "+QUEUED\r\n");
  EXPECT_EQ(bed.run({"EXEC"}), "*1\r\n*-1\r\n");
}

TEST(CommandAgreement, ABlockingPopWaitsForAWriteToItsKey) {
  AgreementBed bed;
  Session waiting;
  waiting.id = bed.database->next_client_id();
  std::string out;
  std::optional<std::string> woken;
  const auto executed = bed.database->execute(waiting, {"BLPOP", "q", "0"}, out, [&woken](std::string reply) { woken = std::move(reply); });
  ASSERT_TRUE(executed.wait);
  EXPECT_EQ(executed.wait_seconds, 0);
  bed.io.restart();
  bed.io.run();
  // Its attempt found nothing, changed nothing, and it waits.
  EXPECT_FALSE(woken);
  EXPECT_FALSE(bed.registers->record(0, "q").payload);
  // Another connection's push: the pop is proposed again and takes it.
  EXPECT_EQ(bed.run({"RPUSH", "q", "job"}), ":1\r\n");
  bed.io.restart();
  bed.io.run();
  ASSERT_TRUE(woken);
  EXPECT_EQ(*woken, "*2\r\n$1\r\nq\r\n$3\r\njob\r\n");
  EXPECT_EQ(bed.run({"EXISTS", "q"}), ":0\r\n");
}

TEST(CommandAgreement, ABlockingPopTimesOutWithItsReply) {
  AgreementBed bed;
  Session waiting;
  waiting.id = bed.database->next_client_id();
  std::string out;
  std::optional<std::string> woken;
  const auto executed = bed.database->execute(waiting, {"BLPOP", "q", "2.5"}, out, [&woken](std::string reply) { woken = std::move(reply); });
  ASSERT_TRUE(executed.wait);
  EXPECT_EQ(executed.wait_seconds, 2.5);
  // While its attempt is proposed, a timeout waits for the outcome.
  EXPECT_FALSE(bed.database->cancel_wait(*executed.wait));
  bed.io.restart();
  bed.io.run();
  ASSERT_TRUE(woken);
  EXPECT_EQ(*woken, "*-1\r\n");
  // Parked, it times out at once.
  woken.reset();
  const auto again = bed.database->execute(waiting, {"BLPOP", "q", "1"}, out, [&woken](std::string reply) { woken = std::move(reply); });
  bed.io.restart();
  bed.io.run();
  EXPECT_EQ(bed.database->cancel_wait(*again.wait), "*-1\r\n");
  // A bad timeout is refused before anything is proposed.
  const int proposals = bed.registers->proposals;
  EXPECT_EQ(bed.run({"BLPOP", "q", "soon"}), "-ERR timeout is not a float or out of range\r\n");
  EXPECT_EQ(bed.registers->proposals, proposals);
}

TEST(CommandAgreement, ABlockingPopOverSeveralKeysIsRefused) {
  AgreementBed bed;
  EXPECT_EQ(bed.run({"BLPOP", "a", "b", "1"}),
            "-ERR this command writes more than one key, which Mimir refuses until Dannan's atomic commit across replica sets (ruling 35)\r\n");
}

cluster::Record string_record(const std::string& value) {
  cluster::Record record;
  record.payload = dump_of(value);
  return record;
}

TEST(CommandAgreement, AnotherNodesCommitIsServedOnceItsNoticeComes) {
  AgreementBed bed;
  ASSERT_TRUE(bed.registers->committed);
  bed.registers->commit_elsewhere(0, "k", string_record("from-afar"));
  EXPECT_EQ(bed.run({"GET", "k"}), "$9\r\nfrom-afar\r\n");
  // A deletion is a commit too.
  bed.registers->commit_elsewhere(0, "k", cluster::Record{});
  EXPECT_EQ(bed.run({"EXISTS", "k"}), ":0\r\n");
}

TEST(CommandAgreement, AnOlderNoticeNeverUndoesANewerCommit) {
  AgreementBed bed;
  EXPECT_EQ(bed.run({"SET", "k", "new"}), "+OK\r\n");
  // A notice for a commit before it, arriving late.
  bed.registers->committed(0, "k", Registers::version(0), string_record("old"));
  EXPECT_EQ(bed.run({"GET", "k"}), "$3\r\nnew\r\n");
}

TEST(CommandAgreement, ATransactionOverOneKeyCommitsWhole) {
  AgreementBed bed;
  EXPECT_EQ(bed.run({"MULTI"}), "+OK\r\n");
  EXPECT_EQ(bed.run({"INCR", "k"}), "+QUEUED\r\n");
  EXPECT_EQ(bed.run({"INCR", "k"}), "+QUEUED\r\n");
  EXPECT_EQ(bed.run({"EXPIRE", "k", "100"}), "+QUEUED\r\n");
  EXPECT_EQ(bed.run({"GET", "k"}), "+QUEUED\r\n");
  EXPECT_EQ(bed.run({"EXEC"}), "*4\r\n:1\r\n:2\r\n:1\r\n$1\r\n2\r\n");
  EXPECT_EQ(bed.registers->proposals, 1);
  EXPECT_EQ(bed.registers->record(0, "k").serial, 1u);
  EXPECT_EQ(bed.run({"GET", "k"}), "$1\r\n2\r\n");
  EXPECT_TRUE(bed.registers->record(0, "k").expires_at);
}

// A writing EXEC runs over its named keys alone, so a read of the whole
// keyspace inside it could not answer for the database: refused, the
// transaction discarded and nothing written (the 0.3.0 transactions
// addendum, section 7). An EXEC that only reads answers them as before.
TEST(CommandAgreement, AWholeKeyspaceReadInsideAWritingExecIsRefused) {
  AgreementBed bed;
  EXPECT_EQ(bed.run({"SET", "other", "1"}), "+OK\r\n");
  const int proposed = bed.registers->proposals;
  const std::string refused = "-ERR Mimir does not yet support reading the whole keyspace inside a transaction that writes\r\n";
  for (const std::vector<std::string>& whole : {std::vector<std::string>{"DBSIZE"}, {"KEYS", "*"}, {"SCAN", "0"}, {"RANDOMKEY"}}) {
    EXPECT_EQ(bed.run({"MULTI"}), "+OK\r\n");
    EXPECT_EQ(bed.run({"SET", "k", "v"}), "+QUEUED\r\n");
    EXPECT_EQ(bed.run(whole), "+QUEUED\r\n");
    EXPECT_EQ(bed.run({"EXEC"}), refused) << whole[0];
    // Discarded: no transaction is open after it.
    EXPECT_EQ(bed.run({"EXEC"}), "-ERR EXEC without MULTI\r\n") << whole[0];
  }
  EXPECT_EQ(bed.registers->proposals, proposed);
  EXPECT_FALSE(bed.registers->record(0, "k").payload);
  EXPECT_EQ(bed.run({"EXISTS", "k"}), ":0\r\n");
  // Reading only, the whole keyspace answers from this node's view.
  EXPECT_EQ(bed.run({"MULTI"}), "+OK\r\n");
  EXPECT_EQ(bed.run({"GET", "other"}), "+QUEUED\r\n");
  EXPECT_EQ(bed.run({"DBSIZE"}), "+QUEUED\r\n");
  EXPECT_EQ(bed.run({"EXEC"}), "*2\r\n$1\r\n1\r\n:1\r\n");
}

// M5 2.10 (accepted for 0.3.0): a whole-keyspace read inside a writing EXEC
// answers as Valkey does, from the plain whole-keyspace answer with the
// queue's own creates and deletes laid over it at that point. The tests
// marked DISABLED_ are enabled with the overlay, which removes the refusal
// above; until then each is refused.
TEST(CommandAgreement, DISABLED_DbsizeInsideAWritingExecCountsItsOwnCreate) {
  AgreementBed bed;
  EXPECT_EQ(bed.run({"SET", "other", "1"}), "+OK\r\n");
  EXPECT_EQ(bed.run({"MULTI"}), "+OK\r\n");
  EXPECT_EQ(bed.run({"SET", "new", "1"}), "+QUEUED\r\n");
  EXPECT_EQ(bed.run({"DBSIZE"}), "+QUEUED\r\n");
  EXPECT_EQ(bed.run({"EXEC"}), "*2\r\n+OK\r\n:2\r\n");
}

TEST(CommandAgreement, DISABLED_KeysInsideAWritingExecLeavesOutItsOwnDelete) {
  AgreementBed bed;
  EXPECT_EQ(bed.run({"SET", "a", "1"}), "+OK\r\n");
  EXPECT_EQ(bed.run({"SET", "b", "1"}), "+OK\r\n");
  EXPECT_EQ(bed.run({"MULTI"}), "+OK\r\n");
  EXPECT_EQ(bed.run({"DEL", "a"}), "+QUEUED\r\n");
  EXPECT_EQ(bed.run({"KEYS", "*"}), "+QUEUED\r\n");
  EXPECT_EQ(bed.run({"EXEC"}), "*2\r\n:1\r\n*1\r\n$1\r\nb\r\n");
}

TEST(CommandAgreement, DISABLED_ScanInsideAWritingExecSeesItsOwnCreate) {
  AgreementBed bed;
  EXPECT_EQ(bed.run({"SET", "other", "1"}), "+OK\r\n");
  EXPECT_EQ(bed.run({"MULTI"}), "+OK\r\n");
  EXPECT_EQ(bed.run({"SET", "new", "1"}), "+QUEUED\r\n");
  EXPECT_EQ(bed.run({"SCAN", "0", "MATCH", "new*", "COUNT", "1000"}), "+QUEUED\r\n");
  EXPECT_EQ(bed.run({"EXEC"}), "*2\r\n+OK\r\n*2\r\n$1\r\n0\r\n*1\r\n$3\r\nnew\r\n");
}

// On a strict connection the overlay needs Dannan's strict slot listing
// (M5 2.6, Dannan 0.16.0); until then the read stays refused there.
TEST(CommandAgreement, AStrictWholeKeyspaceReadInsideAWritingExecIsNotYetSupported) {
  AgreementBed bed;
  EXPECT_EQ(bed.run({"CLIENT", "STRICT", "ON"}), "+OK\r\n");
  EXPECT_EQ(bed.run({"MULTI"}), "+OK\r\n");
  EXPECT_EQ(bed.run({"SET", "new", "1"}), "+QUEUED\r\n");
  EXPECT_EQ(bed.run({"DBSIZE"}), "+QUEUED\r\n");
  EXPECT_EQ(bed.run({"EXEC"}), "-ERR Mimir does not yet support reading the whole keyspace inside a transaction that writes\r\n");
  EXPECT_EQ(bed.run({"EXISTS", "new"}), ":0\r\n");
}

// A strict connection asked for a majority's keyspace, which only Dannan's
// strict slot listing (0.16.0) can give: until then its whole-keyspace reads
// are refused, never served plain (the coordinating session, 2026-12-14).
TEST(CommandAgreement, AStrictConnectionsWholeKeyspaceReadIsNotYetSupported) {
  AgreementBed bed;
  EXPECT_EQ(bed.run({"SET", "other", "1"}), "+OK\r\n");
  EXPECT_EQ(bed.run({"CLIENT", "STRICT", "ON"}), "+OK\r\n");
  const std::string refused =
      "-ERR Mimir does not yet support KEYS, SCAN, DBSIZE or RANDOMKEY on a strict connection: it waits on Dannan 0.16.0's strict slot listing\r\n";
  for (const std::vector<std::string>& whole : {std::vector<std::string>{"DBSIZE"}, {"KEYS", "*"}, {"SCAN", "0"}, {"RANDOMKEY"}}) {
    EXPECT_EQ(bed.run(whole), refused) << whole[0];
    // Inside an EXEC that only reads, the same, the transaction discarded.
    EXPECT_EQ(bed.run({"MULTI"}), "+OK\r\n");
    EXPECT_EQ(bed.run({"GET", "other"}), "+QUEUED\r\n");
    EXPECT_EQ(bed.run(whole), "+QUEUED\r\n");
    EXPECT_EQ(bed.run({"EXEC"}), refused) << whole[0];
    EXPECT_EQ(bed.run({"EXEC"}), "-ERR EXEC without MULTI\r\n") << whole[0];
  }
  EXPECT_EQ(bed.run({"CLIENT", "STRICT", "OFF"}), "+OK\r\n");
  EXPECT_EQ(bed.run({"DBSIZE"}), ":1\r\n");
}

// With the strict slot listing, a strict connection answers it too, the
// listing confirmed at a majority under the queue's own effects.
TEST(CommandAgreement, DISABLED_AStrictDbsizeInsideAWritingExecCountsItsOwnCreate) {
  AgreementBed bed;
  EXPECT_EQ(bed.run({"SET", "other", "1"}), "+OK\r\n");
  EXPECT_EQ(bed.run({"CLIENT", "STRICT", "ON"}), "+OK\r\n");
  EXPECT_EQ(bed.run({"MULTI"}), "+OK\r\n");
  EXPECT_EQ(bed.run({"SET", "new", "1"}), "+QUEUED\r\n");
  EXPECT_EQ(bed.run({"DBSIZE"}), "+QUEUED\r\n");
  EXPECT_EQ(bed.run({"EXEC"}), "*2\r\n+OK\r\n:2\r\n");
}

TEST(CommandAgreement, AWatchedKeyWrittenElsewhereAbortsTheExec) {
  AgreementBed bed;
  EXPECT_EQ(bed.run({"WATCH", "k"}), "+OK\r\n");
  EXPECT_EQ(bed.registers->reads, 1);
  // Another node writes it, and this node has not heard yet: the agreement
  // still sees it.
  bed.registers->record(0, "k").serial = 1;
  EXPECT_EQ(bed.run({"MULTI"}), "+OK\r\n");
  EXPECT_EQ(bed.run({"SET", "k", "mine"}), "+QUEUED\r\n");
  EXPECT_EQ(bed.run({"EXEC"}), "*-1\r\n");
  EXPECT_FALSE(bed.registers->record(0, "k").payload);
}

TEST(CommandAgreement, AWatchedKeyNobodyWroteLetsTheExecCommit) {
  AgreementBed bed;
  EXPECT_EQ(bed.run({"WATCH", "k"}), "+OK\r\n");
  EXPECT_EQ(bed.run({"MULTI"}), "+OK\r\n");
  EXPECT_EQ(bed.run({"SET", "k", "mine"}), "+QUEUED\r\n");
  EXPECT_EQ(bed.run({"EXEC"}), "*1\r\n+OK\r\n");
  EXPECT_EQ(bed.run({"GET", "k"}), "$4\r\nmine\r\n");
}

TEST(CommandAgreement, ATransactionOverSeveralKeysIsRefused) {
  AgreementBed bed;
  const std::string several =
      "-ERR this command writes more than one key, which Mimir refuses until Dannan's atomic commit across replica sets (ruling 35)\r\n";
  EXPECT_EQ(bed.run({"MULTI"}), "+OK\r\n");
  EXPECT_EQ(bed.run({"SET", "a", "1"}), "+QUEUED\r\n");
  EXPECT_EQ(bed.run({"SET", "b", "2"}), "+QUEUED\r\n");
  EXPECT_EQ(bed.run({"EXEC"}), several);
  // A watch on another key than the one written is several keys too.
  EXPECT_EQ(bed.run({"WATCH", "a"}), "+OK\r\n");
  EXPECT_EQ(bed.run({"MULTI"}), "+OK\r\n");
  EXPECT_EQ(bed.run({"SET", "b", "2"}), "+QUEUED\r\n");
  EXPECT_EQ(bed.run({"EXEC"}), several);
  EXPECT_EQ(bed.registers->proposals, 0);
}

TEST(CommandAgreement, ANoticeBreaksAWatchOnItsKey) {
  AgreementBed bed;
  EXPECT_EQ(bed.run({"WATCH", "k"}), "+OK\r\n");
  bed.registers->commit_elsewhere(0, "k", string_record("v"));
  EXPECT_EQ(bed.run({"MULTI"}), "+OK\r\n");
  EXPECT_EQ(bed.run({"GET", "k"}), "+QUEUED\r\n");
  EXPECT_EQ(bed.run({"EXEC"}), "*-1\r\n");
}

TEST(CommandAgreement, AnExpiredKeyIsDeletedByAgreement) {
  using namespace std::chrono_literals;
  AgreementBed bed(true);
  EXPECT_EQ(bed.run({"SET", "t", "v", "PX", "100"}), "+OK\r\n");
  const uint64_t serial = bed.registers->record(0, "t").serial;
  bed.wall.advance(200ms);
  // A read finds it expired here: answered at once, and its deletion is
  // proposed, once however often it is found meanwhile.
  EXPECT_EQ(bed.run({"GET", "t"}), "$-1\r\n");
  EXPECT_EQ(bed.run({"EXISTS", "t"}), ":0\r\n");
  EXPECT_EQ(bed.registers->proposals, 2);
  bed.settle();
  EXPECT_FALSE(bed.registers->record(0, "t").payload);
  // The deletion counts as a write, for WATCH.
  EXPECT_EQ(bed.registers->record(0, "t").serial, serial + 1);

  // Active expiry finds one no read asked for.
  EXPECT_EQ(bed.run({"SET", "a", "v", "PX", "100"}), "+OK\r\n");
  bed.wall.advance(200ms);
  EXPECT_EQ(bed.database->expire_step(100), 1u);
  bed.settle();
  EXPECT_FALSE(bed.registers->record(0, "a").payload);
}

TEST(CommandAgreement, AnExpiryGivenALaterOneElsewhereIsNotDeleted) {
  using namespace std::chrono_literals;
  AgreementBed bed(true);
  EXPECT_EQ(bed.run({"SET", "u", "v", "PX", "100"}), "+OK\r\n");
  // Another node's PEXPIRE committed, its notice not yet here.
  bed.registers->record(0, "u").expires_at = bed.wall.unix_ms() + 100000;
  bed.wall.advance(200ms);
  EXPECT_EQ(bed.run({"GET", "u"}), "$-1\r\n");
  bed.settle();
  // The deletion found the later expiry and changed nothing; what it
  // committed brought this node's view up to date.
  ASSERT_TRUE(bed.registers->record(0, "u").payload);
  EXPECT_EQ(bed.run({"GET", "u"}), "$1\r\nv\r\n");
}

TEST(CommandAgreement, AWriteToAnExpiredKeyTakesItOutItself) {
  using namespace std::chrono_literals;
  AgreementBed bed(true);
  EXPECT_EQ(bed.run({"SET", "w", "old", "PX", "100"}), "+OK\r\n");
  bed.wall.advance(200ms);
  EXPECT_EQ(bed.run({"SET", "w", "new", "NX"}), "+OK\r\n");
  bed.settle();
  // One proposal for the write, none for the expiry it found.
  EXPECT_EQ(bed.registers->proposals, 2);
  EXPECT_EQ(bed.run({"GET", "w"}), "$3\r\nnew\r\n");
}

TEST(CommandAgreement, UsersChangeByAgreementAndReachEveryNode) {
  AgreementBed here;
  here.session.tls = true;
  EXPECT_EQ(here.run({"ACL", "SETUSER", "alice", "on", ">secret", "~app:*", "&news", "+@read", "(~other:* +get)"}), "+OK\r\n");
  EXPECT_EQ(here.registers->system_proposals, 1);
  // The users' register holds them, and this node uses them at once.
  const cluster::Record users = here.registers->record(0xffff, "acl");
  ASSERT_TRUE(users.payload);
  const auto listed = here.run({"ACL", "LIST"});
  EXPECT_EQ(here.run({"AUTH", "alice", "secret"}), "+OK\r\n");
  EXPECT_EQ(here.run({"AUTH", "default", "any"}), "+OK\r\n");

  // Another node hears of the commit: its users become the same, line for line.
  AgreementBed there;
  there.session.tls = true;
  EXPECT_EQ(there.run({"AUTH", "alice", "secret"}), "-WRONGPASS invalid username-password pair or user is disabled.\r\n");
  there.registers->commit_elsewhere(0xffff, "acl", users);
  EXPECT_EQ(there.run({"ACL", "LIST"}), listed);
  EXPECT_EQ(there.run({"AUTH", "alice", "secret"}), "+OK\r\n");
  EXPECT_EQ(there.run({"AUTH", "default", "any"}), "+OK\r\n");

  // A user deleted elsewhere: its connections here close.
  bool killed = false;
  Session theirs;
  theirs.id = there.database->next_client_id();
  theirs.tls = true;
  theirs.kill = [&killed] { killed = true; };
  there.database->welcome(theirs);
  std::string out;
  there.database->execute(theirs, {"AUTH", "alice", "secret"}, out);
  ASSERT_EQ(out, "+OK\r\n");
  EXPECT_EQ(here.run({"ACL", "DELUSER", "alice"}), ":1\r\n");
  there.registers->commit_elsewhere(0xffff, "acl", here.registers->record(0xffff, "acl"));
  EXPECT_TRUE(killed);
  EXPECT_EQ(there.run({"ACL", "USERS"}), "*1\r\n$7\r\ndefault\r\n");
  there.database->forget(theirs);

  // A change refused, or inside MULTI, changes nothing.
  EXPECT_EQ(here.run({"ACL", "SETUSER", "bob", "nonsense"}), "-ERR Error in ACL SETUSER modifier 'nonsense': Syntax error\r\n");
  EXPECT_EQ(here.run({"ACL", "USERS"}), "*1\r\n$7\r\ndefault\r\n");
  EXPECT_EQ(here.run({"MULTI"}), "+OK\r\n");
  EXPECT_EQ(here.run({"ACL", "SETUSER", "carol", "on"}), "+QUEUED\r\n");
  EXPECT_EQ(here.run({"EXEC"}), "-ERR in a cluster ACL SETUSER and DELUSER commit on their own, not inside MULTI (ruling 27)\r\n");
  EXPECT_EQ(here.run({"ACL", "USERS"}), "*1\r\n$7\r\ndefault\r\n");
}

// CONFIG SET of a behaviour setting commits by agreement on the settings'
// register and reaches every node; one that describes only its node stays
// there (the maintainer, 2026-11-23).
TEST(CommandAgreement, BehaviourSettingsChangeByAgreementAndReachEveryNode) {
  AgreementBed here;
  const auto get = [](AgreementBed& bed, const std::string& name) { return bed.run({"CONFIG", "GET", name}); };
  const auto answer = [](const std::string& name, const std::string& value) {
    return "*2\r\n$" + std::to_string(name.size()) + "\r\n" + name + "\r\n$" + std::to_string(value.size()) + "\r\n" + value + "\r\n";
  };
  EXPECT_EQ(here.run({"CONFIG", "SET", "notify-keyspace-events", "KEA", "hash-max-listpack-entries", "5"}), "+OK\r\n");
  EXPECT_EQ(here.registers->system_proposals, 1);
  const cluster::Record settings = here.registers->record(0xffff, "config");
  ASSERT_TRUE(settings.payload);
  EXPECT_EQ(get(here, "notify-keyspace-events"), answer("notify-keyspace-events", "AKE"));
  EXPECT_EQ(get(here, "hash-max-listpack-entries"), answer("hash-max-listpack-entries", "5"));

  // Another node hears of the commit: its settings, and what they change,
  // become the same.
  AgreementBed there;
  EXPECT_EQ(get(there, "hash-max-listpack-entries"), answer("hash-max-listpack-entries", "512"));
  there.registers->commit_elsewhere(0xffff, "config", settings);
  EXPECT_EQ(get(there, "notify-keyspace-events"), answer("notify-keyspace-events", "AKE"));
  EXPECT_EQ(get(there, "hash-max-listpack-entries"), answer("hash-max-listpack-entries", "5"));

  // A per-node setting is this node's alone: no agreement, and not carried.
  EXPECT_EQ(here.run({"CONFIG", "SET", "hz", "20"}), "+OK\r\n");
  EXPECT_EQ(here.registers->system_proposals, 1);
  // Named beside a behaviour setting, it is checked with it and kept here.
  EXPECT_EQ(here.run({"CONFIG", "SET", "slowlog-max-len", "64", "lua-time-limit", "100"}), "+OK\r\n");
  EXPECT_EQ(here.registers->system_proposals, 2);
  EXPECT_EQ(get(here, "slowlog-max-len"), answer("slowlog-max-len", "64"));
  EXPECT_EQ(get(here, "lua-time-limit"), answer("lua-time-limit", "100"));
  there.registers->commit_elsewhere(0xffff, "config", here.registers->record(0xffff, "config"));
  EXPECT_EQ(get(there, "lua-time-limit"), answer("lua-time-limit", "100"));
  EXPECT_EQ(get(there, "slowlog-max-len"), answer("slowlog-max-len", "128"));
  EXPECT_EQ(get(there, "hz"), answer("hz", "10"));

  // A change refused, or inside MULTI, changes nothing.
  const cluster::Record before = here.registers->record(0xffff, "config");
  EXPECT_EQ(here.run({"CONFIG", "SET", "notify-keyspace-events", "KEq"}),
            "-ERR CONFIG SET failed (possibly related to argument 'notify-keyspace-events') - Invalid event class character. Use 'Ag$lshzxeKEtmdn'.\r\n");
  EXPECT_EQ(here.run({"CONFIG", "SET", "hz", "5", "lua-time-limit", "1", "latency-tracking", "maybe"}),
            "-ERR CONFIG SET failed (possibly related to argument 'latency-tracking') - argument must be 'yes' or 'no'\r\n");
  EXPECT_EQ(here.registers->record(0xffff, "config").payload, before.payload);
  EXPECT_EQ(get(here, "notify-keyspace-events"), answer("notify-keyspace-events", "AKE"));
  EXPECT_EQ(get(here, "hz"), answer("hz", "20"));
  EXPECT_EQ(here.run({"MULTI"}), "+OK\r\n");
  EXPECT_EQ(here.run({"CONFIG", "SET", "lua-time-limit", "7"}), "+QUEUED\r\n");
  EXPECT_EQ(here.run({"EXEC"}), "-ERR in a cluster CONFIG SET of a cluster-wide setting commits on its own, not inside MULTI\r\n");
  EXPECT_EQ(get(here, "lua-time-limit"), answer("lua-time-limit", "100"));

  // A record that is not one refuses the next change.
  here.registers->record(0xffff, "config").payload = std::string("not a record");
  EXPECT_EQ(here.run({"CONFIG", "SET", "lua-time-limit", "9"}), "-ERR the settings' stored record cannot be read\r\n");
}

// With A, CONFIG GET shows no n, as Valkey 8.1.1's does (probed: KEAnm
// answers AKEm), yet the class is taken; the agreed settings must carry it,
// or every node loses "new" (the differential gate's finding).
TEST(CommandAgreement, TheNewClassSurvivesTheAgreedSettings) {
  const auto listen = [](AgreementBed& bed, Session& listener, std::vector<std::string>& pushed) {
    listener.id = bed.database->next_client_id();
    listener.push = [&pushed](std::string bytes) { pushed.push_back(std::move(bytes)); };
    bed.database->welcome(listener);
    std::string out;
    bed.database->execute(listener, {"SUBSCRIBE", "__keyevent@0__:new"}, out);
  };
  const auto heard = [](const std::vector<std::string>& pushed, const std::string& key) {
    for (const auto& bytes : pushed)
      if (bytes.find("__keyevent@0__:new") != std::string::npos && bytes.find("\r\n" + key + "\r\n") != std::string::npos) return true;
    return false;
  };
  AgreementBed here;
  Session here_listener;
  std::vector<std::string> here_pushed;
  listen(here, here_listener, here_pushed);
  EXPECT_EQ(here.run({"CONFIG", "SET", "notify-keyspace-events", "KEAnm"}), "+OK\r\n");
  EXPECT_EQ(here.run({"CONFIG", "GET", "notify-keyspace-events"}), "*2\r\n$22\r\nnotify-keyspace-events\r\n$4\r\nAKEm\r\n");
  EXPECT_EQ(here.run({"SET", "a", "1"}), "+OK\r\n");
  here.settle();
  EXPECT_TRUE(heard(here_pushed, "a"));

  AgreementBed there;
  Session there_listener;
  std::vector<std::string> there_pushed;
  listen(there, there_listener, there_pushed);
  there.registers->commit_elsewhere(0xffff, "config", here.registers->record(0xffff, "config"));
  EXPECT_EQ(there.run({"SET", "b", "1"}), "+OK\r\n");
  there.settle();
  EXPECT_TRUE(heard(there_pushed, "b"));

  // A later change of another setting keeps it.
  EXPECT_EQ(here.run({"CONFIG", "SET", "lua-time-limit", "100"}), "+OK\r\n");
  there.registers->commit_elsewhere(0xffff, "config", here.registers->record(0xffff, "config"));
  EXPECT_EQ(there.run({"SET", "c", "1"}), "+OK\r\n");
  there.settle();
  EXPECT_TRUE(heard(there_pushed, "c"));
}

TEST(CommandAgreement, FunctionLibrariesChangeByAgreementAndReachEveryNode) {
  const std::string code = "#!lua name=lib\nserver.register_function('hello', function() return 'hi' end)";
  AgreementBed here;
  EXPECT_EQ(here.run({"FUNCTION", "LOAD", code}), "$3\r\nlib\r\n");
  EXPECT_EQ(here.registers->system_proposals, 1);
  const cluster::Record libraries = here.registers->record(0xffff, "functions");
  ASSERT_TRUE(libraries.payload);
  EXPECT_EQ(here.run({"FCALL", "hello", "0"}), "$2\r\nhi\r\n");
  // Loaded again, it is refused by the agreed libraries, and changes nothing.
  EXPECT_EQ(here.run({"FUNCTION", "LOAD", code}), "-ERR Library 'lib' already exists\r\n");

  // Another node hears of the commit and can call it.
  AgreementBed there;
  EXPECT_EQ(there.run({"FCALL", "hello", "0"}), "-ERR Function not found\r\n");
  there.registers->commit_elsewhere(0xffff, "functions", libraries);
  EXPECT_EQ(there.run({"FCALL", "hello", "0"}), "$2\r\nhi\r\n");
  EXPECT_EQ(there.run({"FUNCTION", "LIST"}), here.run({"FUNCTION", "LIST"}));

  // A flush is agreed too, and reaches it.
  EXPECT_EQ(here.run({"FUNCTION", "FLUSH"}), "+OK\r\n");
  EXPECT_EQ(here.run({"FCALL", "hello", "0"}), "-ERR Function not found\r\n");
  there.registers->commit_elsewhere(0xffff, "functions", here.registers->record(0xffff, "functions"));
  EXPECT_EQ(there.run({"FCALL", "hello", "0"}), "-ERR Function not found\r\n");
}

TEST(CommandAgreement, ScriptsAreFoundAcrossTheCluster) {
  using namespace std::chrono_literals;
  const std::string body = "return 'hi'";
  const std::string sha = sha1_hex(body);
  AgreementBed here(true);
  EXPECT_EQ(here.run({"SCRIPT", "LOAD", body}), "$40\r\n" + sha + "\r\n");
  EXPECT_EQ(here.registers->system_proposals, 1);
  const cluster::Record loaded = here.registers->record(0xffff, "script:" + sha);
  ASSERT_TRUE(loaded.payload);
  EXPECT_EQ(*loaded.payload, body);

  // Another node has not seen it: its EVALSHA reads the register, then runs.
  AgreementBed there(true);
  there.registers->record(0xffff, "script:" + sha) = loaded;
  EXPECT_EQ(there.run({"EVALSHA", sha, "0"}), "$2\r\nhi\r\n");
  EXPECT_EQ(there.registers->reads, 1);
  EXPECT_EQ(there.run({"EVALSHA", sha, "0"}), "$2\r\nhi\r\n");
  EXPECT_EQ(there.registers->reads, 1);
  EXPECT_EQ(there.run({"EVALSHA", std::string(40, 'a'), "0"}), "-NOSCRIPT No matching script.\r\n");
  EXPECT_EQ(there.registers->reads, 2);

  // SCRIPT FLUSH empties this node's cache, and a script loaded before it is
  // not brought back.
  there.wall.advance(1000ms);
  EXPECT_EQ(there.run({"SCRIPT", "FLUSH"}), "+OK\r\n");
  EXPECT_EQ(there.run({"EVALSHA", sha, "0"}), "-NOSCRIPT No matching script.\r\n");

  // An EVAL's script is shared in the background, once.
  EXPECT_EQ(here.run({"EVAL", "return 1", "0"}), ":1\r\n");
  EXPECT_EQ(here.run({"EVAL", "return 1", "0"}), ":1\r\n");
  here.settle();
  EXPECT_EQ(here.registers->system_proposals, 2);
  ASSERT_TRUE(here.registers->record(0xffff, "script:" + sha1_hex("return 1")).payload);
}

TEST(CommandAgreement, AStrictReadSeesWhatAMajorityHolds) {
  AgreementBed bed;
  EXPECT_EQ(bed.run({"SET", "k", "near"}), "+OK\r\n");
  // Another node commits, and its notice has not come yet.
  bed.registers->record(0, "k") = string_record("far");
  EXPECT_EQ(bed.run({"GET", "k"}), "$4\r\nnear\r\n");
  EXPECT_EQ(bed.run({"CLIENT", "STRICT", "ON"}), "+OK\r\n");
  EXPECT_EQ(bed.run({"GET", "k"}), "$3\r\nfar\r\n");
  EXPECT_EQ(bed.registers->reads, 1);
  const auto info = bed.run({"CLIENT", "INFO"});
  EXPECT_NE(info.find(" strict=1"), std::string::npos) << info;
  // Several keys are each read from a majority.
  EXPECT_EQ(bed.run({"MGET", "k", "none"}), "*2\r\n$3\r\nfar\r\n$-1\r\n");
  EXPECT_EQ(bed.registers->reads, 3);
  // Without a majority it is refused, never answered stale.
  bed.registers->refuse_reads = 1;
  EXPECT_EQ(bed.run({"GET", "k"}), "-CLUSTERDOWN no majority of the key's replicas answered\r\n");
  // OFF: plain reads again, from this node's view, which the strict read
  // brought up to date.
  EXPECT_EQ(bed.run({"CLIENT", "STRICT", "OFF"}), "+OK\r\n");
  EXPECT_EQ(bed.run({"GET", "k"}), "$3\r\nfar\r\n");
  EXPECT_EQ(bed.run({"CLIENT", "INFO"}).find("strict="), std::string::npos);
  EXPECT_EQ(bed.run({"CLIENT", "STRICT", "MAYBE"}), "-ERR syntax error\r\n");
}

// An EXEC that writes, and a script by agreement, count these reads' keys as
// they do any command's: over one key they answer from it, and a key more is
// refused by name, never read as missing.
TEST(CommandAgreement, ACountedReadInsideAWritingExecReadsItsKeys) {
  AgreementBed bed;
  const std::string several =
      "-ERR this command writes more than one key, which Mimir refuses until Dannan's atomic commit across replica sets (ruling 35)\r\n";
  EXPECT_EQ(bed.run({"SADD", "t", "m"}), ":1\r\n");
  EXPECT_EQ(bed.run({"ZADD", "z", "1", "a"}), ":1\r\n");
  const std::vector<std::pair<std::vector<std::string>, std::string>> counted{{{"SINTERCARD", "1", "t"}, ":1\r\n"},
                                                                              {{"ZUNION", "1", "z"}, "*1\r\n$1\r\na\r\n"},
                                                                              {{"ZINTER", "1", "z"}, "*1\r\n$1\r\na\r\n"},
                                                                              {{"ZDIFF", "1", "z"}, "*1\r\n$1\r\na\r\n"},
                                                                              {{"ZINTERCARD", "1", "z"}, ":1\r\n"}};
  for (const auto& [read, answer] : counted) {
    EXPECT_EQ(bed.run({"MULTI"}), "+OK\r\n");
    EXPECT_EQ(bed.run({"SET", "other", "1"}), "+QUEUED\r\n");
    EXPECT_EQ(bed.run(read), "+QUEUED\r\n");
    EXPECT_EQ(bed.run({"EXEC"}), several) << read[0];
    bed.run({"DISCARD"});
    EXPECT_EQ(bed.run({"MULTI"}), "+OK\r\n");
    EXPECT_EQ(bed.run({"EXPIRE", read[2], "100"}), "+QUEUED\r\n");
    EXPECT_EQ(bed.run(read), "+QUEUED\r\n");
    EXPECT_EQ(bed.run({"EXEC"}), "*2\r\n:1\r\n" + answer) << read[0];
    const std::string script = "redis.call('SET', KEYS[1], 'x'); return redis.call('" + read[0] + "', 1, '" + read[2] + "')";
    EXPECT_NE(bed.run({"EVAL", script, "1", "other"}).find("this command names another: '" + read[2] + "'"), std::string::npos) << read[0];
    const std::string own = "redis.call('EXPIRE', KEYS[1], 100); return redis.call('" + read[0] + "', 1, KEYS[1])";
    EXPECT_EQ(bed.run({"EVAL", own, "1", read[2]}), answer) << read[0];
  }
}

// MEMORY USAGE names its key as any read does, its other subcommands none.
TEST(CommandAgreement, MemoryUsageNamesItsKey) {
  AgreementBed bed;
  EXPECT_EQ(bed.run({"SET", "k", "v"}), "+OK\r\n");
  EXPECT_EQ(bed.run({"MULTI"}), "+OK\r\n");
  EXPECT_EQ(bed.run({"SET", "other", "1"}), "+QUEUED\r\n");
  EXPECT_EQ(bed.run({"MEMORY", "USAGE", "k"}), "+QUEUED\r\n");
  EXPECT_EQ(bed.run({"EXEC"}),
            "-ERR this command writes more than one key, which Mimir refuses until Dannan's atomic commit across replica sets (ruling 35)\r\n");
  bed.run({"DISCARD"});
  EXPECT_EQ(bed.run({"MULTI"}), "+OK\r\n");
  EXPECT_EQ(bed.run({"EXPIRE", "k", "100"}), "+QUEUED\r\n");
  EXPECT_EQ(bed.run({"MEMORY", "USAGE", "k"}), "+QUEUED\r\n");
  EXPECT_EQ(bed.run({"MEMORY", "DOCTOR"}), "+QUEUED\r\n");
  EXPECT_TRUE(bed.run({"EXEC"}).starts_with("*3\r\n:1\r\n:"));
  const auto undeclared = bed.run({"EVAL", "redis.call('SET', KEYS[1], 'x'); return redis.call('MEMORY', 'USAGE', 'k')", "1", "other"});
  EXPECT_NE(undeclared.find("this command names another: 'k'"), std::string::npos) << undeclared;
  // Another node commits a key whose notice has not come yet.
  bed.registers->record(0, "far") = string_record("v");
  EXPECT_EQ(bed.run({"MEMORY", "USAGE", "far"}), "$-1\r\n");
  EXPECT_EQ(bed.run({"CLIENT", "STRICT", "ON"}), "+OK\r\n");
  EXPECT_TRUE(bed.run({"MEMORY", "USAGE", "far"}).starts_with(":"));
  bed.registers->refuse_reads = 1;
  EXPECT_EQ(bed.run({"MEMORY", "USAGE", "far"}), "-CLUSTERDOWN no majority of the key's replicas answered\r\n");
}

// The reads whose keys follow numkeys name them as any read does: each is
// confirmed with a majority on a strict connection, and refused without one.
TEST(CommandAgreement, AStrictReadOfSeveralCountedKeysSeesWhatAMajorityHolds) {
  AgreementBed bed;
  EXPECT_EQ(bed.run({"SADD", "k", "m"}), ":1\r\n");
  EXPECT_EQ(bed.run({"CLIENT", "STRICT", "ON"}), "+OK\r\n");
  const std::vector<std::vector<std::string>> counted{{"SINTERCARD", "2", "k", "none"},
                                                      {"ZUNION", "2", "k", "none"},
                                                      {"ZINTER", "2", "k", "none"},
                                                      {"ZDIFF", "2", "k", "none"},
                                                      {"ZINTERCARD", "2", "k", "none"}};
  for (const auto& read : counted) {
    const int before = bed.registers->reads;
    bed.run(read);
    EXPECT_EQ(bed.registers->reads - before, 2) << read[0];
    bed.registers->refuse_reads = 1;
    EXPECT_EQ(bed.run(read), "-CLUSTERDOWN no majority of the key's replicas answered\r\n") << read[0];
    bed.registers->refuse_reads = 0;
  }
  // Another node commits, and its notice has not come yet.
  for (const auto& read : counted) {
    const std::string key = "far:" + read[0];
    bed.registers->record(0, key) = string_record("far");
    EXPECT_EQ(bed.run({read[0], "1", key}), "-WRONGTYPE Operation against a key holding the wrong kind of value\r\n") << read[0];
  }
}

TEST(CommandAgreement, AStrictBlockingReadWaitsAndTimesOutWithItsReply) {
  AgreementBed bed;
  EXPECT_EQ(bed.run({"XADD", "s", "1-1", "f", "v"}), "$3\r\n1-1\r\n");
  Session waiting;
  waiting.id = bed.database->next_client_id();
  waiting.strict = true;
  std::string out;
  std::optional<std::string> woken;
  const auto read = [&](const std::string& ms) {
    woken.reset();
    return bed.database->execute(waiting, {"XREAD", "BLOCK", ms, "STREAMS", "s", "$"}, out, [&woken](std::string reply) { woken = std::move(reply); });
  };
  // While a majority is asked, a timeout waits for what it holds.
  const auto asking = read("2500");
  ASSERT_TRUE(asking.wait);
  EXPECT_EQ(asking.wait_seconds, 2.5);
  EXPECT_FALSE(bed.database->cancel_wait(*asking.wait));
  EXPECT_FALSE(woken);
  bed.settle();
  ASSERT_TRUE(woken);
  EXPECT_EQ(*woken, "*-1\r\n");
  EXPECT_EQ(bed.database->waiting(), 0u);
  // Parked, it times out at once.
  const auto parked = read("1000");
  ASSERT_TRUE(parked.wait);
  bed.settle();
  EXPECT_FALSE(woken);
  EXPECT_EQ(bed.database->cancel_wait(*parked.wait), "*-1\r\n");
  EXPECT_EQ(bed.database->waiting(), 0u);
  // Parked, it is woken by the entry after the last there was.
  const auto served = read("0");
  ASSERT_TRUE(served.wait);
  EXPECT_EQ(served.wait_seconds, 0);
  bed.settle();
  EXPECT_FALSE(woken);
  EXPECT_EQ(bed.run({"XADD", "s", "2-1", "f", "w"}), "$3\r\n2-1\r\n");
  ASSERT_TRUE(woken);
  EXPECT_EQ(*woken, "*1\r\n*2\r\n$1\r\ns\r\n*1\r\n*2\r\n$3\r\n2-1\r\n*2\r\n$1\r\nf\r\n$1\r\nw\r\n");
  EXPECT_EQ(bed.database->waiting(), 0u);
  EXPECT_TRUE(out.empty());
}

TEST(CommandAgreement, ANodeCatchingUpAnswersNothingItHasNotConfirmed) {
  AgreementBed bed;
  // The cluster holds these, and this node's view does not.
  bed.registers->record(0, "k") = string_record("v");
  bed.registers->record(0, "other") = string_record("w");
  bed.registers->votes = false;
  const auto loading = [&bed](std::vector<std::string> args) {
    const auto reply = bed.run(args);
    EXPECT_TRUE(reply.starts_with("-LOADING ")) << args[0] << ": " << reply;
  };
  EXPECT_TRUE(bed.run({"MEMORY", "USAGE", "other"}).starts_with(":"));
  loading({"SORT", "k", "BY", "w_*"});
  loading({"SORT_RO", "k", "GET", "w_*"});
  // A script reads the keys it declares, and no other.
  EXPECT_EQ(bed.run({"EVAL_RO", "return redis.call('GET', KEYS[1])", "1", "k"}), "$1\r\nv\r\n");
  loading({"EVAL_RO", "return redis.call('GET', 'other')", "1", "k"});
  loading({"EVAL_RO", "return redis.call('DBSIZE')", "1", "k"});
  // The keys that follow numkeys are confirmed as any others are, each here
  // read for the first time.
  for (const std::string name : {"SINTERCARD", "ZUNION", "ZINTER", "ZDIFF", "ZINTERCARD"}) {
    bed.registers->record(0, "first:" + name) = string_record("v");
    EXPECT_EQ(bed.run({name, "1", "first:" + name}), "-WRONGTYPE Operation against a key holding the wrong kind of value\r\n") << name;
  }
  // A key confirmed for one read is not confirmed for the next.
  loading({"EVAL", "return redis.call('GET', 'k')", "0"});
  // A transaction that only reads is refused whole, and has ended.
  EXPECT_EQ(bed.run({"MULTI"}), "+OK\r\n");
  EXPECT_EQ(bed.run({"GET", "other"}), "+QUEUED\r\n");
  loading({"EXEC"});
  EXPECT_EQ(bed.run({"EXEC"}), "-ERR EXEC without MULTI\r\n");
  // One that reads no key is served.
  EXPECT_EQ(bed.run({"MULTI"}), "+OK\r\n");
  EXPECT_EQ(bed.run({"PING"}), "+QUEUED\r\n");
  EXPECT_EQ(bed.run({"EXEC"}), "*1\r\n+PONG\r\n");
  // Caught up, its view answers.
  bed.registers->votes = true;
  const int reads = bed.registers->reads;
  EXPECT_EQ(bed.run({"GET", "k"}), "$1\r\nv\r\n");
  EXPECT_EQ(bed.registers->reads, reads);
}

}  // namespace
}  // namespace mimir::command
