//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

// INFO's commandstats, errorstats and command counters where commands nest,
// are refused or wait, as Valkey 8.1.1 counts them (each case probed). The
// plain cases are CommandServer.InfoCountsCommandsAsValkeys.

#include <gtest/gtest.h>

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "mimir/test/fixtures/bed.h"

namespace mimir::test {
namespace {

// A database whose counters a second connection reads, so that what the
// connection under test is in (MULTI, another user) does not matter.
struct StatsBed : Bed {
  explicit StatsBed(command::DatabaseSettings settings = {}) : Bed(std::move(settings)) {}

  command::Session reader = make_session();

  void reset() { ASSERT_EQ(run_as(reader, {"CONFIG", "RESETSTAT"}), ok()); }
  // The value after `name` and ':' in that section, or "none".
  std::string field(const std::string& section, const std::string& name) {
    const std::string info = run_as(reader, {"INFO", section});
    const size_t at = info.find("\r\n" + name + ":");
    if (at == std::string::npos) return "none";
    const size_t from = at + name.size() + 3;
    return info.substr(from, info.find("\r\n", from) - from);
  }
  // "calls/rejected/failed" of the command, or "none" with no line.
  std::string counts(const std::string& command) {
    const std::string line = field("commandstats", "cmdstat_" + command);
    if (line == "none") return line;
    const auto part = [&line](const std::string& name) {
      const size_t at = line.find(name + "=");
      if (at == std::string::npos) return std::string("?");
      const size_t from = at + name.size() + 1;
      return line.substr(from, line.find(',', from) - from);
    };
    return part("calls") + "/" + part("rejected_calls") + "/" + part("failed_calls");
  }
  std::string errors(const std::string& name) { return field("errorstats", "errorstat_" + name); }
  std::string all_errors() { return field("stats", "total_error_replies"); }
};

TEST(CommandStats, ExecCountsEachCommandItRuns) {
  StatsBed bed;
  bed.run({"SET", "k", "text"});
  bed.reset();
  bed.run({"MULTI"});
  bed.run({"INCR", "k"});
  bed.run({"SET", "other", "v"});
  // Queued is not run.
  EXPECT_EQ(bed.counts("incr"), "none");
  bed.run({"EXEC"});
  EXPECT_EQ(bed.counts("multi"), "1/0/0");
  EXPECT_EQ(bed.counts("incr"), "1/0/1");
  EXPECT_EQ(bed.counts("set"), "1/0/0");
  EXPECT_EQ(bed.counts("exec"), "1/0/0");
  EXPECT_EQ(bed.errors("ERR"), "count=1");
  EXPECT_EQ(bed.all_errors(), "1");
}

TEST(CommandStats, AnAbortedExecFails) {
  StatsBed bed;
  bed.reset();
  bed.run({"MULTI"});
  bed.run({"GET"});
  bed.run({"EXEC"});
  EXPECT_EQ(bed.counts("get"), "0/1/0");
  EXPECT_EQ(bed.counts("exec"), "1/0/1");
  EXPECT_EQ(bed.errors("ERR"), "count=1");
  EXPECT_EQ(bed.errors("EXECABORT"), "count=1");
}

TEST(CommandStats, TransactionCommandsOutOfPlace) {
  StatsBed bed;
  bed.reset();
  bed.run({"EXEC"});
  bed.run({"DISCARD"});
  EXPECT_EQ(bed.counts("exec"), "1/0/1");
  EXPECT_EQ(bed.counts("discard"), "1/0/1");
  EXPECT_EQ(bed.errors("ERR"), "count=2");
  bed.reset();
  bed.run({"MULTI"});
  bed.run({"MULTI"});
  bed.run({"WATCH", "k"});
  bed.run({"DISCARD"});
  EXPECT_EQ(bed.counts("multi"), "1/1/0");
  EXPECT_EQ(bed.counts("watch"), "0/1/0");
  EXPECT_EQ(bed.counts("discard"), "1/0/0");
}

TEST(CommandStats, AScriptsErrorIsCountedOnce) {
  StatsBed bed;
  bed.run({"SET", "k", "text"});
  const auto eval = [&bed](const std::string& script) {
    bed.reset();
    bed.run({"EVAL", script, "1", "k"});
  };
  // Raised by redis.call.
  eval("return redis.call('INCR', KEYS[1])");
  EXPECT_EQ(bed.counts("incr"), "1/0/1");
  EXPECT_EQ(bed.counts("eval"), "1/0/1");
  EXPECT_EQ(bed.errors("ERR"), "count=1");
  EXPECT_EQ(bed.all_errors(), "1");
  // Swallowed by redis.pcall.
  eval("redis.pcall('INCR', KEYS[1]) return 1");
  EXPECT_EQ(bed.counts("incr"), "1/0/1");
  EXPECT_EQ(bed.counts("eval"), "1/0/0");
  EXPECT_EQ(bed.errors("ERR"), "count=1");
  // Taken by redis.pcall and returned.
  eval("return redis.pcall('INCR', KEYS[1])");
  EXPECT_EQ(bed.counts("incr"), "1/0/1");
  EXPECT_EQ(bed.counts("eval"), "1/0/1");
  EXPECT_EQ(bed.errors("ERR"), "count=1");
  // The script's own.
  eval("return redis.error_reply('MYERR no')");
  EXPECT_EQ(bed.counts("eval"), "1/0/1");
  EXPECT_EQ(bed.errors("MYERR"), "count=1");
  EXPECT_EQ(bed.all_errors(), "1");
  // Refused inside for its arity.
  eval("return redis.call('GET')");
  EXPECT_EQ(bed.counts("get"), "0/1/0");
  EXPECT_EQ(bed.counts("eval"), "1/0/1");
  EXPECT_EQ(bed.errors("ERR"), "count=1");
  // No such script.
  bed.reset();
  bed.run({"EVALSHA", std::string(40, 'a'), "0"});
  EXPECT_EQ(bed.counts("evalsha"), "1/0/1");
  EXPECT_EQ(bed.errors("NOSCRIPT"), "count=1");
}

// Errors inside what a script returns: each its own counts, the script fails
// once for them all, and once more for each that a command counted before.
TEST(CommandStats, ErrorsNestedInAScriptsReply) {
  StatsBed bed;
  bed.run({"SET", "k", "text"});
  const auto eval = [&bed](const std::string& script) {
    bed.reset();
    bed.run({"EVAL", script, "1", "k"});
  };
  eval("return {{err='MYERR in'}, {{err='OTHER in'}}}");
  EXPECT_EQ(bed.counts("eval"), "1/0/1");
  EXPECT_EQ(bed.errors("MYERR"), "count=1");
  EXPECT_EQ(bed.errors("OTHER"), "count=1");
  EXPECT_EQ(bed.all_errors(), "2");
  eval("return {map={a={err='MYERR in'}}}");
  EXPECT_EQ(bed.counts("eval"), "1/0/1");
  EXPECT_EQ(bed.errors("MYERR"), "count=1");
  eval("return {redis.pcall('INCR', KEYS[1])}");
  EXPECT_EQ(bed.counts("incr"), "1/0/1");
  EXPECT_EQ(bed.counts("eval"), "1/0/1");
  EXPECT_EQ(bed.all_errors(), "1");
  eval("return {1, {err='MYERR in'}, redis.pcall('nosuch')}");
  EXPECT_EQ(bed.counts("eval"), "1/0/2");
  EXPECT_EQ(bed.errors("MYERR"), "count=1");
  EXPECT_EQ(bed.errors("ERR"), "count=1");
  EXPECT_EQ(bed.all_errors(), "2");
  bed.reset();
  bed.run({"MULTI"});
  bed.run({"EVAL", "return {{err='MYERR in'}}", "0"});
  bed.run({"EXEC"});
  EXPECT_EQ(bed.counts("eval"), "1/0/1");
  EXPECT_EQ(bed.counts("exec"), "1/0/0");
}

TEST(CommandStats, AScriptFailingInExec) {
  StatsBed bed;
  bed.run({"SET", "k", "text"});
  bed.reset();
  bed.run({"MULTI"});
  bed.run({"EVAL", "return redis.call('INCR', KEYS[1])", "1", "k"});
  bed.run({"EXEC"});
  EXPECT_EQ(bed.counts("incr"), "1/0/1");
  EXPECT_EQ(bed.counts("eval"), "1/0/1");
  EXPECT_EQ(bed.counts("exec"), "1/0/0");
  EXPECT_EQ(bed.all_errors(), "1");
}

TEST(CommandStats, SubcommandsRefused) {
  StatsBed bed;
  bed.reset();
  bed.run({"CONFIG", "GET"});
  bed.run({"CONFIG"});
  bed.run({"CLIENT", "nosuch"});
  EXPECT_EQ(bed.counts("config|get"), "0/1/0");
  EXPECT_EQ(bed.counts("config"), "0/1/0");
  EXPECT_EQ(bed.counts("client"), "none");
  EXPECT_EQ(bed.counts("client|nosuch"), "none");
  EXPECT_EQ(bed.errors("ERR"), "count=3");
}

TEST(CommandStats, ABlockingCommandCountsWhenItEnds) {
  StatsBed bed;
  command::Session blocked = bed.make_session();
  std::optional<std::string> woken;
  const auto park = [&](const std::vector<std::string>& args) {
    std::string out;
    woken.reset();
    const auto executed = bed.database.execute(blocked, args, out, [&woken](std::string reply) { woken = std::move(reply); });
    bed.settle();
    return executed.wait.has_value() && !woken;
  };
  bed.reset();
  ASSERT_TRUE(park({"BLPOP", "list", "0"}));
  EXPECT_EQ(bed.counts("blpop"), "none");
  bed.run({"RPUSH", "list", "a"});
  ASSERT_TRUE(woken.has_value());
  EXPECT_EQ(bed.counts("blpop"), "1/0/0");
  EXPECT_EQ(bed.counts("rpush"), "1/0/0");
  // Served onto a key of another type, it fails.
  bed.run({"SET", "text", "v"});
  bed.reset();
  ASSERT_TRUE(park({"BLMOVE", "list", "text", "LEFT", "RIGHT", "0"}));
  bed.run({"RPUSH", "list", "a"});
  ASSERT_TRUE(woken.has_value());
  EXPECT_EQ(bed.counts("blmove"), "1/0/1");
  EXPECT_EQ(bed.errors("WRONGTYPE"), "count=1");
}

TEST(CommandStats, RefusedUsers) {
  command::DatabaseSettings settings;
  settings.auth_plaintext = true;
  StatsBed bed(settings);
  ASSERT_EQ(bed.run({"ACL", "SETUSER", "w", "on", ">pw", "~k*", "-@all", "+get", "+auth"}), ok());
  bed.reset();
  bed.run({"AUTH", "w", "wrong"});
  EXPECT_EQ(bed.counts("auth"), "1/0/1");
  EXPECT_EQ(bed.errors("WRONGPASS"), "count=1");
  ASSERT_EQ(bed.run({"AUTH", "w", "pw"}), ok());
  bed.run({"SET", "k", "v"});
  bed.run({"GET", "x"});
  EXPECT_EQ(bed.counts("set"), "0/1/0");
  EXPECT_EQ(bed.counts("get"), "0/1/0");
  EXPECT_EQ(bed.errors("NOPERM"), "count=2");
}

TEST(CommandStats, ErrorNamesAndTheirLimit) {
  StatsBed bed;
  const auto fail = [&bed](const std::string& text) { bed.run({"EVAL", "return {err=ARGV[1]}", "0", text}); };
  bed.reset();
  fail("has:colon x");
  EXPECT_EQ(bed.errors("has_colon"), "count=1");
  bed.reset();
  for (int i = 0; i < 140; ++i) fail("E" + std::to_string(i) + " no");
  EXPECT_EQ(bed.errors("E0"), "count=1");
  EXPECT_EQ(bed.errors("E127"), "count=1");
  EXPECT_EQ(bed.errors("ERRORSTATS_OVERFLOW"), "count=12");
  EXPECT_EQ(bed.errors("E139"), "none");
  EXPECT_EQ(bed.all_errors(), "140");
}

TEST(CommandStats, WhichSectionsShow) {
  StatsBed bed;
  const auto shows = [&bed](const std::vector<std::string>& args, const std::string& header) {
    return bed.run(args).find("# " + header + "\r\n") != std::string::npos;
  };
  bed.reset();
  for (const std::vector<std::string>& args : {std::vector<std::string>{"INFO"}, {"INFO", "default"}}) {
    EXPECT_TRUE(shows(args, "Errorstats"));
    EXPECT_FALSE(shows(args, "Commandstats"));
    EXPECT_FALSE(shows(args, "Latencystats"));
  }
  for (const std::string all : {"all", "everything"}) {
    EXPECT_TRUE(shows({"INFO", all}, "Errorstats"));
    EXPECT_TRUE(shows({"INFO", all}, "Commandstats"));
    EXPECT_TRUE(shows({"INFO", all}, "Latencystats"));
  }
}

}  // namespace
}  // namespace mimir::test
