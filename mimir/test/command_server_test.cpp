//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

// The server commands clients and tools call, from Valkey 8's command
// documentation: CONFIG, CLIENT LIST, INFO and KILL, INFO's sections, OBJECT,
// ROLE, WAIT, WAITAOF, MEMORY USAGE, SLOWLOG and LASTSAVE, answering what is
// true of a single-node Mimir.

#include <gtest/gtest.h>

#include <array>
#include <atomic>
#include <chrono>
#include <iterator>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "dannan/contract/time_source.h"
#include "mimir/test/fixtures/bed.h"
#include "mimir/version.h"

namespace mimir::test {
namespace {

// A clock each reading of which is `tick` after the last: a command's run,
// read at its start and its end, takes one tick.
class TickingTime final : public dannan::contract::TimeSource {
 public:
  explicit TickingTime(std::chrono::nanoseconds tick) : _tick(std::chrono::duration_cast<dannan::contract::Clock::duration>(tick).count()) {}
  dannan::contract::TimePoint now() const noexcept override {
    return dannan::contract::TimePoint(dannan::contract::Clock::duration(_at.fetch_add(_tick) + _tick));
  }

 private:
  const dannan::contract::Clock::rep _tick;
  mutable std::atomic<dannan::contract::Clock::rep> _at{0};
};

std::string bulks(const std::vector<std::string>& items) {
  std::vector<std::string> out;
  for (const auto& item : items) out.push_back(bulk(item));
  return array(out);
}

TEST(CommandServer, ConfigGetAndSet) {
  Bed bed;
  EXPECT_EQ(bed.run({"CONFIG", "GET", "maxmemory"}), bulks({"maxmemory", "0"}));
  EXPECT_EQ(bed.run({"CONFIG", "GET", "databases", "nosuch"}), bulks({"databases", "16"}));
  EXPECT_EQ(bed.run({"CONFIG", "SET", "notify-keyspace-events", "KEA"}), ok());
  // Answered in Valkey's order: 'A' first, then K, E (the differential gate's finding).
  EXPECT_EQ(bed.run({"CONFIG", "GET", "notify-keyspace-events"}), bulks({"notify-keyspace-events", "AKE"}));
  EXPECT_EQ(bed.run({"CONFIG", "SET", "notify-keyspace-events", "KEq"}),
            error("ERR CONFIG SET failed (possibly related to argument 'notify-keyspace-events') - Invalid event class character. Use 'Ag$lshzxeKEtmdn'."));
  EXPECT_EQ(bed.run({"CONFIG", "SET", "nosuch", "1"}), error("ERR Unknown option or number of arguments for CONFIG SET - 'nosuch'"));
  EXPECT_EQ(bed.run({"CONFIG", "SET", "databases", "16"}),
            error("ERR CONFIG SET failed (possibly related to argument 'databases') - can't set immutable config"));
  EXPECT_EQ(bed.run({"CONFIG", "GET", "set-max-*-entries"}), bulks({"set-max-intset-entries", "512", "set-max-listpack-entries", "128"}));
}

TEST(CommandServer, ClientListInfoAndKill) {
  Bed bed;
  bed.run({"CLIENT", "SETNAME", "me"});
  const std::string info = bed.run({"CLIENT", "INFO"});
  EXPECT_NE(info.find("id=" + std::to_string(bed.session.id) + " "), std::string::npos) << info;
  EXPECT_NE(info.find(" name=me "), std::string::npos) << info;
  // The command's full name, a container's subcommand with it, as Valkey 8.1.1
  // shows it ("cmd=client|list" from CLIENT LIST, probed).
  EXPECT_NE(info.find(" cmd=client|info "), std::string::npos) << info;
  command::Session other;
  other.id = bed.database.next_client_id();
  bool killed = false;
  other.kill = [&] { killed = true; };
  std::string out;
  bed.database.execute(other, {"PING"}, out);
  const std::string list = bed.run({"CLIENT", "LIST"});
  EXPECT_NE(list.find("id=" + std::to_string(other.id) + " "), std::string::npos) << list;
  EXPECT_EQ(bed.run({"CLIENT", "KILL", "ID", std::to_string(other.id)}), integer(1));
  EXPECT_TRUE(killed);
  EXPECT_EQ(bed.run({"CLIENT", "KILL", "ID", std::to_string(bed.session.id)}), integer(0));
  EXPECT_EQ(bed.run({"CLIENT", "KILL", "nowhere:1"}), error("ERR No such client"));
  EXPECT_EQ(bed.run({"CLIENT", "NO-EVICT", "on"}), ok());
}

TEST(CommandServer, InfoSections) {
  Bed bed;
  bed.run({"SET", "k", "v"});
  const std::string all = bed.run({"INFO"});
  for (const char* section : {"# Server", "# Clients", "# Memory", "# Persistence", "# Replication", "# Keyspace", "db0:keys=1"}) {
    EXPECT_NE(all.find(section), std::string::npos) << section;
  }
  const std::string one = bed.run({"INFO", "replication"});
  EXPECT_NE(one.find("role:master"), std::string::npos);
  EXPECT_EQ(one.find("# Server"), std::string::npos);
}

TEST(CommandServer, ObjectEncodings) {
  Bed bed;
  bed.run({"SET", "i", "12345"});
  bed.run({"SET", "e", "short"});
  bed.run({"SET", "r", std::string(50, 'x')});
  bed.run({"SADD", "is", "1", "2"});
  bed.run({"SADD", "ls", "a"});
  bed.run({"HSET", "h", "f", "v"});
  bed.run({"ZADD", "z", "1", "m"});
  bed.run({"RPUSH", "l", "x"});
  bed.run({"XADD", "st", "1-0", "f", "v"});
  EXPECT_EQ(bed.run({"OBJECT", "ENCODING", "i"}), bulk("int"));
  EXPECT_EQ(bed.run({"OBJECT", "ENCODING", "e"}), bulk("embstr"));
  EXPECT_EQ(bed.run({"OBJECT", "ENCODING", "r"}), bulk("raw"));
  EXPECT_EQ(bed.run({"OBJECT", "ENCODING", "is"}), bulk("intset"));
  EXPECT_EQ(bed.run({"OBJECT", "ENCODING", "ls"}), bulk("listpack"));
  EXPECT_EQ(bed.run({"OBJECT", "ENCODING", "h"}), bulk("listpack"));
  EXPECT_EQ(bed.run({"OBJECT", "ENCODING", "z"}), bulk("listpack"));
  EXPECT_EQ(bed.run({"OBJECT", "ENCODING", "l"}), bulk("listpack"));
  EXPECT_EQ(bed.run({"OBJECT", "ENCODING", "st"}), bulk("stream"));
  EXPECT_EQ(bed.run({"OBJECT", "ENCODING", "nosuch"}), nil());
  EXPECT_EQ(bed.run({"OBJECT", "REFCOUNT", "i"}), integer(1));
  EXPECT_EQ(bed.run({"OBJECT", "BOGUS", "i"}), error("ERR unknown subcommand 'BOGUS'. Try OBJECT HELP."));
}

TEST(CommandServer, ReplicationAndOthers) {
  Bed bed;
  EXPECT_EQ(bed.run({"ROLE"}), array({bulk("master"), integer(0), array({})}));
  EXPECT_EQ(bed.run({"WAIT", "1", "0"}), integer(0));
  EXPECT_EQ(bed.run({"WAITAOF", "1", "0", "0"}), error("ERR WAITAOF cannot be used when numlocal is set but appendonly is disabled."));
  EXPECT_EQ(bed.run({"SLOWLOG", "GET"}), array({}));
  EXPECT_EQ(bed.run({"SLOWLOG", "LEN"}), integer(0));
  EXPECT_EQ(bed.run({"LASTSAVE"}), integer(static_cast<int64_t>(bed.wall.unix_ms() / 1000)));
  bed.run({"SET", "k", "v"});
  EXPECT_EQ(bed.run({"MEMORY", "USAGE", "nosuch"}), nil());
  EXPECT_EQ(bed.run({"MEMORY", "USAGE", "k"}).substr(0, 1), ":");
}

// The rest are Valkey 8.1.1's answers (probed) to the same commands.
TEST(CommandServer, ServerCommandsRefuseAsValkeyDoes) {
  Bed bed;
  const std::string syntax = error("ERR syntax error");
  bed.run({"SET", "s", "v"});
  std::vector<std::string> members;
  for (int i = 0; i < 156; ++i) members.push_back("m" + std::to_string(i));
  std::vector<std::string> sadd{"SADD", "bigset"};
  sadd.insert(sadd.end(), members.begin(), members.end());
  EXPECT_EQ(bed.run(sadd), integer(156));
  EXPECT_EQ(bed.run({"OBJECT", "ENCODING", "bigset"}), bulk("hashtable"));
  EXPECT_EQ(bed.run({"OBJECT", "FREQ", "s"}),
            error("ERR An LFU maxmemory policy is not selected, access frequency not tracked. Please note that when switching between policies at runtime "
                  "LRU and LFU data will take some time to adjust."));
  EXPECT_EQ(bed.run({"OBJECT", "REFCOUNT", "nokey"}), nil());
  EXPECT_EQ(bed.run({"OBJECT", "ENCODING", "s", "extra"}), error("ERR wrong number of arguments for 'object|encoding' command"));

  EXPECT_EQ(bed.run({"MEMORY", "USAGE", "s", "SAMPLES", "5"}).substr(0, 1), ":");
  EXPECT_EQ(bed.run({"MEMORY", "USAGE", "s", "SAMPLES", "x"}), error("ERR value is not an integer or out of range"));
  EXPECT_EQ(bed.run({"MEMORY", "USAGE", "s", "BOGUS", "5"}), syntax);
  EXPECT_EQ(bed.run({"MEMORY", "USAGE", "s", "SAMPLES"}), syntax);
  EXPECT_EQ(bed.run({"MEMORY", "MALLOC-STATS", "extra"}), error("ERR wrong number of arguments for 'memory|malloc-stats' command"));
  EXPECT_EQ(bed.run({"MEMORY", "PURGE", "extra"}), error("ERR wrong number of arguments for 'memory|purge' command"));
  EXPECT_EQ(bed.run({"MEMORY", "BOGUS"}), error("ERR unknown subcommand 'BOGUS'. Try MEMORY HELP."));

  EXPECT_EQ(bed.run({"SLOWLOG", "RESET"}), ok());
  EXPECT_EQ(bed.run({"SLOWLOG", "GET", "-1"}), array({}));
  EXPECT_EQ(bed.run({"SLOWLOG", "GET", "x"}), error("ERR count should be greater than or equal to -1"));
  EXPECT_EQ(bed.run({"SLOWLOG", "GET", "-2"}), error("ERR count should be greater than or equal to -1"));
  EXPECT_EQ(bed.run({"SLOWLOG", "GET", "1", "2"}), error("ERR unknown subcommand or wrong number of arguments for 'GET'. Try SLOWLOG HELP."));
  EXPECT_EQ(bed.run({"SLOWLOG", "BOGUS"}), error("ERR unknown subcommand 'BOGUS'. Try SLOWLOG HELP."));

  EXPECT_EQ(bed.run({"CONFIG", "RESETSTAT"}), ok());
  EXPECT_EQ(bed.run({"CONFIG", "REWRITE"}), error("ERR The server is running without a config file"));
  EXPECT_EQ(bed.run({"CONFIG", "BOGUS"}), error("ERR unknown subcommand 'BOGUS'. Try CONFIG HELP."));

  EXPECT_EQ(bed.run({"WAIT", "0", "-1"}), error("ERR timeout is negative"));
  EXPECT_EQ(bed.run({"WAITAOF", "0", "0", "0"}), array({integer(0), integer(0)}));
  EXPECT_EQ(bed.run({"WAITAOF", "0", "0", "-1"}), error("ERR timeout is negative"));

  EXPECT_EQ(bed.run({"LATENCY", "DOCTOR", "extra"}), error("ERR wrong number of arguments for 'latency|doctor' command"));
  EXPECT_EQ(bed.run({"LATENCY", "BOGUS"}), error("ERR unknown subcommand 'BOGUS'. Try LATENCY HELP."));
  EXPECT_EQ(bed.run({"LATENCY", "LATEST", "extra"}), error("ERR wrong number of arguments for 'latency|latest' command"));
  EXPECT_EQ(bed.run({"LATENCY", "HISTORY"}), error("ERR wrong number of arguments for 'latency|history' command"));
  EXPECT_EQ(bed.run({"LATENCY", "GRAPH"}), error("ERR wrong number of arguments for 'latency|graph' command"));
  EXPECT_EQ(bed.run({"COMMANDLOG", "BOGUS"}), error("ERR unknown subcommand 'BOGUS'. Try COMMANDLOG HELP."));
  EXPECT_EQ(bed.run({"COMMANDLOG", "GET", "1"}), error("ERR wrong number of arguments for 'commandlog|get' command"));
  EXPECT_EQ(bed.run({"COMMANDLOG", "LEN"}), error("ERR wrong number of arguments for 'commandlog|len' command"));
  EXPECT_EQ(bed.run({"COMMANDLOG", "RESET"}), error("ERR wrong number of arguments for 'commandlog|reset' command"));
  EXPECT_EQ(bed.run({"COMMANDLOG", "RESET", "bogus"}), error("ERR type should be one of the following: slow, large-request, large-reply"));

  EXPECT_EQ(bed.run({"SHUTDOWN", "ABORT"}), error("ERR No shutdown in progress."));
  for (std::vector<std::string> args : {std::vector<std::string>{"SHUTDOWN", "NOSAVE", "SAVE"},
                                        {"SHUTDOWN", "ABORT", "NOW"},
                                        {"SHUTDOWN", "BOGUS"},
                                        {"BGSAVE", "BOGUS"},
                                        {"BGSAVE", "SCHEDULE", "extra"}}) {
    EXPECT_EQ(bed.run(args), syntax) << args[0] << " " << args[1];
  }
  EXPECT_EQ(bed.run({"REPLICAOF", "NO", "ONE"}), ok());
}

// The answers that hold no state: Valkey's texts, and Mimir's where it keeps
// no such state (no modules, no replication of Valkey's kind).
TEST(CommandServer, StatelessAnswers) {
  Bed bed;
  EXPECT_EQ(bed.run({"CONFIG", "SET", "hz", "20"}), ok());
  EXPECT_EQ(bed.run({"CONFIG", "GET", "hz"}), array({bulk("hz"), bulk("20")}));
  bed.run({"SET", "k", "v"});
  EXPECT_EQ(bed.run({"OBJECT", "IDLETIME", "k"}), integer(0));
  EXPECT_EQ(bed.run({"MEMORY", "DOCTOR"}), bulk("Hi Sam, I can't find any memory issue in your instance. I can only account for what occurs on this base."));
  EXPECT_EQ(bed.run({"MEMORY", "MALLOC-STATS"}), bulk("Stats not supported for the current allocator"));
  EXPECT_EQ(bed.run({"MODULE", "UNLOAD", "a", "b"}), error("ERR wrong number of arguments for 'module|unload' command"));
  EXPECT_EQ(bed.run({"MODULE", "LOAD"}), error("ERR wrong number of arguments for 'module|load' command"));
  EXPECT_EQ(bed.run({"LATENCY", "DOCTOR"}).substr(0, 1), "$");
  EXPECT_EQ(bed.run({"LATENCY", "HISTOGRAM", "nosuchcommand"}), array({}));
  EXPECT_EQ(bed.run({"REPLCONF", "listening-port", "1"}),
            error("ERR Mimir replicates through its own cluster, with no primary or replica: REPLCONF is not offered"));
  EXPECT_EQ(bed.run({"LOLWUT"}), bulk("Mimir ver. " + std::string(mimir::version) + "\n"));
  // FORCE passes the save, and this node takes no shutdown from a client.
  EXPECT_EQ(bed.run({"SHUTDOWN", "SAVE", "FORCE"}), error("ERR this node cannot be shut down by a client"));
}

// LATENCY HISTOGRAM and latency-tracking, as Valkey 8.1.1 answers them
// (probed): each command run once its refusals are past, those a transaction
// or a script runs included, counted by its full name into power-of-two steps
// of microseconds, cumulatively; a command with subcommands names each that
// ran; CONFIG RESETSTAT clears them; latency-tracking no stops the counting.
// Timed here by a clock each reading of which is 3 us after the last.
//
// What is counted is the command's execution time, as Valkey defines the
// figure: the time this node spent running the command's own code. A read
// runs where it is accepted, one tick. A write is accepted (one tick) and its
// handler then runs in its agreement (one more): 6 us, the 8 us step. The
// wait for the agreement itself is no part of it, as Valkey leaves out the
// time a command spends blocked.
TEST(CommandServer, LatencyHistogramAsValkeysTracking) {
  TickingTime ticks(std::chrono::microseconds(3));
  command::DatabaseSettings settings;
  settings.time = &ticks;
  Bed bed(settings);
  const auto one = [](const std::string& name, int64_t calls, const std::vector<std::pair<int64_t, int64_t>>& steps) {
    std::vector<std::string> flat;
    for (const auto& [usec, count] : steps) {
      flat.push_back(integer(usec));
      flat.push_back(integer(count));
    }
    return std::vector<std::string>{bulk(name), array({bulk("calls"), integer(calls), bulk("histogram_usec"), array(flat)})};
  };
  const auto histograms = [](const std::vector<std::vector<std::string>>& each) {
    std::vector<std::string> flat;
    for (const auto& pair : each) flat.insert(flat.end(), pair.begin(), pair.end());
    return array(flat);
  };
  EXPECT_EQ(bed.run({"CONFIG", "GET", "latency-tracking"}), array({bulk("latency-tracking"), bulk("yes")}));
  EXPECT_EQ(bed.run({"CONFIG", "GET", "latency-tracking-info-percentiles"}), array({bulk("latency-tracking-info-percentiles"), bulk("50 99 99.9")}));
  bed.run({"SET", "k", "v"});
  bed.run({"SET", "k", "v"});
  bed.run({"GET", "k"});
  EXPECT_EQ(bed.run({"LATENCY", "HISTOGRAM", "set"}), histograms({one("set", 2, {{8, 2}})}));
  EXPECT_EQ(bed.run({"LATENCY", "HISTOGRAM", "SET", "get", "nosuchcommand"}), histograms({one("set", 2, {{8, 2}}), one("get", 1, {{4, 1}})}));
  EXPECT_EQ(bed.run({"LATENCY", "HISTOGRAM", "set", "set"}), histograms({one("set", 2, {{8, 2}}), one("set", 2, {{8, 2}})}));
  // CONFIG's subcommands, by the container's name or their own.
  EXPECT_EQ(bed.run({"LATENCY", "HISTOGRAM", "config"}), histograms({one("config|get", 2, {{4, 2}})}));
  EXPECT_EQ(bed.run({"LATENCY", "HISTOGRAM", "CONFIG|GET"}), histograms({one("config|get", 2, {{4, 2}})}));
  EXPECT_EQ(bed.run({"LATENCY", "HISTOGRAM", "client|nosuch"}), array({}));

  // A refused command is not counted; one that fails as it runs is.
  bed.run({"CONFIG", "RESETSTAT"});
  bed.run({"GET"});
  bed.run({"NOSUCH"});
  bed.run({"INCR", "k"});
  EXPECT_EQ(bed.run({"LATENCY", "HISTOGRAM", "get", "incr", "nosuch"}), histograms({one("incr", 1, {{8, 1}})}));

  // A transaction's commands and a script's, each its own: one tick each,
  // inside the handler that calls them. The EXEC and the EVAL are writes:
  // one tick accepted, then five in the agreement (the handler's start, two
  // readings round each of its two commands, its end): 18 us, the 33 us step
  // (HDR steps are a little over powers of two: 33,023 ns here).
  bed.run({"CONFIG", "RESETSTAT"});
  bed.run({"MULTI"});
  bed.run({"INCR", "n"});
  bed.run({"INCR", "n"});
  bed.run({"EXEC"});
  bed.run({"EVAL", "redis.call('INCR',KEYS[1]); return redis.call('GET',KEYS[1])", "1", "m"});
  EXPECT_EQ(bed.run({"LATENCY", "HISTOGRAM", "incr", "multi", "exec", "eval", "get"}),
            histograms({one("incr", 3, {{4, 3}}), one("multi", 1, {{4, 1}}), one("exec", 1, {{33, 1}}), one("eval", 1, {{33, 1}}), one("get", 1, {{4, 1}})}));
  // An EXEC that only reads runs here, its two GETs inside its own run: five
  // readings, 15 us, the 16 us step; counted beside the first one's 18 us.
  bed.run({"MULTI"});
  bed.run({"GET", "a"});
  bed.run({"GET", "b"});
  bed.run({"EXEC"});
  EXPECT_EQ(bed.run({"LATENCY", "HISTOGRAM", "exec"}), histograms({one("exec", 2, {{16, 1}, {33, 2}})}));

  // Tracking off counts nothing; on again, it counts.
  bed.run({"CONFIG", "RESETSTAT"});
  EXPECT_EQ(bed.run({"CONFIG", "SET", "latency-tracking", "no"}), ok());
  bed.run({"SET", "k", "v"});
  EXPECT_EQ(bed.run({"LATENCY", "HISTOGRAM", "set"}), array({}));
  EXPECT_EQ(bed.run({"CONFIG", "SET", "latency-tracking", "yes"}), ok());
  bed.run({"SET", "k", "v"});
  EXPECT_EQ(bed.run({"LATENCY", "HISTOGRAM", "set"}), histograms({one("set", 1, {{8, 1}})}));
  EXPECT_EQ(bed.run({"CONFIG", "SET", "latency-tracking", "maybe"}),
            error("ERR CONFIG SET failed (possibly related to argument 'latency-tracking') - argument must be 'yes' or 'no'"));
  EXPECT_EQ(bed.run({"CONFIG", "SET", "latency-tracking", "YES"}), ok());
  EXPECT_EQ(bed.run({"CONFIG", "GET", "latency-tracking"}), array({bulk("latency-tracking"), bulk("yes")}));
  // RESP3: maps.
  bed.run({"HELLO", "3"});
  EXPECT_EQ(bed.run({"LATENCY", "HISTOGRAM", "set"}), "%1\r\n$3\r\nset\r\n%2\r\n$5\r\ncalls\r\n:1\r\n$14\r\nhistogram_usec\r\n%1\r\n:8\r\n:1\r\n");

  // A run that takes no time is counted as 1,024 ns: the 1 us step.
  TickingTime still(std::chrono::nanoseconds(0));
  command::DatabaseSettings unmoving;
  unmoving.time = &still;
  unmoving.latency_tracking = true;
  Bed instant(unmoving);
  instant.run({"PING"});
  EXPECT_EQ(instant.run({"LATENCY", "HISTOGRAM", "ping"}), histograms({one("ping", 1, {{1, 1}})}));
  // A node started with it off counts nothing until it is set.
  command::DatabaseSettings off;
  off.latency_tracking = false;
  Bed quiet(off);
  quiet.run({"PING"});
  EXPECT_EQ(quiet.run({"CONFIG", "GET", "latency-tracking"}), array({bulk("latency-tracking"), bulk("no")}));
  EXPECT_EQ(quiet.run({"LATENCY", "HISTOGRAM", "ping"}), array({}));
}

// latency-tracking-info-percentiles, as Valkey 8.1.1 takes it (probed): any
// numbers from 0 to 100 with one space between, kept in the order given and
// repeats too, to six decimals; none at all is allowed. INFO's latencystats
// shows those, p0 as the shortest time its bucket holds.
TEST(CommandServer, LatencyPercentilesAreSet) {
  TickingTime ticks(std::chrono::microseconds(3));
  command::DatabaseSettings settings;
  settings.time = &ticks;
  Bed bed(settings);
  const std::string name = "latency-tracking-info-percentiles";
  bed.run({"SET", "k", "v"});
  const auto shown = [&] {
    const std::string info = bed.run({"INFO", "latencystats"});
    const std::string field = "latency_percentiles_usec_set:";
    const size_t at = info.find(field);
    if (at == std::string::npos) return info;
    return info.substr(at + field.size(), info.find("\r\n", at) - at - field.size());
  };
  const auto kept = [&](const std::string& value) { return bed.run({"CONFIG", "GET", name}) == array({bulk(name), bulk(value)}); };
  const std::vector<std::array<std::string, 3>> good = {
      {"50 99", "50 99", "p50=6.015,p99=6.015"},
      {"99 50", "99 50", "p99=6.015,p50=6.015"},
      {"50 50", "50 50", "p50=6.015,p50=6.015"},
      {"0", "0", "p0=5.984"},
      {"100", "100", "p100=6.015"},
      {"50.5", "50.5", "p50.5=6.015"},
      {"99.999", "99.999", "p99.999=6.015"},
      {"50.12345678", "50.123457", "p50.123457=6.015"},
      {"", "", ""},
  };
  for (const auto& [given, value, line] : good) {
    EXPECT_EQ(bed.run({"CONFIG", "SET", name, given}), ok()) << given;
    EXPECT_TRUE(kept(value)) << given;
    EXPECT_EQ(shown(), line) << given;
  }
  bed.run({"CONFIG", "SET", name, "75"});
  const std::string failed = "ERR CONFIG SET failed (possibly related to argument '" + name + "') - ";
  for (const std::string outside : {"100.1", "-1", "50 101"})
    EXPECT_EQ(bed.run({"CONFIG", "SET", name, outside}), error(failed + name + " parameters should sit between [0.0,100.0]")) << outside;
  for (const std::string bad : {"abc", "50,99", "  10   20 ", "nan"})
    EXPECT_EQ(bed.run({"CONFIG", "SET", name, bad}), error(failed + "Invalid " + name + " parameters")) << bad;
  EXPECT_TRUE(kept("75"));
}

// A write's handler runs in its agreement, after the command is accepted, and
// its time is the command's all the same: Valkey's figure is the command's
// execution time, wherever a server runs it. Two scripts by agreement show
// it, one calling one command and one fifty (each call reads the clock at its
// start and its end, so a script that calls more runs for longer):
//   one call:    1 tick accepted, 3 in the agreement: 12 us, the 16 us step;
//   fifty calls: 1 tick accepted, 101 in the agreement: 306 us, the 528 step.
TEST(CommandServer, LatencyCountsAWritesRunInItsAgreement) {
  TickingTime ticks(std::chrono::microseconds(3));
  command::DatabaseSettings settings;
  settings.time = &ticks;
  Bed bed(settings);
  const auto histogram = [](const std::string& name, int64_t calls, int64_t usec) {
    return array({bulk(name), array({bulk("calls"), integer(calls), bulk("histogram_usec"), array({integer(usec), integer(calls)})})});
  };
  EXPECT_EQ(bed.run({"EVAL", "return redis.call('INCR',KEYS[1])", "1", "n"}), integer(1));
  EXPECT_EQ(bed.run({"LATENCY", "HISTOGRAM", "eval"}), histogram("eval", 1, 16));
  EXPECT_EQ(bed.run({"LATENCY", "HISTOGRAM", "incr"}), histogram("incr", 1, 4));
  bed.run({"CONFIG", "RESETSTAT"});
  EXPECT_EQ(bed.run({"EVAL", "local n for i = 1, 50 do n = redis.call('INCR',KEYS[1]) end return n", "1", "n"}), integer(51));
  EXPECT_EQ(bed.run({"LATENCY", "HISTOGRAM", "eval"}), histogram("eval", 1, 528));
  // Each of the fifty is counted once, as its own command.
  EXPECT_EQ(bed.run({"LATENCY", "HISTOGRAM", "incr"}), histogram("incr", 50, 4));
}

// SLOWLOG as Valkey 8's documentation gives it: a command that ran for
// slowlog-log-slower-than microseconds or more is kept, newest first, as its
// number (which only rises), the time, the microseconds it ran, its
// arguments as sent, and its client's address and name; below zero the log
// is off. A command is logged when it has run, so a CONFIG SET that lowers
// the threshold to its own time is the first entry. COMMANDLOG's slow log is
// the same log. On the 3 us clock a write runs for 6 us (accepted, then run
// in its agreement) and a read for 3, as does a CONFIG SET of these settings,
// which are each node's own and need no agreement.
TEST(CommandServer, SlowLogKeepsRunsAtOrOverItsThreshold) {
  TickingTime ticks(std::chrono::microseconds(3));
  command::DatabaseSettings settings;
  settings.time = &ticks;
  Bed bed(settings);
  bed.session.address = "192.0.2.7:50000";
  const auto logged = [&bed](int64_t id, int64_t usec, const std::vector<std::string>& args) {
    return array({integer(id), integer(static_cast<int64_t>(bed.wall.unix_ms() / 1000)), integer(usec), bulks(args), bulk("192.0.2.7:50000"), bulk("probe")});
  };
  bed.run({"CLIENT", "SETNAME", "probe"});
  // The default, 10 ms: nothing here is that slow.
  bed.run({"SET", "k", "v"});
  EXPECT_EQ(bed.run({"SLOWLOG", "LEN"}), integer(0));
  EXPECT_EQ(bed.run({"CONFIG", "SET", "slowlog-log-slower-than", "3"}), ok());
  // Raised again: this, and the GET, are now too quick for it.
  EXPECT_EQ(bed.run({"CONFIG", "SET", "slowlog-log-slower-than", "6"}), ok());
  bed.run({"GET", "k"});
  bed.run({"set", "k", "v"});
  const std::string set = logged(1, 6, {"set", "k", "v"});
  const std::string config = logged(0, 3, {"CONFIG", "SET", "slowlog-log-slower-than", "3"});
  EXPECT_EQ(bed.run({"SLOWLOG", "GET"}), array({set, config}));
  EXPECT_EQ(bed.run({"SLOWLOG", "GET", "-1"}), array({set, config}));
  EXPECT_EQ(bed.run({"SLOWLOG", "GET", "1"}), array({set}));
  EXPECT_EQ(bed.run({"SLOWLOG", "GET", "0"}), array({}));
  EXPECT_EQ(bed.run({"SLOWLOG", "LEN"}), integer(2));
  EXPECT_EQ(bed.run({"COMMANDLOG", "GET", "-1", "slow"}), array({set, config}));
  EXPECT_EQ(bed.run({"COMMANDLOG", "GET", "1", "SLOW"}), array({set}));
  EXPECT_EQ(bed.run({"COMMANDLOG", "LEN", "slow"}), integer(2));
  EXPECT_EQ(bed.run({"COMMANDLOG", "LEN", "large-request"}), integer(0));
  // A reset empties it, and the numbering goes on.
  EXPECT_EQ(bed.run({"SLOWLOG", "RESET"}), ok());
  EXPECT_EQ(bed.run({"SLOWLOG", "LEN"}), integer(0));
  bed.run({"DEL", "k"});
  EXPECT_EQ(bed.run({"SLOWLOG", "GET"}), array({logged(2, 6, {"DEL", "k"})}));
  // Below zero nothing is logged, the command that set it included.
  EXPECT_EQ(bed.run({"CONFIG", "SET", "slowlog-log-slower-than", "-1"}), ok());
  bed.run({"SET", "k", "v"});
  EXPECT_EQ(bed.run({"SLOWLOG", "LEN"}), integer(1));
  EXPECT_EQ(bed.run({"COMMANDLOG", "RESET", "slow"}), ok());
  EXPECT_EQ(bed.run({"SLOWLOG", "LEN"}), integer(0));
}

// At zero every command is logged, the log's own readers after they answer.
// The log keeps slowlog-max-len entries, and of a command at most 32
// arguments (the last place then saying how many more there were) and 128
// bytes of each (then how many more it had).
TEST(CommandServer, SlowLogTrimsToItsLengthAndCutsWhatItKeeps) {
  TickingTime ticks(std::chrono::microseconds(3));
  command::DatabaseSettings settings;
  settings.time = &ticks;
  Bed bed(settings);
  const auto logged = [&bed](int64_t id, int64_t usec, const std::vector<std::string>& args) {
    return array({integer(id), integer(static_cast<int64_t>(bed.wall.unix_ms() / 1000)), integer(usec), bulks(args), bulk(""), bulk("")});
  };
  EXPECT_EQ(bed.run({"CONFIG", "SET", "slowlog-log-slower-than", "0"}), ok());
  EXPECT_EQ(bed.run({"CONFIG", "SET", "slowlog-max-len", "2"}), ok());
  bed.run({"SET", "k", "1"});
  // Numbers 0 to 2 were used; the oldest is forgotten.
  EXPECT_EQ(bed.run({"SLOWLOG", "GET", "-1"}), array({logged(2, 6, {"SET", "k", "1"}), logged(1, 3, {"CONFIG", "SET", "slowlog-max-len", "2"})}));
  // That read is number 3.
  std::vector<std::string> many{"SADD", "s"};
  std::vector<std::string> kept{"SADD", "s"};
  for (int i = 1; i <= 40; ++i) {
    many.push_back("member" + std::to_string(i));
    if (i <= 29) kept.push_back("member" + std::to_string(i));
  }
  kept.push_back("... (11 more arguments)");
  EXPECT_EQ(bed.run(many), integer(40));
  EXPECT_EQ(bed.run({"SLOWLOG", "GET", "1"}), array({logged(4, 6, kept)}));
  // That read is number 5.
  bed.run({"SET", "long", std::string(200, 'x')});
  EXPECT_EQ(bed.run({"SLOWLOG", "GET", "1"}), array({logged(6, 6, {"SET", "long", std::string(128, 'x') + "... (72 more bytes)"})}));
  EXPECT_EQ(bed.run({"SLOWLOG", "LEN"}), integer(2));
}

// The log's entries as Valkey 8.1.1 makes them (probed). A command refused
// before it ran (its arity, an unknown name) is not logged; one that ran and
// failed is. MULTI is logged, a queued command when EXEC runs it, and EXEC
// not at all; what a script called is logged before the script, as the
// script wrote it, under the caller. An entry carries the connection's name
// as it is when the entry is made. A secret is "(redacted)": every argument
// of AUTH, HELLO's two after AUTH, and everything after ACL SETUSER, GETUSER
// and DELUSER. With slowlog-max-len 0 what is held stays and nothing is
// added. On a clock of 1 ns ticks every run is under a microsecond: 0 us.
TEST(CommandServer, SlowLogEntriesAsValkeys) {
  TickingTime ticks(std::chrono::nanoseconds(1));
  command::DatabaseSettings settings;
  settings.time = &ticks;
  settings.auth_plaintext = true;
  Bed bed(settings);
  int64_t next = 0;
  // The entry of the command just run, which took the next number.
  const auto ran = [&](const std::vector<std::string>& args, const std::string& name = "") {
    return array({integer(next++), integer(static_cast<int64_t>(bed.wall.unix_ms() / 1000)), integer(0), bulks(args), bulk(""), bulk(name)});
  };
  // The newest `count` entries; the read is logged too, after it answers.
  const auto read = [&](int count) {
    const std::string reply = bed.run({"SLOWLOG", "GET", std::to_string(count)});
    ++next;
    return reply;
  };
  EXPECT_EQ(bed.run({"CONFIG", "SET", "slowlog-log-slower-than", "0"}), ok());
  const std::string config = ran({"CONFIG", "SET", "slowlog-log-slower-than", "0"});
  EXPECT_EQ(bed.run({"SET", "onlykey"}), error("ERR wrong number of arguments for 'set' command"));
  EXPECT_EQ(bed.run({"NOSUCHCOMMAND", "a", "b"}).substr(0, 24), "-ERR unknown command 'NO");
  EXPECT_EQ(bed.run({"SET", "text", "abc"}), ok());
  const std::string set = ran({"SET", "text", "abc"});
  EXPECT_EQ(bed.run({"INCR", "text"}), error("ERR value is not an integer or out of range"));
  const std::string incr = ran({"INCR", "text"});
  EXPECT_EQ(read(-1), array({incr, set, config}));

  EXPECT_EQ(bed.run({"MULTI"}), ok());
  const std::string multi = ran({"MULTI"});
  EXPECT_EQ(bed.run({"SET", "a", "1"}), "+QUEUED\r\n");
  EXPECT_EQ(bed.run({"GET", "a"}), "+QUEUED\r\n");
  EXPECT_EQ(bed.run({"EXEC"}), array({ok(), bulk("1")}));
  const std::string queued_set = ran({"SET", "a", "1"});
  const std::string queued_get = ran({"GET", "a"});
  EXPECT_EQ(read(3), array({queued_get, queued_set, multi}));

  const std::string script = "redis.call('set',KEYS[1],'v'); return redis.call('get',KEYS[1])";
  EXPECT_EQ(bed.run({"EVAL", script, "1", "sk"}), bulk("v"));
  const std::string called_set = ran({"set", "sk", "v"});
  const std::string called_get = ran({"get", "sk"});
  const std::string eval = ran({"EVAL", script, "1", "sk"});
  EXPECT_EQ(read(3), array({eval, called_get, called_set}));

  EXPECT_EQ(bed.run({"CLIENT", "SETNAME", "probe"}), ok());
  const std::string named = ran({"CLIENT", "SETNAME", "probe"}, "probe");
  EXPECT_EQ(bed.run({"ACL", "SETUSER", "probe", "on", ">secretpw", "~*", "+@all"}), ok());
  const std::string hidden = "(redacted)";
  const std::string setuser = ran({"ACL", "SETUSER", hidden, hidden, hidden, hidden, hidden}, "probe");
  EXPECT_EQ(bed.run({"AUTH", "probe", "secretpw"}), ok());
  const std::string auth = ran({"AUTH", hidden, hidden}, "probe");
  EXPECT_EQ(bed.run({"AUTH", "probe", "wrongpw"}).substr(0, 10), "-WRONGPASS");
  const std::string refused = ran({"AUTH", hidden, hidden}, "probe");
  EXPECT_EQ(bed.run({"HELLO", "2", "AUTH", "probe", "secretpw", "SETNAME", "n"}).substr(0, 1), "*");
  const std::string hello = ran({"HELLO", "2", "AUTH", hidden, hidden, "SETNAME", "n"}, "n");
  EXPECT_EQ(bed.run({"ACL", "GETUSER", "probe"}).substr(0, 1), "*");
  const std::string getuser = ran({"ACL", "GETUSER", hidden}, "n");
  EXPECT_EQ(bed.run({"ACL", "DELUSER", "other"}), integer(0));
  const std::string deluser = ran({"ACL", "DELUSER", hidden}, "n");
  EXPECT_EQ(read(7), array({deluser, getuser, hello, refused, auth, setuser, named}));

  // Nothing is added at length 0, the command that set it included, and no
  // number is used; what was held stays.
  const int64_t held = next;
  EXPECT_EQ(bed.run({"CONFIG", "SET", "slowlog-max-len", "0"}), ok());
  bed.run({"SET", "k", "4"});
  EXPECT_EQ(bed.run({"SLOWLOG", "LEN"}), integer(held));
  EXPECT_EQ(bed.run({"CONFIG", "SET", "slowlog-max-len", "128"}), ok());
  const std::string longer = ran({"CONFIG", "SET", "slowlog-max-len", "128"}, "n");
  EXPECT_EQ(read(1), array({longer}));

  const std::string count = "ERR count should be greater than or equal to -1";
  EXPECT_EQ(bed.run({"SLOWLOG", "GET", "-2"}), error(count));
  EXPECT_EQ(bed.run({"SLOWLOG", "GET", "abc"}), error(count));
  EXPECT_EQ(bed.run({"COMMANDLOG", "GET", "-2", "slow"}), error(count));
  const auto failed = [](const std::string& name, const std::string& least) {
    return error("ERR CONFIG SET failed (possibly related to argument '" + name + "') - argument must be between " + least +
                 " and 9223372036854775807 inclusive");
  };
  EXPECT_EQ(bed.run({"CONFIG", "SET", "slowlog-log-slower-than", "-5"}), failed("slowlog-log-slower-than", "-1"));
  EXPECT_EQ(bed.run({"CONFIG", "SET", "slowlog-max-len", "-1"}), failed("slowlog-max-len", "0"));
  // One setting under two names.
  EXPECT_EQ(bed.run({"CONFIG", "SET", "commandlog-execution-slower-than", "7"}), ok());
  EXPECT_EQ(bed.run({"CONFIG", "GET", "slowlog-log-slower-than"}), bulks({"slowlog-log-slower-than", "7"}));
  EXPECT_EQ(bed.run({"CONFIG", "SET", "slowlog-max-len", "9"}), ok());
  EXPECT_EQ(bed.run({"CONFIG", "GET", "commandlog-slow-execution-max-len"}), bulks({"commandlog-slow-execution-max-len", "9"}));
  // The other two logs' settings, as Valkey names and starts them; -1 and 0
  // are both taken for a threshold.
  EXPECT_EQ(bed.run({"CONFIG", "GET", "commandlog-re*-larger-than"}),
            bulks({"commandlog-reply-larger-than", "1048576", "commandlog-request-larger-than", "1048576"}));
  EXPECT_EQ(bed.run({"CONFIG", "GET", "commandlog-large-*"}), bulks({"commandlog-large-reply-max-len", "128", "commandlog-large-request-max-len", "128"}));
  EXPECT_EQ(bed.run({"CONFIG", "SET", "commandlog-request-larger-than", "-1"}), ok());
  EXPECT_EQ(bed.run({"CONFIG", "SET", "commandlog-request-larger-than", "0"}), ok());
}

// MIGRATE's password, and with AUTH2 its user's name, are secrets too
// (Valkey 8.1.1, probed). Keys that are not here make it answer NOKEY, with
// no target asked.
TEST(CommandServer, SlowLogHidesMigratesSecrets) {
  TickingTime ticks(std::chrono::nanoseconds(1));
  command::DatabaseSettings settings;
  settings.time = &ticks;
  Bed bed(settings);
  const auto logged = [&bed](int64_t id, const std::vector<std::string>& args) {
    return array({integer(id), integer(static_cast<int64_t>(bed.wall.unix_ms() / 1000)), integer(0), bulks(args), bulk(""), bulk("")});
  };
  EXPECT_EQ(bed.run({"CONFIG", "SET", "slowlog-log-slower-than", "0"}), ok());
  EXPECT_EQ(bed.run({"MIGRATE", "127.0.0.1", "1", "k", "0", "10", "AUTH", "secretpw"}), "+NOKEY\r\n");
  EXPECT_EQ(bed.run({"MIGRATE", "127.0.0.1", "1", "k", "0", "10", "AUTH2", "user", "secretpw"}), "+NOKEY\r\n");
  EXPECT_EQ(bed.run({"MIGRATE", "127.0.0.1", "1", "", "0", "10", "AUTH", "secretpw", "KEYS", "k", "k2"}), "+NOKEY\r\n");
  const std::string hidden = "(redacted)";
  EXPECT_EQ(bed.run({"SLOWLOG", "GET", "3"}), array({logged(3, {"MIGRATE", "127.0.0.1", "1", "", "0", "10", "AUTH", hidden, "KEYS", "k", "k2"}),
                                                     logged(2, {"MIGRATE", "127.0.0.1", "1", "k", "0", "10", "AUTH2", hidden, hidden}),
                                                     logged(1, {"MIGRATE", "127.0.0.1", "1", "k", "0", "10", "AUTH", hidden})}));
}

// Every command the table marks as carrying a secret has a call here, and
// neither MONITOR nor the slow log shows the secret in it. A command marked
// without a call fails, and so does a call whose command is not marked.
TEST(CommandServer, EveryMarkedSecretIsHidden) {
  const std::map<std::string, std::vector<std::vector<std::string>>> calls{
      {"acl", {{"ACL", "SETUSER", "other", "on", ">sekret", "~*", "+@all"}}},
      {"auth", {{"AUTH", "sekret"}, {"AUTH", "other", "sekret"}}},
      {"hello", {{"HELLO", "2", "AUTH", "other", "sekret"}, {"HELLO", "2", "SETNAME", "n", "AUTH", "other", "sekret"}}},
      {"migrate",
       {{"MIGRATE", "127.0.0.1", "1", "k", "0", "10", "AUTH", "sekret"},
        {"MIGRATE", "127.0.0.1", "1", "k", "0", "10", "AUTH2", "other", "sekret"},
        {"MIGRATE", "127.0.0.1", "1", "", "0", "10", "COPY", "AUTH", "sekret", "KEYS", "k"}}},
  };
  for (const command::Spec& spec : command::all_specs()) EXPECT_EQ(spec.secret != nullptr, calls.contains(std::string(spec.name))) << spec.name;
  Bed bed;
  command::Session watcher = bed.make_session();
  std::vector<std::string> lines;
  watcher.push = [&lines](std::string bytes) { lines.push_back(std::move(bytes)); };
  std::string out;
  bed.database.execute(watcher, {"MONITOR"}, out);
  ASSERT_EQ(out, ok());
  EXPECT_EQ(bed.run({"CONFIG", "SET", "slowlog-log-slower-than", "0"}), ok());
  for (const auto& [name, of_command] : calls) {
    for (const auto& call : of_command) {
      SCOPED_TRACE(name + " with " + std::to_string(call.size()) + " arguments");
      lines.clear();
      bed.run(call);
      ASSERT_EQ(lines.size(), 1u);
      const std::string logged = bed.run({"SLOWLOG", "GET", "1"});
      for (const std::string& shown : {lines[0], logged}) {
        EXPECT_NE(shown.find(call[0]), std::string::npos) << shown;
        EXPECT_NE(shown.find("(redacted)"), std::string::npos) << shown;
        EXPECT_EQ(shown.find("sekret"), std::string::npos) << shown;
      }
    }
  }
}

// INFO's commandstats, errorstats and command counters as Valkey 8.1.1 keeps
// them (probed). A command that ran is a call, one that ran and failed a
// failed call as well; one refused before it ran (its arity) is a rejected
// call of that command and no call; an unknown command has no line. usec is
// the time its runs took, as LATENCY HISTOGRAM measures a run. Every error
// reply is counted under its first word, the refusals and the unknown
// command's with the failures. total_commands_processed counts the commands
// that ran. CONFIG RESETSTAT empties all of it and is the first call after.
// On the 3 us clock a write runs for 6 us and a read for 3.
TEST(CommandServer, InfoCountsCommandsAsValkeys) {
  TickingTime ticks(std::chrono::microseconds(3));
  command::DatabaseSettings settings;
  settings.time = &ticks;
  Bed bed(settings);
  // The line of `stats` that starts with `name`, without its end.
  const auto line = [](const std::string& stats, const std::string& name) {
    const size_t at = stats.find("\r\n" + name);
    if (at == std::string::npos) return std::string();
    const size_t end = stats.find("\r\n", at + 2);
    return stats.substr(at + 2, end - at - 2);
  };
  bed.run({"SET", "before", "v"});
  bed.run({"GET", "before", "extra"});
  EXPECT_EQ(bed.run({"CONFIG", "RESETSTAT"}), ok());
  EXPECT_EQ(bed.run({"SET", "k", "v"}), ok());
  EXPECT_EQ(bed.run({"SET", "k", "v2"}), ok());
  EXPECT_EQ(bed.run({"GET", "k"}), bulk("v2"));
  EXPECT_EQ(bed.run({"SET", "onlykey"}), error("ERR wrong number of arguments for 'set' command"));
  EXPECT_EQ(bed.run({"INCR", "k"}), error("ERR value is not an integer or out of range"));
  EXPECT_EQ(bed.run({"NOSUCHCOMMAND"}).substr(0, 21), "-ERR unknown command ");
  EXPECT_EQ(bed.run({"CONFIG", "GET", "hz"}), bulks({"hz", "10"}));

  const std::string commands = bed.run({"INFO", "commandstats"});
  EXPECT_NE(commands.find("# Commandstats\r\n"), std::string::npos) << commands;
  EXPECT_EQ(line(commands, "cmdstat_set:"), "cmdstat_set:calls=2,usec=12,usec_per_call=6.00,rejected_calls=1,failed_calls=0") << commands;
  EXPECT_EQ(line(commands, "cmdstat_get:"), "cmdstat_get:calls=1,usec=3,usec_per_call=3.00,rejected_calls=0,failed_calls=0") << commands;
  EXPECT_EQ(line(commands, "cmdstat_config|get:"), "cmdstat_config|get:calls=1,usec=3,usec_per_call=3.00,rejected_calls=0,failed_calls=0") << commands;
  const std::string incr = line(commands, "cmdstat_incr:");
  EXPECT_TRUE(incr.starts_with("cmdstat_incr:calls=1,usec=")) << commands;
  EXPECT_TRUE(incr.ends_with(",rejected_calls=0,failed_calls=1")) << commands;
  const std::string reset = line(commands, "cmdstat_config|resetstat:");
  EXPECT_TRUE(reset.starts_with("cmdstat_config|resetstat:calls=1,usec=")) << commands;
  EXPECT_TRUE(reset.ends_with(",rejected_calls=0,failed_calls=0")) << commands;
  // Nothing from before the reset, nothing for a name that is no command,
  // and this INFO is counted only once it has answered.
  EXPECT_EQ(line(commands, "cmdstat_nosuchcommand"), "") << commands;
  EXPECT_EQ(line(commands, "cmdstat_info"), "") << commands;

  const std::string errors = bed.run({"INFO", "errorstats"});
  EXPECT_NE(errors.find("# Errorstats\r\nerrorstat_ERR:count=3\r\n"), std::string::npos) << errors;

  // Eight ran: the reset, two SETs, the GET, the INCR, CONFIG GET and the two
  // INFOs before this one.
  const std::string stats = bed.run({"INFO", "stats"});
  EXPECT_EQ(line(stats, "total_commands_processed:"), "total_commands_processed:8") << stats;
  EXPECT_EQ(line(stats, "total_error_replies:"), "total_error_replies:3") << stats;
  EXPECT_EQ(line(stats, "unexpected_error_replies:"), "unexpected_error_replies:0") << stats;
  EXPECT_EQ(line(bed.run({"INFO", "commandstats"}), "cmdstat_info:").substr(0, 21), "cmdstat_info:calls=3,") << stats;
}

// The line of an INFO reply that starts with `name`, without its end.
std::string info_line(const std::string& info, const std::string& name) {
  const size_t at = info.find("\r\n" + name);
  if (at == std::string::npos) return {};
  return info.substr(at + 2, info.find("\r\n", at + 2) - at - 2);
}

std::vector<std::string> words(const std::string& text) {
  std::istringstream in(text);
  return {std::istream_iterator<std::string>(in), std::istream_iterator<std::string>()};
}

// One key of each type, as the counters' figures were measured on Valkey.
void fill(Bed& bed) {
  for (const char* command : {"set s abc", "set n 1", "rpush l b a", "hset h f 1", "sadd t a b", "zadd z 1 a 2 b", "xadd x 1-1 f v", "pfadd hl a",
                              "geoadd g 13 38 p", "xgroup create x grp 0", "config resetstat"})
    EXPECT_NE(bed.run(words(command)).front(), '-') << command;
}

// "hits misses expired", from INFO.
std::string counted(Bed& bed) {
  const std::string stats = bed.run({"INFO", "stats"});
  const auto value = [&stats](const std::string& name) {
    const std::string line = info_line(stats, name + ":");
    return line.empty() ? std::string("none") : line.substr(name.size() + 1);
  };
  EXPECT_EQ(value("evicted_keys"), "0");
  return value("keyspace_hits") + " " + value("keyspace_misses") + " " + value("expired_keys");
}

// keyspace_hits and keyspace_misses as Valkey 8.1.1 counts them (probed): one
// for each name a read looks up, repeats kept, whether or not its value is of
// the right type or holds the field; a write counts only what it reads to
// answer or to store elsewhere. A command that fails its arguments counts none.
TEST(CommandServer, InfoCountsHitsAndMissesAsValkeys) {
  struct Row {
    const char* command;
    int hits;
    int misses;
  };
  const std::vector<Row> rows{
      {"get s", 1, 0},
      {"get no", 0, 1},
      {"get l", 1, 0},
      {"getex s", 1, 0},
      {"getex no", 0, 1},
      {"getex s ex 100", 1, 0},
      {"getdel s", 1, 0},
      {"getdel no", 0, 1},
      {"getset s v", 1, 0},
      {"getset no v", 0, 1},
      {"set s v", 0, 0},
      {"set no v", 0, 0},
      {"set s v get", 1, 0},
      {"set no v get", 0, 1},
      {"set no v xx get", 0, 1},
      {"set s v nx", 0, 0},
      {"setnx s v", 0, 0},
      {"setrange s 1 z", 0, 0},
      {"getrange s 0 1", 1, 0},
      {"getrange no 0 1", 0, 1},
      {"substr s 0 1", 1, 0},
      {"strlen s", 1, 0},
      {"strlen no", 0, 1},
      {"append s x", 0, 0},
      {"incr n", 0, 0},
      {"mget s no l", 2, 1},
      {"mset s 1 no 2", 0, 0},
      {"msetnx s 1 no 2", 0, 0},
      {"lcs s no", 1, 1},
      {"exists s no s", 2, 1},
      {"type s", 1, 0},
      {"type no", 0, 1},
      {"ttl s", 1, 0},
      {"ttl no", 0, 1},
      {"pttl s", 1, 0},
      {"expiretime s", 1, 0},
      {"expiretime no", 0, 1},
      {"persist s", 0, 0},
      {"expire s 100", 0, 0},
      {"expire no 100", 0, 0},
      {"touch s no", 1, 1},
      {"object encoding s", 1, 0},
      {"object encoding no", 0, 1},
      {"object refcount s", 1, 0},
      {"object idletime no", 0, 1},
      {"memory usage s", 0, 0},
      {"memory usage no", 0, 0},
      {"dump s", 1, 0},
      {"dump no", 0, 1},
      {"restore new 0 x", 0, 0},
      {"copy s new", 1, 0},
      {"copy no new", 0, 1},
      {"copy s l", 1, 0},
      {"rename s new", 0, 0},
      {"rename no new", 0, 0},
      {"renamenx s l", 0, 0},
      {"move s 1", 0, 0},
      {"move no 1", 0, 0},
      {"del s no", 0, 0},
      {"unlink s no", 0, 0},
      {"keys *", 0, 0},
      {"scan 0", 0, 0},
      {"randomkey", 0, 0},
      {"dbsize", 0, 0},
      {"sort l alpha", 1, 0},
      {"sort no", 0, 1},
      {"sort l by w_* get s get no alpha", 1, 2},
      {"sort l alpha store out", 1, 0},
      {"sort_ro l alpha", 1, 0},
      {"bitcount s", 1, 0},
      {"bitcount no", 0, 1},
      {"bitpos s 1", 1, 0},
      {"getbit s 1", 1, 0},
      {"getbit no 1", 0, 1},
      {"setbit s 1 1", 0, 0},
      {"bitfield s get u4 0", 1, 0},
      {"bitfield no get u4 0", 0, 1},
      {"bitfield s set u4 0 1", 0, 0},
      {"bitfield s get u4 0 incrby u4 0 1", 0, 0},
      {"bitfield_ro s get u4 0", 1, 0},
      {"bitop and out s no", 1, 1},
      {"pfcount hl", 1, 0},
      {"pfcount hl no", 1, 1},
      {"pfcount no", 0, 1},
      {"pfadd hl b", 0, 0},
      {"pfmerge out hl no", 1, 2},
      {"lrange l 0 -1", 1, 0},
      {"llen l", 1, 0},
      {"llen no", 0, 1},
      {"lindex l 0", 1, 0},
      {"lpos l a", 1, 0},
      {"lpop l", 0, 0},
      {"lpop no", 0, 0},
      {"lpop l 1", 0, 0},
      {"lmpop 1 l left", 0, 0},
      {"lset l 0 z", 0, 0},
      {"lrem l 0 a", 0, 0},
      {"linsert l before a z", 0, 0},
      {"lmove l out left right", 0, 0},
      {"blpop l 1", 0, 0},
      {"blmove l out left right 1", 0, 0},
      {"hget h f", 1, 0},
      {"hget h nof", 1, 0},
      {"hget no f", 0, 1},
      {"hmget h f nof", 1, 0},
      {"hgetall h", 1, 0},
      {"hlen h", 1, 0},
      {"hexists h f", 1, 0},
      {"hexists no f", 0, 1},
      {"hstrlen h f", 1, 0},
      {"hkeys h", 1, 0},
      {"hscan h 0", 1, 0},
      {"hscan no 0", 0, 1},
      {"hrandfield h", 1, 0},
      {"hrandfield no", 0, 1},
      {"hdel h f", 0, 0},
      {"hincrby h f 1", 0, 0},
      {"scard t", 1, 0},
      {"sismember t a", 1, 0},
      {"sismember no a", 0, 1},
      {"smismember t a", 1, 0},
      {"smembers t", 1, 0},
      {"smembers no", 0, 1},
      {"srandmember t", 1, 0},
      {"srandmember no", 0, 1},
      {"spop t", 0, 0},
      {"smove t out a", 0, 0},
      {"sscan t 0", 1, 0},
      {"sinter t no", 1, 1},
      {"sinter no t", 1, 1},
      {"sintercard 2 t no", 1, 1},
      {"sunion t no", 1, 1},
      {"sdiff t no", 1, 1},
      {"sdiff no t", 1, 1},
      {"sinterstore out t no", 1, 1},
      {"sunionstore out t no", 1, 1},
      {"sdiffstore out t no", 1, 1},
      {"zscore z a", 1, 0},
      {"zscore no a", 0, 1},
      {"zmscore z a", 1, 0},
      {"zcard z", 1, 0},
      {"zrank z a", 1, 0},
      {"zrange z 0 -1", 1, 0},
      {"zrange no 0 -1", 0, 1},
      {"zrangestore out z 0 -1", 1, 0},
      {"zrangestore out no 0 -1", 0, 1},
      {"zcount z 0 1", 1, 0},
      {"zrandmember z", 1, 0},
      {"zscan z 0", 1, 0},
      {"zinter 2 z no", 1, 1},
      {"zinter 2 no z", 1, 1},
      {"zintercard 2 z no", 1, 1},
      {"zunion 2 z no", 1, 1},
      {"zdiff 2 z no", 1, 1},
      {"zinterstore out 2 z no", 1, 1},
      {"zunionstore out 2 z no", 1, 1},
      {"zdiffstore out 2 z no", 1, 1},
      {"zpopmin z", 0, 0},
      {"zmpop 1 z min", 0, 0},
      {"bzpopmin z 1", 0, 0},
      {"geopos g p", 1, 0},
      {"geodist g p p", 1, 0},
      {"geohash no p", 0, 1},
      {"geosearch g frommember p byradius 1 km", 1, 0},
      {"geosearch no frommember p byradius 1 km", 0, 1},
      {"geosearchstore out g frommember p byradius 1 km", 1, 0},
      {"georadius g 13 38 1 km", 1, 0},
      {"georadius_ro g 13 38 1 km", 1, 0},
      {"georadius g 13 38 1 km store out", 1, 0},
      {"xlen x", 1, 0},
      {"xlen no", 0, 1},
      {"xrange x - +", 1, 0},
      {"xrange no - +", 0, 1},
      {"xread streams x 0", 2, 0},
      {"xread streams no 0", 0, 2},
      {"xread streams x no 0 0", 2, 2},
      {"xreadgroup group grp c streams x >", 2, 0},
      {"xreadgroup group grp c streams no >", 0, 1},
      {"xack x grp 1-1", 1, 0},
      {"xack no grp 1-1", 0, 1},
      {"xpending x grp", 1, 0},
      {"xpending no grp", 0, 1},
      {"xinfo stream x", 1, 0},
      {"xinfo stream no", 0, 1},
      {"xinfo groups x", 1, 0},
      {"xinfo consumers x grp", 1, 0},
      {"xautoclaim x grp c 0 0", 1, 0},
      {"xclaim x grp c 0 1-1", 1, 0},
      {"xadd x * f v", 0, 0},
      {"xtrim x maxlen 0", 0, 0},
      {"xdel x 1-1", 0, 0},
      {"watch s no", 0, 0},
      {"get s extra", 0, 0},
      {"hget h", 0, 0},
      {"lrange l a b", 0, 0},
      {"getrange s a b", 0, 0},
      {"hgetall s", 1, 0},
  };
  for (const auto& row : rows) {
    Bed bed;
    fill(bed);
    bed.run(words(row.command));
    EXPECT_EQ(counted(bed), std::to_string(row.hits) + " " + std::to_string(row.misses) + " 0") << row.command;
  }
  // One that finds nothing to wait for counts its first look alone.
  Bed bed;
  fill(bed);
  bed.run_unwaited(words("xread block 20 streams no 0"));
  EXPECT_EQ(counted(bed), "0 2 0");
  EXPECT_EQ(bed.run({"CONFIG", "RESETSTAT"}), ok());
  EXPECT_EQ(counted(bed), "0 0 0");
}

// A transaction counts at its EXEC, a script what its calls look up and not
// the keys it declares, by agreement or not. Keyspace notifications change
// nothing.
TEST(CommandServer, InfoCountsHitsInsideTransactionsAndScripts) {
  for (const char* events : {"", "KEAm"}) {
    Bed bed;
    fill(bed);
    EXPECT_EQ(bed.run({"CONFIG", "SET", "notify-keyspace-events", events}), ok());
    const auto counts = [&bed](const std::vector<std::vector<std::string>>& commands) {
      EXPECT_EQ(bed.run({"CONFIG", "RESETSTAT"}), ok());
      for (const auto& command : commands) bed.run(command);
      return counted(bed);
    };
    EXPECT_EQ(counts({{"MULTI"}, {"GET", "s"}, {"DISCARD"}}), "0 0 0");
    EXPECT_EQ(counts({{"MULTI"}, {"GET", "s"}, {"GET", "no"}, {"EXEC"}}), "1 1 0");
    EXPECT_EQ(counts({{"MULTI"}, {"SET", "other", "1"}, {"GET", "s"}, {"GET", "no"}, {"EXEC"}}), "1 1 0");
    EXPECT_EQ(counts({{"EVAL", "return redis.call('get',KEYS[1])", "1", "s"}}), "1 0 0");
    EXPECT_EQ(counts({{"EVAL", "return redis.call('get',KEYS[1])", "1", "no"}}), "0 1 0");
    EXPECT_EQ(counts({{"EVAL", "return 1", "1", "s"}}), "0 0 0");
    EXPECT_EQ(counts({{"EVAL", "redis.call('set',KEYS[1],'x'); return redis.call('get',KEYS[1])", "1", "s"}}), "1 0 0");
  }
}

// expired_keys as Valkey 8.1.1 counts them (probed): each key found expired,
// once, whatever finds it, and each deleted by an expiry given in the past; a
// key never made is none.
TEST(CommandServer, InfoCountsExpiredKeysAsValkeys) {
  using namespace std::chrono_literals;
  for (const auto& [command, expected] : std::vector<std::pair<const char*, const char*>>{{"get e", "0 1 1"},
                                                                                          {"set e 1", "0 0 1"},
                                                                                          {"del e", "0 0 1"},
                                                                                          {"exists e", "0 1 1"},
                                                                                          {"incr e", "0 0 1"},
                                                                                          {"expire e 100", "0 0 1"},
                                                                                          {"scan 0", "0 0 1"},
                                                                                          {"keys *", "0 0 1"},
                                                                                          {"rename e f", "0 0 1"},
                                                                                          {"getdel e", "0 1 1"},
                                                                                          {"mget e e", "0 2 1"}}) {
    Bed bed;
    EXPECT_EQ(bed.run({"SET", "e", "1", "PX", "10"}), ok());
    bed.wall.advance(20ms);
    bed.run(words(command));
    EXPECT_EQ(counted(bed), expected) << command;
  }
  for (const auto& [command, expected] : std::vector<std::pair<const char*, const char*>>{
           {"expire e -1", "0 0 1"}, {"expireat e 1", "0 0 1"}, {"getex e exat 1", "1 0 1"}, {"set e 2 pxat 1", "0 0 1"}, {"set new 1 exat 1", "0 0 0"}}) {
    Bed bed;
    EXPECT_EQ(bed.run({"SET", "e", "1"}), ok());
    bed.run(words(command));
    EXPECT_EQ(counted(bed), expected) << command;
  }
  // Active expiry's too, and CONFIG RESETSTAT clears them.
  Bed bed;
  EXPECT_EQ(bed.run({"MSET", "a", "1", "b", "2"}), ok());
  bed.run({"PEXPIRE", "a", "10"});
  bed.run({"PEXPIRE", "b", "10"});
  bed.wall.advance(20ms);
  EXPECT_EQ(bed.database.expire_step(100), 2u);
  bed.settle();
  EXPECT_EQ(counted(bed), "0 0 2");
  EXPECT_EQ(bed.run({"CONFIG", "RESETSTAT"}), ok());
  EXPECT_EQ(counted(bed), "0 0 0");
}

// acl_access_denied_* as Valkey 8.1.1 counts them (probed): each AUTH or HELLO
// refused, and each command refused, in a transaction as it is queued, in a
// script for call and pcall alike. Asking whether one would be refused counts
// none, and neither ACL LOG RESET nor CONFIG RESETSTAT clears them.
TEST(CommandServer, InfoCountsAclDenialsAsValkeys) {
  command::DatabaseSettings settings;
  settings.auth_plaintext = true;
  Bed bed(settings);
  ASSERT_EQ(bed.run({"ACL", "SETUSER", "u", "on", ">p", "~a", "&c", "+@all", "-incr"}), ok());
  command::Session other = bed.make_session();
  const auto denied = [&bed] {
    const std::string stats = bed.run({"INFO", "stats"});
    std::string out;
    for (const char* kind : {"auth", "cmd", "key", "channel"}) {
      const std::string name = std::string("acl_access_denied_") + kind + ":";
      const std::string line = info_line(stats, name);
      out += (out.empty() ? "" : " ") + (line.empty() ? std::string("none") : line.substr(name.size()));
    }
    return out;
  };
  EXPECT_EQ(denied(), "0 0 0 0");
  bed.run_as(other, {"AUTH", "u", "wrong"});
  bed.run_as(other, {"AUTH", "nobody", "x"});
  bed.run_as(other, {"HELLO", "3", "AUTH", "u", "wrong"});
  EXPECT_EQ(denied(), "3 0 0 0");
  ASSERT_EQ(bed.run_as(other, {"AUTH", "u", "p"}), ok());
  bed.run_as(other, {"INCR", "a"});
  EXPECT_EQ(denied(), "3 1 0 0");
  bed.run_as(other, {"GET", "b"});
  bed.run_as(other, {"MGET", "a", "b", "c"});
  EXPECT_EQ(denied(), "3 1 2 0");
  bed.run_as(other, {"PUBLISH", "d", "x"});
  bed.run_as(other, {"SUBSCRIBE", "d"});
  EXPECT_EQ(denied(), "3 1 2 2");
  for (const auto& command : std::vector<std::vector<std::string>>{{"MULTI"}, {"INCR", "a"}, {"GET", "b"}, {"EXEC"}}) bed.run_as(other, command);
  EXPECT_EQ(denied(), "3 2 3 2");
  bed.run_as(other, {"EVAL", "return redis.call('get','b')", "0"});
  bed.run_as(other, {"EVAL", "return redis.pcall('incr','a')", "0"});
  EXPECT_EQ(denied(), "3 3 4 2");
  bed.run_as(other, {"EVAL", "return server.acl_check_cmd('incr','a')", "0"});
  bed.run({"ACL", "DRYRUN", "u", "INCR", "a"});
  bed.run({"ACL", "DRYRUN", "u", "GET", "b"});
  EXPECT_EQ(bed.run({"ACL", "LOG", "RESET"}), ok());
  EXPECT_EQ(bed.run({"CONFIG", "RESETSTAT"}), ok());
  EXPECT_EQ(denied(), "3 3 4 2");
}

// The clock steps 3 us at each reading: a read runs 3 us, a write 6. Each is
// told as the longest time its bucket holds, to two significant digits.
TEST(CommandServer, InfoLatencyPercentiles) {
  command::DatabaseSettings settings;
  TickingTime ticking(std::chrono::microseconds(3));
  settings.time = &ticking;
  Bed bed(settings);
  bed.run({"SET", "k", "v"});
  bed.run({"GET", "k"});
  const std::string info = bed.run({"INFO", "latencystats"});
  EXPECT_NE(info.find("\r\nlatency_percentiles_usec_set:p50=6.015,p99=6.015,p99.9=6.015\r\n"), std::string::npos) << info;
  EXPECT_NE(info.find("\r\nlatency_percentiles_usec_get:p50=3.007,p99=3.007,p99.9=3.007\r\n"), std::string::npos) << info;
}

// CONFIG SET of the encoding thresholds and the script time limits, checked
// as Valkey 8.1.1 checks them (probed): integers from 0, memory values (with
// k, kb, m, mb, g, gb), and list-max-listpack-size's 32-bit range; the two
// script time limits are one setting under two names.
TEST(CommandServer, NumericSettingsAreCheckedAsValkeys) {
  Bed bed;
  const auto failed = [](const std::string& name, const std::string& why) {
    return error("ERR CONFIG SET failed (possibly related to argument '" + name + "') - " + why);
  };
  const auto get = [&bed](const std::string& name) { return bed.run({"CONFIG", "GET", name}); };
  const auto answer = [](const std::string& name, const std::string& value) { return array({bulk(name), bulk(value)}); };
  const std::string not_integer = "argument couldn't be parsed into an integer";
  const std::string not_memory = "argument must be a memory value";
  for (const char* name : {"set-max-intset-entries", "hash-max-listpack-entries", "stream-node-max-entries", "lua-time-limit"}) {
    EXPECT_EQ(bed.run({"CONFIG", "SET", name, "abc"}), failed(name, not_integer)) << name;
    EXPECT_EQ(bed.run({"CONFIG", "SET", name, "1.5"}), failed(name, not_integer)) << name;
    EXPECT_EQ(bed.run({"CONFIG", "SET", name, "10k"}), failed(name, not_integer)) << name;
    EXPECT_EQ(bed.run({"CONFIG", "SET", name, "-1"}), failed(name, "argument must be between 0 and 9223372036854775807 inclusive")) << name;
  }
  for (const char* name : {"hash-max-listpack-value", "zset-max-listpack-value", "hll-sparse-max-bytes", "stream-node-max-bytes"}) {
    EXPECT_EQ(bed.run({"CONFIG", "SET", name, "abc"}), failed(name, not_memory)) << name;
    EXPECT_EQ(bed.run({"CONFIG", "SET", name, "-1"}), failed(name, not_memory)) << name;
    EXPECT_EQ(bed.run({"CONFIG", "SET", name, "1.5"}), failed(name, not_memory)) << name;
  }
  EXPECT_EQ(bed.run({"CONFIG", "SET", "hash-max-listpack-value", "10k"}), ok());
  EXPECT_EQ(get("hash-max-listpack-value"), answer("hash-max-listpack-value", "10000"));
  EXPECT_EQ(bed.run({"CONFIG", "SET", "hll-sparse-max-bytes", "2kb"}), ok());
  EXPECT_EQ(get("hll-sparse-max-bytes"), answer("hll-sparse-max-bytes", "2048"));
  EXPECT_EQ(bed.run({"CONFIG", "SET", "list-max-listpack-size", "-6"}), ok());
  EXPECT_EQ(get("list-max-listpack-size"), answer("list-max-listpack-size", "-6"));
  EXPECT_EQ(bed.run({"CONFIG", "SET", "list-max-listpack-size", "99999999999"}),
            failed("list-max-listpack-size", "argument must be between -2147483648 and 2147483647 inclusive"));
  EXPECT_EQ(bed.run({"CONFIG", "SET", "list-max-listpack-size", "x"}), failed("list-max-listpack-size", not_integer));
  EXPECT_EQ(bed.run({"CONFIG", "SET", "lua-time-limit", "100"}), ok());
  EXPECT_EQ(get("busy-reply-threshold"), answer("busy-reply-threshold", "100"));
  EXPECT_EQ(bed.run({"CONFIG", "SET", "busy-reply-threshold", "200"}), ok());
  EXPECT_EQ(get("lua-time-limit"), answer("lua-time-limit", "200"));
}

// MEMORY USAGE's estimate grows with what each type of value holds.
TEST(CommandServer, MemoryUsageGrowsWithEveryType) {
  Bed bed;
  const auto usage = [&bed](const std::string& key) { return std::stoll(bed.run({"MEMORY", "USAGE", key}).substr(1)); };
  bed.run({"RPUSH", "l", "a"});
  bed.run({"HSET", "h", "f", "v"});
  bed.run({"SADD", "s", "a"});
  bed.run({"ZADD", "z", "1", "a"});
  bed.run({"XADD", "x", "1-1", "f", "v"});
  for (const std::string key : {"l", "h", "s", "z", "x"}) {
    const auto before = usage(key);
    if (key == "l") bed.run({"RPUSH", "l", "bb"});
    if (key == "h") bed.run({"HSET", "h", "g", "w"});
    if (key == "s") bed.run({"SADD", "s", "bb"});
    if (key == "z") bed.run({"ZADD", "z", "2", "bb"});
    if (key == "x") bed.run({"XADD", "x", "1-2", "f", "v"});
    EXPECT_GT(usage(key), before) << key;
  }
}

TEST(CommandServer, ClientListAndKillFiltersAsValkeyTakesThem) {
  Bed bed;
  const std::string syntax = error("ERR syntax error");
  EXPECT_NE(bed.run({"CLIENT", "LIST", "TYPE", "normal"}).find("id=" + std::to_string(bed.session.id) + " "), std::string::npos);
  EXPECT_EQ(bed.run({"CLIENT", "LIST", "TYPE", "bogus"}), error("ERR Unknown client type 'bogus'"));
  EXPECT_EQ(bed.run({"CLIENT", "LIST", "ID", "0"}), error("ERR client-id should be greater than 0"));
  EXPECT_EQ(bed.run({"CLIENT", "LIST", "ID", "x"}), syntax);
  EXPECT_EQ(bed.run({"CLIENT", "LIST", "ID"}), syntax);
  EXPECT_EQ(bed.run({"CLIENT", "LIST", "BOGUS"}), syntax);
  EXPECT_EQ(bed.run({"CLIENT", "KILL", "ID", "x"}), syntax);
  EXPECT_EQ(bed.run({"CLIENT", "KILL", "ID", "0"}), error("ERR client-id should be greater than 0"));
  EXPECT_EQ(bed.run({"CLIENT", "KILL", "SKIPME", "maybe", "ID", "5"}), syntax);
  EXPECT_EQ(bed.run({"CLIENT", "KILL", "BOGUS", "x"}), syntax);
  EXPECT_EQ(bed.run({"CLIENT", "KILL", "ID", "1", "SKIPME"}), syntax);
  EXPECT_EQ(bed.run({"CLIENT", "KILL", "TYPE", "bogus"}), error("ERR Unknown client type 'bogus'"));
  EXPECT_EQ(bed.run({"CLIENT", "NO-EVICT", "maybe"}), syntax);
  EXPECT_EQ(bed.run({"CLIENT", "NO-TOUCH", "on"}), ok());

  // MAXAGE kills only what is older than it; LADDR matches no connection;
  // TYPE and ADDR and SKIPME as documented.
  command::Session other;
  other.id = bed.database.next_client_id();
  other.address = "192.0.2.1:5000";
  other.created_ms = bed.wall.unix_ms();
  int killed = 0;
  other.kill = [&] { ++killed; };
  std::string out;
  bed.database.execute(other, {"PING"}, out);
  bed.wall.advance(std::chrono::seconds(10));
  EXPECT_EQ(bed.run({"CLIENT", "KILL", "MAXAGE", "10", "ID", std::to_string(other.id)}), integer(0));
  EXPECT_EQ(bed.run({"CLIENT", "KILL", "LADDR", "192.0.2.9:6379"}), integer(0));
  EXPECT_EQ(bed.run({"CLIENT", "KILL", "TYPE", "pubsub"}), integer(0));
  EXPECT_EQ(bed.run({"CLIENT", "LIST", "ID", std::to_string(other.id)}).find("id=" + std::to_string(bed.session.id) + " "), std::string::npos);
  bed.wall.advance(std::chrono::seconds(1));
  EXPECT_EQ(bed.run({"CLIENT", "KILL", "MAXAGE", "10", "TYPE", "normal", "ADDR", "192.0.2.1:5000", "SKIPME", "yes"}), integer(1));
  EXPECT_EQ(killed, 1);
}

TEST(CommandServer, CommandListFiltersAsValkeys) {
  Bed bed;
  const auto names = [&](std::vector<std::string> args) {
    std::string reply = bed.run(args);
    std::set<std::string> out;
    size_t at = reply.find("\r\n") + 2;
    while (at < reply.size()) {
      const size_t length_end = reply.find("\r\n", at);
      const size_t length = std::stoul(reply.substr(at + 1, length_end - at - 1));
      out.insert(reply.substr(length_end + 2, length));
      at = length_end + 2 + length + 2;
    }
    return out;
  };
  EXPECT_EQ(names({"COMMAND", "LIST", "FILTERBY", "PATTERN", "config*"}),
            (std::set<std::string>{"config", "config|get", "config|help", "config|resetstat", "config|rewrite", "config|set"}));
  // Valkey's are pfadd, pfcount, pfmerge, pfselftest and pfdebug.
  const auto hll = names({"COMMAND", "LIST", "FILTERBY", "ACLCAT", "hyperloglog"});
  for (const char* name : {"pfadd", "pfcount", "pfmerge", "pfselftest", "pfdebug"}) EXPECT_TRUE(hll.count(name)) << name;
  for (const auto& name : hll) EXPECT_EQ(name.substr(0, 2), "pf") << name;
  const auto keyspace = names({"COMMAND", "LIST", "FILTERBY", "aclcat", "KEYSPACE"});
  EXPECT_TRUE(keyspace.count("object|encoding"));
  EXPECT_TRUE(keyspace.count("del"));
  EXPECT_FALSE(keyspace.count("object"));
  EXPECT_EQ(bed.run({"COMMAND", "LIST", "FILTERBY", "ACLCAT", "nosuch"}), array({}));
  EXPECT_EQ(bed.run({"COMMAND", "LIST", "FILTERBY", "MODULE", "nosuch"}), array({}));
  for (std::vector<std::string> args : {std::vector<std::string>{"COMMAND", "LIST", "FILTERBY", "ACLCAT"},
                                        {"COMMAND", "LIST", "FILTERBY", "PATTERN", "x", "y"},
                                        {"COMMAND", "LIST", "FILTERBY", "BOGUS", "x"},
                                        {"COMMAND", "LIST", "extra"}}) {
    EXPECT_EQ(bed.run(args), error("ERR syntax error")) << args.back();
  }
  EXPECT_EQ(bed.run({"COMMAND", "COUNT", "extra"}), error("ERR wrong number of arguments for 'command|count' command"));
  EXPECT_EQ(bed.run({"COMMAND", "BOGUS"}), error("ERR unknown subcommand 'BOGUS'. Try COMMAND HELP."));
  const std::string info = bed.run({"COMMAND", "INFO", "nosuch", "get"});
  EXPECT_EQ(info.substr(0, 9), "*2\r\n$-1\r\n") << info;
  // COMMAND alone and COMMAND INFO alone: every command, as many as COUNT.
  const std::string count = bed.run({"COMMAND", "COUNT"});
  const std::string all = "*" + count.substr(1, count.size() - 3) + "\r\n";
  EXPECT_EQ(bed.run({"COMMAND"}).substr(0, all.size()), all);
  EXPECT_EQ(bed.run({"COMMAND", "INFO"}).substr(0, all.size()), all);
}

}  // namespace
}  // namespace mimir::test
