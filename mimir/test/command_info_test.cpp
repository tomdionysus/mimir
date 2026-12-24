//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

// INFO and CLIENT INFO as whole texts, from Valkey 8's documented form (a
// "# Section" line, then "name:value" lines, a blank line between sections;
// one line of "name=value" fields for a client), and the values they are
// rendered from.

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "dannan/contract/time_source.h"
#include "mimir/command/info.h"
#include "mimir/test/fixtures/bed.h"
#include "mimir/version.h"

namespace mimir::test {
namespace {

using command::Info;

// Each reading is 3 us after the last: a read runs for 3 us, a write for 6
// (accepted, then run in its agreement).
class ThreeMicroseconds final : public dannan::contract::TimeSource {
 public:
  dannan::contract::TimePoint now() const noexcept override {
    return dannan::contract::TimePoint(std::chrono::duration_cast<dannan::contract::Clock::duration>(std::chrono::microseconds(3 * ++_reads)));
  }

 private:
  mutable std::atomic<int64_t> _reads{0};
};

command::DatabaseSettings on(const ThreeMicroseconds& ticks) {
  command::DatabaseSettings settings;
  settings.time = &ticks;
  return settings;
}

// A node a day, an hour, a minute and a second old that has run two writes, a
// read that found its key, one that did not, and one of the wrong type.
struct Used {
  Used() {
    bed.wall.advance(std::chrono::seconds(90061));
    EXPECT_EQ(bed.run({"SET", "k", "v"}), ok());
    EXPECT_EQ(bed.run({"SET", "e", "v", "EX", "100"}), ok());
    EXPECT_EQ(bed.run({"GET", "k"}), bulk("v"));
    EXPECT_EQ(bed.run({"GET", "nosuch"}), nil());
    EXPECT_EQ(bed.run({"LLEN", "k"}), error("WRONGTYPE Operation against a key holding the wrong kind of value"));
  }
  ThreeMicroseconds ticks;
  Bed bed{on(ticks)};
};

const Info::Value* figure(const Info& info, const std::string& title, const std::string& name) {
  for (const auto& section : info.sections) {
    if (section.title != title) continue;
    for (const auto& [key, value] : section.figures) {
      if (key == name) return &value;
    }
  }
  return nullptr;
}

TEST(CommandInfo, EverythingIsThisText) {
  Used used;
  const command::DatabaseSettings names;
  const auto batched = used.bed.database.batched();
  const std::string expected = "# Server\r\nredis_version:" + names.redis_version + "\r\nserver_name:" + names.server_name +
                               "\r\nvalkey_version:" + names.compatible_version + "\r\nmimir_version:" + std::string(mimir::version) +
                               "\r\n"
                               "server_mode:standalone\r\nredis_mode:standalone\r\nprocess_id:0\r\n"
                               "uptime_in_seconds:90061\r\nuptime_in_days:1\r\nhz:10\r\n"
                               "\r\n# Clients\r\nconnected_clients:1\r\nblocked_clients:0\r\npubsub_clients:0\r\nwatching_clients:0\r\nmimir_tls_groups:\r\n"
                               "\r\n# Memory\r\nmaxmemory:0\r\nmaxmemory_policy:noeviction\r\n"
                               "\r\n# Persistence\r\nloading:0\r\naof_enabled:0\r\nmimir_catching_up:0\r\nmimir_store_damaged_records:0\r\n"
                               "mimir_store_repairs:0\r\nmimir_store_repair_failed:\r\nmimir_store_damaged_records_not_kept:0\r\n"
                               "\r\n# Stats\r\ntotal_commands_processed:5\r\nexpired_keys:0\r\nevicted_keys:0\r\nkeyspace_hits:2\r\nkeyspace_misses:1\r\n"
                               "acl_access_denied_auth:0\r\nacl_access_denied_cmd:0\r\nacl_access_denied_key:0\r\nacl_access_denied_channel:0\r\n"
                               "unexpected_error_replies:0\r\ntotal_error_replies:1\r\nmimir_batched_changes:" +
                               std::to_string(batched.changes) + "\r\nmimir_batched_writes:" + std::to_string(batched.writes) +
                               "\r\n"
                               "\r\n# Replication\r\nrole:master\r\nconnected_slaves:0\r\n"
                               "\r\n# Commandstats\r\n"
                               "cmdstat_get:calls=2,usec=6,usec_per_call=3.00,rejected_calls=0,failed_calls=0\r\n"
                               "cmdstat_llen:calls=1,usec=3,usec_per_call=3.00,rejected_calls=0,failed_calls=1\r\n"
                               "cmdstat_set:calls=2,usec=12,usec_per_call=6.00,rejected_calls=0,failed_calls=0\r\n"
                               "\r\n# Errorstats\r\nerrorstat_WRONGTYPE:count=1\r\n"
                               "\r\n# Latencystats\r\n"
                               "latency_percentiles_usec_get:p50=3.007,p99=3.007,p99.9=3.007\r\n"
                               "latency_percentiles_usec_llen:p50=3.007,p99=3.007,p99.9=3.007\r\n"
                               "latency_percentiles_usec_set:p50=6.015,p99=6.015,p99.9=6.015\r\n"
                               "\r\n# Keyspace\r\ndb0:keys=2,expires=1,avg_ttl=0\r\n";
  EXPECT_EQ(used.bed.run({"INFO", "everything"}), bulk(expected));
}

TEST(CommandInfo, ClientInfoIsThisLine) {
  Bed bed;
  bed.session.address = "192.0.2.7:50000";
  bed.session.created_ms = bed.wall.unix_ms();
  EXPECT_EQ(bed.run({"CLIENT", "SETNAME", "worker"}), ok());
  EXPECT_EQ(bed.run({"CLIENT", "SETINFO", "LIB-NAME", "redis-py"}), ok());
  EXPECT_EQ(bed.run({"CLIENT", "SETINFO", "LIB-VER", "5.0.0"}), ok());
  EXPECT_EQ(bed.run({"SELECT", "3"}), ok());
  EXPECT_EQ(bed.run({"WATCH", "k"}), ok());
  bed.wall.advance(std::chrono::seconds(75));
  EXPECT_EQ(bed.run({"CLIENT", "INFO"}),
            bulk("id=" + std::to_string(bed.session.id) +
                 " addr=192.0.2.7:50000 laddr= fd=-1 name=worker age=75 idle=0 flags=N capa= db=3 sub=0 psub=0 ssub=0 multi=-1 watch=1 qbuf=0"
                 " qbuf-free=0 argv-mem=0 multi-mem=0 rbs=0 rbp=0 obl=0 oll=0 omem=0 tot-mem=0 events=r cmd=client|info user=default redir=-1"
                 " resp=2 lib-name=redis-py lib-ver=5.0.0 tot-cmds=6\n"));
}

// The figures are numbers, not text: whoever wants one parses nothing.
TEST(CommandInfo, FiguresAreValues) {
  Used used;
  const Info info = command::info_of(used.bed.database, {"everything"}, used.bed.wall.unix_ms());
  const auto is = [&info](const std::string& title, const std::string& name, const Info::Value& expected) {
    const Info::Value* found = figure(info, title, name);
    ASSERT_NE(found, nullptr) << name;
    EXPECT_TRUE(*found == expected) << name;
  };
  is("Server", "uptime_in_seconds", uint64_t{90061});
  is("Server", "mimir_version", std::string(mimir::version));
  is("Stats", "keyspace_hits", uint64_t{2});
  is("Persistence", "mimir_store_repair_failed", Info::Numbers{});
  is("Commandstats", "cmdstat_set",
     Info::Fields{{"calls", uint64_t{2}},
                  {"usec", uint64_t{12}},
                  {"usec_per_call", Info::Decimal{6.0, 2}},
                  {"rejected_calls", uint64_t{0}},
                  {"failed_calls", uint64_t{0}}});
  is("Keyspace", "db0", Info::Fields{{"keys", uint64_t{2}}, {"expires", uint64_t{1}}, {"avg_ttl", uint64_t{0}}});
}

// The TLS connections open now, by the key exchange group each agreed on; one
// in plaintext is in none, and one that has gone is counted no more.
TEST(CommandInfo, TlsConnectionsAreCountedByGroup) {
  Bed bed;
  const auto groups = [&bed] {
    const Info info = command::info_of(bed.database, {"clients"}, bed.wall.unix_ms());
    const Info::Value* found = figure(info, "Clients", "mimir_tls_groups");
    return found ? std::optional(std::get<Info::Fields>(*found)) : std::nullopt;
  };
  EXPECT_EQ(bed.run({"PING"}), "+PONG\r\n");
  EXPECT_EQ(groups(), Info::Fields{});
  std::vector<command::Session> sessions(3);
  const std::vector<std::string> agreed{"X25519MLKEM768", "x25519", "X25519MLKEM768"};
  for (size_t i = 0; i < sessions.size(); ++i) {
    sessions[i] = bed.make_session();
    sessions[i].tls = true;
    sessions[i].tls_group = agreed[i];
    EXPECT_EQ(bed.run_as(sessions[i], {"PING"}), "+PONG\r\n");
  }
  EXPECT_EQ(groups(), (Info::Fields{{"X25519MLKEM768", uint64_t{2}}, {"x25519", uint64_t{1}}}));
  bed.database.forget(sessions[1]);
  EXPECT_EQ(groups(), (Info::Fields{{"X25519MLKEM768", uint64_t{2}}}));
  for (auto& session : sessions) bed.database.forget(session);
}

// Sections are chosen by name in any case; one asked for twice is told once,
// and one Mimir does not keep adds nothing.
TEST(CommandInfo, SectionsAreChosenByName) {
  Used used;
  const auto titles = [&](const std::vector<std::string>& asked) {
    std::string out;
    for (const auto& section : command::info_of(used.bed.database, asked, used.bed.wall.unix_ms()).sections) out += section.title + " ";
    return out;
  };
  const std::string usual = "Server Clients Memory Persistence Stats Replication Errorstats Keyspace ";
  const std::string every = "Server Clients Memory Persistence Stats Replication Commandstats Errorstats Latencystats Keyspace ";
  EXPECT_EQ(titles({}), usual);
  EXPECT_EQ(titles({"default"}), usual);
  EXPECT_EQ(titles({"ALL"}), every);
  EXPECT_EQ(titles({"everything"}), every);
  EXPECT_EQ(titles({"Keyspace", "memory", "KEYSPACE"}), "Memory Keyspace ");
  EXPECT_EQ(titles({"nosuch"}), "");
  EXPECT_EQ(titles({"default", "commandstats"}), "Server Clients Memory Persistence Stats Replication Commandstats Errorstats Keyspace ");
}

TEST(CommandInfo, TextOfEachKindOfValue) {
  Info info;
  info.sections.push_back({"One",
                           {{"count", uint64_t{18446744073709551615u}},
                            {"part", Info::Decimal{1.0 / 3, 3}},
                            {"after", uint64_t{7}},
                            {"word", std::string("a b")},
                            {"slots", Info::Numbers{3, 16383}},
                            {"fields", Info::Fields{{"a", uint64_t{1}}, {"b", Info::Decimal{2, 2}}, {"c", std::string("x")}}},
                            {"none", Info::Fields{}}}});
  info.sections.push_back({"Two", {}});
  EXPECT_EQ(command::info_text(info),
            "# One\r\ncount:18446744073709551615\r\npart:0.333\r\nafter:7\r\nword:a b\r\nslots:3,16383\r\nfields:a=1,b=2.00,c=x\r\nnone:\r\n\r\n# Two\r\n");
  EXPECT_EQ(command::info_text({}), "");
}

TEST(CommandInfo, AClientsFieldsAreValues) {
  command::Session session;
  session.id = 9;
  session.created_ms = 1'000;
  session.last_ms = 61'500;
  session.in_multi = true;
  session.queued = {{"GET", "k"}, {"GET", "l"}};
  session.subscriptions = 2;
  session.strict = true;
  session.protocol = resp::Protocol::resp3;
  const auto client = command::client_info_of(session, 91'000);
  EXPECT_EQ(client.id, 9);
  EXPECT_EQ(client.age_seconds, 90u);
  EXPECT_EQ(client.idle_seconds, 29u);
  EXPECT_EQ(client.queued, 2u);
  EXPECT_EQ(client.subscriptions, 2u);
  EXPECT_EQ(client.protocol, 3);
  EXPECT_TRUE(client.strict);
  const std::string line = command::client_text(client);
  EXPECT_NE(line.find(" flags=Px "), std::string::npos) << line;
  EXPECT_NE(line.find(" multi=2 "), std::string::npos) << line;
  EXPECT_TRUE(line.ends_with(" strict=1\n")) << line;
  // A clock set back makes no age.
  EXPECT_EQ(command::client_info_of(session, 0).age_seconds, 0u);
}

}  // namespace
}  // namespace mimir::test
