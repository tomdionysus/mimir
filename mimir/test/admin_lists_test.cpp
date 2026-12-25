//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

// GET /api/v1/keyspace, /api/v1/clients, /api/v1/config and /api/v1/slowlog:
// what this node holds, who is connected to it, its settings and what ran
// slowly, as the kit's lists.

#include <gtest/gtest.h>

#include <map>
#include <optional>
#include <string>
#include <vector>

#include "dannan/json/json.h"
#include "mimir/admin/node_lists.h"
#include "mimir/test/fixtures/admin_bed.h"
#include "mimir/test/fixtures/bed.h"

namespace mimir::test {
namespace {

namespace json = dannan::json;

struct ListsBed {
  // AUTH runs, so that what the log keeps of one can be read.
  static command::DatabaseSettings settings() {
    command::DatabaseSettings made;
    made.auth_plaintext = true;
    return made;
  }
  Bed bed{settings()};
  std::optional<admin::NodeLists> lists;
  AdminBed served{[this](dannan::admin::Api& api) { lists.emplace(api, bed.database); }};

  // The page `target` answers `who` with.
  json::object page(const std::string& target, const std::string& who = "reader") {
    const auto answer = served.ask("GET", target, who);
    EXPECT_EQ(answer.result_int(), 200u) << answer.body();
    const auto parsed = json::parse(answer.body());
    if (!parsed || !parsed->is_object() || !parsed->as_object().contains("items")) {
      ADD_FAILURE() << answer.body();
      return {{"items", json::array{}}, {"next", nullptr}};
    }
    return parsed->as_object();
  }
};

TEST(AdminLists, KeyspaceListsTheDatabasesThatHoldKeys) {
  ListsBed all;
  EXPECT_EQ(all.bed.run({"SET", "a", "1"}), ok());
  EXPECT_EQ(all.bed.run({"SET", "b", "1", "EX", "100"}), ok());
  EXPECT_EQ(all.bed.run({"SELECT", "3"}), ok());
  EXPECT_EQ(all.bed.run({"SET", "c", "1"}), ok());
  const auto page = all.page("/api/v1/keyspace");
  const json::array expected{json::object{{"db", uint64_t{0}}, {"keys", uint64_t{2}}, {"expires", uint64_t{1}}},
                             json::object{{"db", uint64_t{3}}, {"keys", uint64_t{1}}, {"expires", uint64_t{0}}}};
  EXPECT_EQ(page.at("items"), json::value(expected));
  EXPECT_TRUE(page.at("next").is_null());
}

TEST(AdminLists, ClientsAreThisNodesConnections) {
  ListsBed all;
  EXPECT_EQ(all.bed.run({"CLIENT", "SETNAME", "one"}), ok());
  EXPECT_EQ(all.bed.run({"SET", "secret-key", "secret-value"}), ok());
  EXPECT_EQ(all.bed.run({"MULTI"}), ok());
  const auto page = all.page("/api/v1/clients");
  const auto& items = page.at("items").as_array();
  ASSERT_EQ(items.size(), 1u);
  const auto& client = items[0].as_object();
  EXPECT_EQ(client.at("name"), json::value("one"));
  EXPECT_EQ(client.at("user"), json::value("default"));
  EXPECT_EQ(client.at("queued"), json::value(uint64_t{0}));
  EXPECT_EQ(client.at("last_command"), json::value("multi"));
  // A command's name, and never its keys or values.
  EXPECT_EQ(json_text(page).find("secret"), std::string::npos);
}

TEST(AdminLists, ClientsAreFilteredAndPaged) {
  ListsBed all;
  auto second = all.bed.make_session();
  auto third = all.bed.make_session();
  EXPECT_EQ(all.bed.run({"CLIENT", "SETNAME", "one"}), ok());
  EXPECT_EQ(all.bed.run_as(second, {"CLIENT", "SETNAME", "two"}), ok());
  EXPECT_EQ(all.bed.run_as(third, {"CLIENT", "SETNAME", "three"}), ok());

  const auto named = all.page("/api/v1/clients?filter%5Bname%5D=two");
  ASSERT_EQ(named.at("items").as_array().size(), 1u);
  EXPECT_EQ(named.at("items").as_array()[0].as_object().at("name"), json::value("two"));

  const auto first = all.page("/api/v1/clients?limit=2");
  ASSERT_EQ(first.at("items").as_array().size(), 2u);
  ASSERT_TRUE(first.at("next").is_string());
  const auto rest = all.page("/api/v1/clients?limit=2&cursor=" + std::string(first.at("next").as_string()));
  ASSERT_EQ(rest.at("items").as_array().size(), 1u);
  EXPECT_EQ(rest.at("items").as_array()[0].as_object().at("name"), json::value("three"));
  EXPECT_TRUE(rest.at("next").is_null());

  all.bed.database.forget(second);
  all.bed.database.forget(third);
}

TEST(AdminLists, ConfigIsEverySettingWithItsReach) {
  ListsBed all;
  EXPECT_EQ(all.bed.run({"CONFIG", "SET", "slowlog-max-len", "77"}), ok());
  const auto page = all.page("/api/v1/config?limit=200");
  std::map<std::string, json::object> found;
  for (const auto& item : page.at("items").as_array()) found[std::string(item.as_object().at("name").as_string())] = item.as_object();
  EXPECT_TRUE(page.at("next").is_null());
  // Every setting CONFIG GET * knows: a RESP2 array of names and values.
  const std::string known = all.bed.run({"CONFIG", "GET", "*"});
  EXPECT_EQ(known.substr(0, known.find('\r')), "*" + std::to_string(2 * found.size()));
  ASSERT_TRUE(found.count("slowlog-max-len"));
  EXPECT_EQ(found["slowlog-max-len"], (json::object{{"name", "slowlog-max-len"}, {"value", "77"}, {"reach", "node"}, {"secret", false}}));
  ASSERT_TRUE(found.count("notify-keyspace-events"));
  EXPECT_EQ(found["notify-keyspace-events"].at("reach"), json::value("cluster"));
}

TEST(AdminLists, ValkeysSecretSettingsAreSecret) {
  for (const char* name : {"requirepass", "masterauth", "primaryauth", "tls-key-file-pass", "tls-client-key-file-pass"})
    EXPECT_TRUE(admin::secret_setting(name)) << name;
  EXPECT_FALSE(admin::secret_setting("slowlog-max-len"));
}

TEST(AdminLists, SlowLogWithoutArgumentsUnderReadAlone) {
  ListsBed all;
  EXPECT_EQ(all.bed.run({"CONFIG", "SET", "slowlog-log-slower-than", "0"}), ok());
  EXPECT_EQ(all.bed.run({"SET", "secret-key", "secret-value"}), ok());
  const auto page = all.page("/api/v1/slowlog");
  const auto& items = page.at("items").as_array();
  ASSERT_EQ(items.size(), 2u);
  // The newest first.
  const auto& set = items[0].as_object();
  EXPECT_EQ(set.at("id"), json::value(uint64_t{1}));
  EXPECT_EQ(set.at("command"), json::value("set"));
  EXPECT_EQ(set.at("argument_count"), json::value(uint64_t{3}));
  EXPECT_EQ(set.at("at_unix_ms"), json::value(static_cast<int64_t>(all.bed.wall.unix_ms() / 1000 * 1000)));
  EXPECT_TRUE(set.contains("duration_us"));
  EXPECT_FALSE(set.contains("arguments"));
  EXPECT_EQ(json_text(page).find("secret"), std::string::npos);
  // Nor can a filter ask after what is left out.
  EXPECT_EQ(all.served.ask("GET", "/api/v1/slowlog?filter%5Barguments%5D=secret-key", "reader").result_int(), 400u);
  const auto found = all.page("/api/v1/slowlog?q=secret");
  EXPECT_TRUE(found.at("items").as_array().empty());
}

TEST(AdminLists, SlowLogArgumentsNeedDataRead) {
  ListsBed all;
  all.served.verifier.allow("data", {"mimir:read", "mimir:data.read"});
  EXPECT_EQ(all.bed.run({"CONFIG", "SET", "slowlog-log-slower-than", "0"}), ok());
  EXPECT_EQ(all.bed.run({"SET", "k", std::string("\xff\n", 2)}), ok());
  std::vector<std::string> many{"SADD", "s"};
  for (int i = 0; i < 40; ++i) many.push_back("k" + std::to_string(i));
  EXPECT_EQ(all.bed.run(many), integer(40));
  all.bed.run({"AUTH", "someone", "hunter2"});
  const auto page = all.page("/api/v1/slowlog", "data");
  const auto& items = page.at("items").as_array();
  ASSERT_EQ(items.size(), 4u);
  // A password is masked under every scope.
  EXPECT_EQ(items[0].as_object().at("arguments"), json::value(json::array{"AUTH", "(redacted)", "(redacted)"}));
  EXPECT_EQ(json_text(page).find("hunter2"), std::string::npos);
  // What the log cut short is still counted.
  EXPECT_EQ(items[1].as_object().at("argument_count"), json::value(uint64_t{42}));
  EXPECT_EQ(items[1].as_object().at("arguments").as_array().size(), command::CommandLog::max_args);
  // Bytes that are not UTF-8 are shown escaped, as MONITOR shows them.
  EXPECT_EQ(items[2].as_object().at("arguments"), json::value(json::array{"SET", "k", "\"\\xff\\n\""}));
}

TEST(AdminLists, NeedTheReadScope) {
  ListsBed all;
  for (const char* path : {"/api/v1/keyspace", "/api/v1/clients", "/api/v1/config", "/api/v1/slowlog"}) {
    EXPECT_EQ(all.served.ask("GET", path).result_int(), 401u) << path;
    EXPECT_EQ(all.served.ask("GET", path, "other").result_int(), 403u) << path;
  }
}

}  // namespace
}  // namespace mimir::test
