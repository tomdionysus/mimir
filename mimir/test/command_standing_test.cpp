//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

#include <gtest/gtest.h>

#include <memory>
#include <string>
#include <vector>

#include "mimir/test/fixtures/bed.h"
#include "mimir/test/fixtures/set_standing.h"

// What a node answers by its standing in the cluster (the cluster model's
// state tables): not founded, behind on a shard, and a shard whose replica set
// was formed again.
namespace mimir::test {
namespace {

command::DatabaseSettings with(std::shared_ptr<SetStanding> standing) {
  command::DatabaseSettings settings;
  settings.standing = std::move(standing);
  return settings;
}

struct StandingBed {
  std::shared_ptr<SetStanding> standing = std::make_shared<SetStanding>();
  Bed bed{with(standing)};

  std::string behind_reads() {
    const std::string info = bed.run({"INFO", "stats"});
    const std::string field = "mimir_reads_behind:";
    const auto at = info.find(field);
    if (at == std::string::npos) return "<no field>";
    return info.substr(at + field.size(), info.find("\r\n", at) - at - field.size());
  }
};

const std::string not_founded = error("CLUSTERDOWN this node is not founded: found a cluster on it, or join it to one");

TEST(CommandStanding, ANodeNotFoundedRefusesEveryReadAndWrite) {
  StandingBed on;
  on.standing->is_founded = false;
  const std::vector<std::vector<std::string>> refused = {
      {"GET", "k"},
      {"SET", "k", "v"},
      {"DEL", "k"},
      {"WATCH", "k"},
      {"BLPOP", "k", "1"},
      {"DBSIZE"},
      {"KEYS", "*"},
      {"SCAN", "0"},
      {"RANDOMKEY"},
      {"FLUSHALL"},
      {"FLUSHDB"},
      {"MEMORY", "USAGE", "k"},
      {"EVAL", "return 1", "0"},
      {"EVAL", "return 1", "1", "k"},
      {"SCRIPT", "LOAD", "return 1"},
      {"FUNCTION", "LOAD", "#!lua name=l\nredis.register_function('f', function() return 1 end)"},
      {"ACL", "SETUSER", "alice", "on"},
  };
  for (const auto& args : refused) EXPECT_EQ(on.bed.run(args), not_founded) << args[0];
}

TEST(CommandStanding, ANodeNotFoundedStillAnswersForItself) {
  StandingBed on;
  on.standing->is_founded = false;
  EXPECT_EQ(on.bed.run({"PING"}), "+PONG\r\n");
  EXPECT_NE(on.bed.run({"INFO"}).find("mimir_version:"), std::string::npos);
  EXPECT_EQ(on.bed.run({"HELLO", "2"}).front(), '*');
  EXPECT_EQ(on.bed.run({"CLIENT", "ID"}).front(), ':');
  EXPECT_EQ(on.bed.run({"ACL", "WHOAMI"}), bulk("default"));
  EXPECT_EQ(on.bed.run({"SELECT", "1"}), ok());
}

TEST(CommandStanding, ARefusalWhileQueueingAbortsTheTransaction) {
  StandingBed on;
  on.standing->is_founded = false;
  EXPECT_EQ(on.bed.run({"MULTI"}), ok());
  EXPECT_EQ(on.bed.run({"SET", "k", "v"}), not_founded);
  EXPECT_EQ(on.bed.run({"EXEC"}), error("EXECABORT Transaction discarded because of previous errors."));
}

TEST(CommandStanding, ANodeFoundedLaterAnswersFromThen) {
  StandingBed on;
  on.standing->is_founded = false;
  EXPECT_EQ(on.bed.run({"SET", "k", "v"}), not_founded);
  on.standing->is_founded = true;
  EXPECT_EQ(on.bed.run({"SET", "k", "v"}), ok());
  EXPECT_EQ(on.bed.run({"GET", "k"}), bulk("v"));
}

const std::string stores_lost = error(
    "CLUSTERDOWN this node's stores are lost and no node that holds their data is in reach: it answers once one is, or an operator starts it without them");

TEST(CommandStanding, ANodeWhoseStoresAreLostRefusesUntilAHolderIsInReach) {
  StandingBed on;
  EXPECT_EQ(on.bed.run({"SET", "k", "v"}), ok());
  on.standing->lost = true;
  EXPECT_EQ(on.bed.run({"GET", "k"}), stores_lost);
  EXPECT_EQ(on.bed.run({"SET", "k", "w"}), stores_lost);
  EXPECT_EQ(on.bed.run({"DBSIZE"}), stores_lost);
  EXPECT_EQ(on.bed.run({"PING"}), "+PONG\r\n");
  on.standing->lost = false;
  EXPECT_EQ(on.bed.run({"GET", "k"}), bulk("v"));
}

// A transaction queued before the stores were lost.
TEST(CommandStanding, StoresLostWhileATransactionQueuesRefuseItsExec) {
  StandingBed on;
  EXPECT_EQ(on.bed.run({"MULTI"}), ok());
  EXPECT_EQ(on.bed.run({"SET", "k", "v"}), "+QUEUED\r\n");
  on.standing->lost = true;
  EXPECT_EQ(on.bed.run({"EXEC"}), stores_lost);
  on.standing->lost = false;
  EXPECT_EQ(on.bed.run({"GET", "k"}), nil());
}

const std::string not_arrived = error("TRYAGAIN this node has not yet heard from its cluster where its data is kept: it answers once it has");

// The cluster may hold the key, so "no such key" would be false.
TEST(CommandStanding, ANodeItsDataHasNotReachedNeverAnswersNotFound) {
  StandingBed on;
  on.standing->has_arrived = false;
  const std::vector<std::vector<std::string>> refused = {
      {"GET", "k"},   {"EXISTS", "k"}, {"TTL", "k"},  {"TYPE", "k"},       {"SET", "k", "v"},         {"DEL", "k"},
      {"WATCH", "k"}, {"DBSIZE"},      {"KEYS", "*"}, {"BLPOP", "k", "1"}, {"EVAL", "return 1", "0"},
  };
  for (const auto& args : refused) EXPECT_EQ(on.bed.run(args), not_arrived) << args[0];
  EXPECT_EQ(on.bed.run({"PING"}), "+PONG\r\n");
}

TEST(CommandStanding, ANodeAnswersOnceItsDataHasReachedIt) {
  StandingBed on;
  on.standing->has_arrived = false;
  EXPECT_EQ(on.bed.run({"SET", "k", "v"}), not_arrived);
  on.standing->has_arrived = true;
  EXPECT_EQ(on.bed.run({"GET", "k"}), nil());
  EXPECT_EQ(on.bed.run({"SET", "k", "v"}), ok());
  EXPECT_EQ(on.bed.run({"GET", "k"}), bulk("v"));
}

// Waiting does not help a node of no cluster, so it is never told to try again.
TEST(CommandStanding, ANodeNotFoundedIsNeverToldToTryAgain) {
  StandingBed on;
  on.standing->is_founded = false;
  on.standing->has_arrived = false;
  EXPECT_EQ(on.bed.run({"GET", "k"}), not_founded);
}

// A node joining holds some of the data: it answers from that, and says so.
TEST(CommandStanding, ANodeBehindOnEveryShardStillAnswersWhatItHolds) {
  StandingBed on;
  EXPECT_EQ(on.bed.run({"SET", "k", "v"}), ok());
  for (uint32_t shard = 0; shard < on.standing->shards(); ++shard) on.standing->behind.insert(shard);
  EXPECT_EQ(on.bed.run({"GET", "k"}), bulk("v"));
  EXPECT_EQ(on.bed.run({"SET", "k", "w"}), ok());
  EXPECT_EQ(on.bed.run({"GET", "k"}), bulk("w"));
  EXPECT_EQ(on.behind_reads(), "2");
}

TEST(CommandStanding, AReadOfAShardBehindIsAnsweredAndCounted) {
  StandingBed on;
  EXPECT_EQ(on.bed.run({"SET", "k", "v"}), ok());
  EXPECT_EQ(on.bed.run({"GET", "k"}), bulk("v"));
  EXPECT_EQ(on.behind_reads(), "0");

  on.standing->behind = {on.standing->shard_of("k")};
  EXPECT_EQ(on.bed.run({"GET", "k"}), bulk("v"));
  EXPECT_EQ(on.behind_reads(), "1");
  // The whole keyspace holds the shard that is behind.
  EXPECT_EQ(on.bed.run({"DBSIZE"}), integer(1));
  EXPECT_EQ(on.behind_reads(), "2");
  // Not a read of data.
  EXPECT_EQ(on.bed.run({"PING"}), "+PONG\r\n");
  EXPECT_EQ(on.behind_reads(), "2");
}

TEST(CommandStanding, AReadOfAShardCaughtUpIsNotCounted) {
  StandingBed on;
  ASSERT_NE(on.standing->shard_of("k"), on.standing->shard_of("other"));
  on.standing->behind = {on.standing->shard_of("other")};
  EXPECT_EQ(on.bed.run({"GET", "k"}), nil());
  EXPECT_EQ(on.behind_reads(), "0");
}

TEST(CommandStanding, AStrictReadOfAShardBehindIsNotCounted) {
  StandingBed on;
  EXPECT_EQ(on.bed.run({"SET", "k", "v"}), ok());
  EXPECT_EQ(on.bed.run({"CLIENT", "STRICT", "ON"}), ok());
  on.standing->behind = {on.standing->shard_of("k")};
  EXPECT_EQ(on.bed.run({"GET", "k"}), bulk("v"));
  EXPECT_EQ(on.behind_reads(), "0");
}

TEST(CommandStanding, AShardFormedAgainBreaksItsWatches) {
  StandingBed on;
  EXPECT_EQ(on.bed.run({"WATCH", "k"}), ok());
  on.standing->reform(on.standing->shard_of("k"));
  EXPECT_EQ(on.bed.run({"MULTI"}), ok());
  EXPECT_EQ(on.bed.run({"SET", "k", "v"}), "+QUEUED\r\n");
  EXPECT_EQ(on.bed.run({"EXEC"}), "*-1\r\n");
  EXPECT_EQ(on.bed.run({"GET", "k"}), nil());
  // The watch ended with its EXEC: the next one stands.
  EXPECT_EQ(on.bed.run({"WATCH", "k"}), ok());
  EXPECT_EQ(on.bed.run({"MULTI"}), ok());
  EXPECT_EQ(on.bed.run({"SET", "k", "v"}), "+QUEUED\r\n");
  EXPECT_EQ(on.bed.run({"EXEC"}), array({ok()}));
}

TEST(CommandStanding, AShardFormedAgainBreaksAWatchWhoseExecOnlyReads) {
  StandingBed on;
  EXPECT_EQ(on.bed.run({"WATCH", "k"}), ok());
  on.standing->reform(on.standing->shard_of("k"));
  EXPECT_EQ(on.bed.run({"MULTI"}), ok());
  EXPECT_EQ(on.bed.run({"GET", "k"}), "+QUEUED\r\n");
  EXPECT_EQ(on.bed.run({"EXEC"}), "*-1\r\n");
}

TEST(CommandStanding, AShardFormedAgainLeavesTheOthersWatches) {
  StandingBed on;
  ASSERT_NE(on.standing->shard_of("k"), on.standing->shard_of("other"));
  EXPECT_EQ(on.bed.run({"WATCH", "k"}), ok());
  on.standing->reform(on.standing->shard_of("other"));
  EXPECT_EQ(on.bed.run({"MULTI"}), ok());
  EXPECT_EQ(on.bed.run({"SET", "k", "v"}), "+QUEUED\r\n");
  EXPECT_EQ(on.bed.run({"EXEC"}), array({ok()}));
}

// The set is formed again after the WATCH asked its majority and before its
// answer: what it read may be of the old set.
TEST(CommandStanding, AShardFormedAgainWhileAWatchIsReadBreaksIt) {
  StandingBed on;
  std::string out, woken;
  const auto executed = on.bed.database.execute(on.bed.session, {"WATCH", "k"}, out, [&woken](std::string reply) { woken = std::move(reply); });
  ASSERT_TRUE(executed.wait.has_value());
  on.standing->reform(on.standing->shard_of("k"));
  on.bed.settle();
  ASSERT_EQ(woken, ok());
  EXPECT_EQ(on.bed.run({"MULTI"}), ok());
  EXPECT_EQ(on.bed.run({"SET", "k", "v"}), "+QUEUED\r\n");
  EXPECT_EQ(on.bed.run({"EXEC"}), "*-1\r\n");
}

// The set is formed again after the EXEC was sent and before it is decided.
TEST(CommandStanding, AShardFormedAgainWhileAnExecIsProposedBreaksIt) {
  StandingBed on;
  EXPECT_EQ(on.bed.run({"WATCH", "k"}), ok());
  EXPECT_EQ(on.bed.run({"MULTI"}), ok());
  EXPECT_EQ(on.bed.run({"SET", "k", "v"}), "+QUEUED\r\n");
  std::string out, woken;
  const auto executed = on.bed.database.execute(on.bed.session, {"EXEC"}, out, [&woken](std::string reply) { woken = std::move(reply); });
  ASSERT_TRUE(executed.wait.has_value());
  on.standing->reform(on.standing->shard_of("k"));
  on.bed.settle();
  EXPECT_EQ(woken, "*-1\r\n");
  EXPECT_EQ(on.bed.run({"GET", "k"}), nil());
}

// A pop parked on `keys`, its attempt run to its end if `settled`.
struct ParkedPop {
  ParkedPop(StandingBed& on, const std::vector<std::string>& keys, bool settled = true) : database(on.bed.database), session(on.bed.make_session()) {
    std::vector<std::string> args{"BLPOP"};
    args.insert(args.end(), keys.begin(), keys.end());
    args.push_back("0");
    std::string out;
    parked = database.execute(session, args, out, [this](std::string reply) { woken = std::move(reply); }).wait.has_value();
    if (settled) on.bed.settle();
  }
  ParkedPop(const ParkedPop&) = delete;
  ParkedPop& operator=(const ParkedPop&) = delete;
  ~ParkedPop() { leave(); }
  // Its client goes, as a connection that closes.
  void leave() { database.forget(session); }

  command::Database& database;
  command::Session session;
  bool parked = false;
  std::string woken;
};

// What a set formed again holds and this node has not seen: a list of one.
cluster::Record unseen_list(const std::string& key, const std::string& item) {
  Bed other;
  EXPECT_EQ(other.run({"RPUSH", key, item}), integer(1));
  return other.agreements->record(0, key);
}

const std::string popped = array({bulk("k"), bulk("v")});

TEST(CommandStanding, AShardFormedAgainIsAskedByAPopWaitingOnIt) {
  StandingBed on;
  ParkedPop pop(on, {"k"});
  ASSERT_TRUE(pop.parked);
  ASSERT_EQ(pop.woken, "");
  on.bed.agreements->record(0, "k") = unseen_list("k", "v");
  on.standing->reform(on.standing->shard_of("k"));
  on.bed.settle();
  EXPECT_EQ(pop.woken, popped);
}

TEST(CommandStanding, AShardFormedAgainIsAskedByAPopOfSeveralKeys) {
  StandingBed on;
  ParkedPop pop(on, {"first", "k"});
  ASSERT_TRUE(pop.parked);
  ASSERT_EQ(pop.woken, "");
  on.bed.agreements->record(0, "k") = unseen_list("k", "v");
  on.standing->reform(on.standing->shard_of("k"));
  on.bed.settle();
  EXPECT_EQ(pop.woken, popped);
}

// The pop's attempt was decided by the old set and its answer is still coming.
TEST(CommandStanding, AShardFormedAgainIsAskedByAPopWhoseAnswerIsComing) {
  for (const auto& keys : std::vector<std::vector<std::string>>{{"k"}, {"first", "k"}}) {
    StandingBed on;
    ParkedPop pop(on, keys, false);
    ASSERT_TRUE(pop.parked);
    on.bed.io.restart();
    ASSERT_EQ(on.bed.io.run_one(), 1u);
    on.bed.agreements->record(0, "k") = unseen_list("k", "v");
    on.standing->reform(on.standing->shard_of("k"));
    on.bed.settle();
    EXPECT_EQ(pop.woken, popped) << keys.size() << " keys";
  }
}

TEST(CommandStanding, AShardFormedAgainIsNotAskedByAPopOnAnother) {
  StandingBed on;
  ASSERT_NE(on.standing->shard_of("k"), on.standing->shard_of("other"));
  ParkedPop pop(on, {"k"});
  on.bed.agreements->record(0, "k") = unseen_list("k", "v");
  on.standing->reform(on.standing->shard_of("other"));
  on.bed.settle();
  EXPECT_EQ(pop.woken, "");
  on.standing->reform(on.standing->shard_of("k"));
  on.bed.settle();
  EXPECT_EQ(pop.woken, popped);
}

// The oldest pop's client goes before it has asked: the next in line asks.
TEST(CommandStanding, AShardFormedAgainIsAskedByTheNextWhenTheOldestPopGoes) {
  StandingBed on;
  ParkedPop oldest(on, {"k"});
  ParkedPop next(on, {"k"});
  ASSERT_TRUE(oldest.parked && next.parked);
  on.standing->reform(on.standing->shard_of("k"));
  on.bed.io.restart();
  ASSERT_EQ(on.bed.io.run_one(), 1u);
  // The oldest asked, and found nothing; its set is formed again since.
  on.bed.agreements->record(0, "k") = unseen_list("k", "v");
  on.standing->reform(on.standing->shard_of("k"));
  oldest.leave();
  on.bed.settle();
  EXPECT_EQ(oldest.woken, "");
  EXPECT_EQ(next.woken, popped);
}

// One that finds nothing in the new set waits on, and a push still serves it.
TEST(CommandStanding, APopThatFindsNothingInTheNewSetWaitsOn) {
  StandingBed on;
  ParkedPop pop(on, {"k"});
  on.standing->reform(on.standing->shard_of("k"));
  on.bed.settle();
  EXPECT_EQ(pop.woken, "");
  EXPECT_EQ(on.bed.run({"RPUSH", "k", "v"}), integer(1));
  EXPECT_EQ(pop.woken, popped);
}

TEST(CommandStanding, ADatabaseStopsListeningAsItGoes) {
  auto standing = std::make_shared<SetStanding>();
  {
    Bed bed(with(standing));
    EXPECT_TRUE(standing->listened_to());
  }
  EXPECT_FALSE(standing->listened_to());
}

}  // namespace
}  // namespace mimir::test
