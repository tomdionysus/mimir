//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

// GET /api/v1/keys and /api/v1/keys/{id}: the keys this node holds, walked as
// SCAN walks them, and the first part of one's value. Neither changes anything.

#include <gtest/gtest.h>

#include <chrono>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "dannan/json/json.h"
#include "mimir/admin/key_routes.h"
#include "mimir/command/browse.h"
#include "mimir/test/fixtures/admin_bed.h"
#include "mimir/test/fixtures/bed.h"

namespace mimir::test {
namespace {

namespace json = dannan::json;
using namespace std::chrono_literals;

struct KeysBed {
  Bed bed;
  AdminBed served{[this](dannan::admin::Api& api) { admin::add_key_routes(api, bed.database); }};

  // "other" holds mimir:data.read, and not mimir:read.
  json::object read(const std::string& target) {
    const auto answer = served.ask("GET", target, "other");
    EXPECT_EQ(answer.result_int(), 200u) << target << " " << answer.body();
    const auto parsed = json::parse(answer.body());
    if (answer.result_int() != 200 || !parsed || !parsed->is_object()) return {};
    return parsed->as_object();
  }
  unsigned status(const std::string& target, const std::string& who = "other") { return served.ask("GET", target, who).result_int(); }

  struct Walked {
    // Each key shown, with how many times.
    std::map<std::string, int> keys;
    size_t pages = 0;
    size_t empty_pages = 0;
  };
  // Every page of a search, by `query`, which names no cursor; `between` is run
  // after each page that has a next.
  Walked walk(const std::string& query, const std::function<void()>& between = {}) {
    Walked out;
    std::string cursor;
    do {
      const auto page = read("/api/v1/keys?" + query + (cursor.empty() ? "" : "&cursor=" + cursor));
      if (!page.contains("items") || !page.contains("next")) {
        ADD_FAILURE() << "no page";
        return out;
      }
      const auto& items = page.at("items").as_array();
      ++out.pages;
      if (items.empty()) ++out.empty_pages;
      for (const auto& item : items) ++out.keys[std::string(item.as_object().at("key").as_string())];
      cursor = page.at("next").is_null() ? "" : std::string(page.at("next").as_string());
      if (!cursor.empty() && between) between();
    } while (!cursor.empty() && out.pages < 1000);
    return out;
  }
  // The one key a search finds.
  json::object only(const std::string& query) {
    const auto page = read("/api/v1/keys?" + query);
    if (!page.contains("items") || page.at("items").as_array().size() != 1) {
      ADD_FAILURE() << json_text(page);
      return {{"id", ""}};
    }
    return page.at("items").as_array()[0].as_object();
  }
  json::object view(const std::string& key, const std::string& query = {}) { return read("/api/v1/keys/" + admin::id_of_key(key).value() + query); }
};

TEST(AdminKeys, NeedDataReadAlone) {
  KeysBed all;
  EXPECT_EQ(all.bed.run({"SET", "k", "v"}), ok());
  const std::string one = "/api/v1/keys/" + admin::id_of_key("k").value();
  for (const std::string& target : {std::string("/api/v1/keys"), one}) {
    EXPECT_EQ(all.status(target, ""), 401u) << target;
    EXPECT_EQ(all.status(target, "reader"), 403u) << target;
    EXPECT_EQ(all.status(target), 200u) << target;
  }
}

TEST(AdminKeys, AWalkGivesEachKeyOnce) {
  KeysBed all;
  std::map<std::string, int> expected;
  for (int i = 0; i < 25; ++i) {
    const std::string key = "k" + std::to_string(i);
    EXPECT_EQ(all.bed.run({"SET", key, "v"}), ok());
    expected[key] = 1;
  }
  const auto walked = all.walk("limit=10");
  EXPECT_EQ(walked.keys, expected);
  EXPECT_GE(walked.pages, 3u);
}

TEST(AdminKeys, AWalkGivesEachKeyOnceWhileOthersComeAndGo) {
  KeysBed all;
  for (int i = 0; i < 300; ++i) EXPECT_EQ(all.bed.run({"SET", "stays" + std::to_string(i), "v"}), ok());
  // Five keys come after each page, and the five before them go.
  int turns = 0;
  const auto walked = all.walk("limit=10", [&] {
    for (int i = 0; i < 5; ++i) {
      EXPECT_EQ(all.bed.run({"SET", "comes" + std::to_string(turns) + ":" + std::to_string(i), "v"}), ok());
      if (turns > 0) {
        EXPECT_EQ(all.bed.run({"DEL", "comes" + std::to_string(turns - 1) + ":" + std::to_string(i)}), integer(1));
      }
    }
    ++turns;
  });
  EXPECT_GE(turns, 29);
  for (int i = 0; i < 300; ++i) EXPECT_EQ(walked.keys.count("stays" + std::to_string(i)), 1u) << i;
  // A key that came may be given or not, as SCAN has it, but none is given twice.
  for (const auto& [key, times] : walked.keys) EXPECT_EQ(times, 1) << key;
}

TEST(AdminKeys, APageIsBoundedWhateverIsAsked) {
  KeysBed all;
  std::vector<std::string> command{"MSET"};
  for (int i = 0; i < 1500; ++i) command.insert(command.end(), {"k" + std::to_string(i), "v"});
  EXPECT_EQ(all.bed.run(command), ok());
  // The kit's own sizes: 100 when none is asked, and 1000 at most.
  for (const auto& [target, most] : std::map<std::string, size_t>{{"/api/v1/keys", 100}, {"/api/v1/keys?limit=1000000", 1000}}) {
    const auto page = all.read(target);
    EXPECT_EQ(page.at("items").as_array().size(), most) << target;
    EXPECT_TRUE(page.at("next").is_string()) << target;
  }
}

TEST(AdminKeys, AnEmptyDatabaseIsOneEmptyPage) {
  KeysBed all;
  const auto page = all.read("/api/v1/keys");
  EXPECT_EQ(page, (json::object{{"items", json::array{}}, {"next", nullptr}}));
}

TEST(AdminKeys, APatternFewKeysMatchGivesEmptyPagesThatAreNotTheLast) {
  KeysBed all;
  std::vector<std::string> command{"MSET"};
  for (size_t i = 0; i < 2 * command::search_budget + 100; ++i) {
    command.push_back("k" + std::to_string(i));
    command.push_back("v");
    if (command.size() < 1000) continue;
    ASSERT_EQ(all.bed.run(command), ok());
    command.resize(1);
  }
  if (command.size() > 1) {
    ASSERT_EQ(all.bed.run(command), ok());
  }
  EXPECT_EQ(all.bed.run({"SET", "wanted", "v"}), ok());
  const auto walked = all.walk("match=want*");
  EXPECT_EQ(walked.keys, (std::map<std::string, int>{{"wanted", 1}}));
  EXPECT_GE(walked.pages, 3u);
  EXPECT_GE(walked.empty_pages, 2u);
}

TEST(AdminKeys, AreFoundByPatternTypeAndDatabase) {
  KeysBed all;
  EXPECT_EQ(all.bed.run({"SET", "a:1", "v"}), ok());
  EXPECT_EQ(all.bed.run({"RPUSH", "a:2", "x", "y"}), integer(2));
  EXPECT_EQ(all.bed.run({"SET", "b:1", "v"}), ok());
  EXPECT_EQ(all.bed.run({"SELECT", "3"}), ok());
  EXPECT_EQ(all.bed.run({"SET", "c", "v"}), ok());
  EXPECT_EQ(all.walk("match=a%3A*").keys, (std::map<std::string, int>{{"a:1", 1}, {"a:2", 1}}));
  EXPECT_EQ(all.walk("type=LIST").keys, (std::map<std::string, int>{{"a:2", 1}}));
  EXPECT_EQ(all.walk("db=3").keys, (std::map<std::string, int>{{"c", 1}}));
  EXPECT_EQ(all.view("c", "?db=3").at("value"), json::value("v"));
  EXPECT_EQ(all.status("/api/v1/keys/" + admin::id_of_key("c").value()), 404u);
}

TEST(AdminKeys, AnItemSaysWhatTheKeyIs) {
  KeysBed all;
  EXPECT_EQ(all.bed.run({"RPUSH", "list", "x", "y"}), integer(2));
  EXPECT_EQ(all.bed.run({"PEXPIREAT", "list", std::to_string(all.bed.wall.unix_ms() + 5000)}), integer(1));
  const json::object expected{{"id", "bGlzdA"}, {"key", "list"}, {"key_bytes", 4}, {"type", "list"}, {"expires_unix_ms", all.bed.wall.unix_ms() + 5000},
                              {"length", 2}};
  EXPECT_EQ(all.only("limit=10"), expected);
}

TEST(AdminKeys, AnyKeyIsReadBackByItsId) {
  KeysBed all;
  const std::vector<std::string> keys{std::string("\xff\x00\xfe", 3), "a/b?c#d%", "", "-", "caf\xc3\xa9"};
  for (const auto& key : keys) {
    EXPECT_EQ(all.bed.run({"SET", key, "held"}), ok());
    const auto found = all.only("limit=10");
    const auto view = all.read("/api/v1/keys/" + std::string(found.at("id").as_string()));
    EXPECT_EQ(view.at("id"), found.at("id"));
    EXPECT_EQ(view.at("value"), json::value("held"));
    EXPECT_EQ(view.at("key_bytes"), json::value(key.size()));
    EXPECT_EQ(all.bed.run({"DEL", key}), integer(1));
  }
}

TEST(AdminKeys, AKeyTooLongForAUrlIsListedWithoutAnId) {
  KeysBed all;
  // The longest that has an id is read back by it, so the bound is one a request can carry.
  const std::string longest(admin::longest_named_key, 'k');
  EXPECT_EQ(all.bed.run({"SET", longest, "held"}), ok());
  EXPECT_EQ(all.view(longest).at("value"), json::value("held"));
  EXPECT_EQ(all.bed.run({"DEL", longest}), integer(1));

  EXPECT_EQ(all.bed.run({"SET", longest + "k", "held"}), ok());
  const auto item = all.only("limit=10");
  EXPECT_TRUE(item.at("id").is_null());
  EXPECT_EQ(item.at("key_bytes"), json::value(longest.size() + 1));
  EXPECT_LT(item.at("key").as_string().size(), 2000u);
}

TEST(AdminKeys, AViewIsEachTypesOwn) {
  KeysBed all;
  EXPECT_EQ(all.bed.run({"SET", "string", "12"}), ok());
  EXPECT_EQ(all.bed.run({"RPUSH", "list", "b", "a"}), integer(2));
  EXPECT_EQ(all.bed.run({"SADD", "set", "2", "1"}), integer(2));
  EXPECT_EQ(all.bed.run({"HSET", "hash", "f", "v"}), integer(1));
  EXPECT_EQ(all.bed.run({"ZADD", "zset", "inf", "last", "1.5", "first"}), integer(2));
  EXPECT_EQ(all.bed.run({"XADD", "stream", "1-1", "f", "v", "g", "w"}), bulk("1-1"));
  EXPECT_EQ(all.bed.run({"XADD", "stream", "2-1", "f", "x"}), bulk("2-1"));
  const std::map<std::string, json::value> expected{
      {"string", "12"},
      {"list", json::array{"b", "a"}},
      {"set", json::array{"1", "2"}},
      {"hash", json::array{json::object{{"field", "f"}, {"value", "v"}}}},
      {"zset", json::array{json::object{{"member", "first"}, {"score", "1.5"}}, json::object{{"member", "last"}, {"score", "inf"}}}},
      {"stream", json::array{json::object{{"id", "1-1"},
                                          {"fields", json::array{json::object{{"field", "f"}, {"value", "v"}}, json::object{{"field", "g"}, {"value", "w"}}}}},
                             json::object{{"id", "2-1"}, {"fields", json::array{json::object{{"field", "f"}, {"value", "x"}}}}}}},
  };
  for (const auto& [name, value] : expected) {
    const auto view = all.view(name);
    ASSERT_TRUE(view.contains("value")) << name;
    EXPECT_EQ(view.at("type"), json::value(name));
    EXPECT_EQ(view.at("value"), value) << name << " " << json_text(view);
    EXPECT_EQ(view.at("truncated"), json::value(false)) << name;
    EXPECT_EQ(bulk(std::string(view.at("encoding").as_string())), all.bed.run({"OBJECT", "ENCODING", name}));
  }
}

TEST(AdminKeys, ALargeValueIsCutShort) {
  KeysBed all;
  // Two bytes each, after one of one: the bound falls inside a character.
  std::string text = "a";
  while (text.size() < 2 * command::view_bytes) text += "\xc3\xa9";
  EXPECT_EQ(all.bed.run({"SET", "string", text}), ok());
  const auto string = all.view("string");
  EXPECT_EQ(string.at("truncated"), json::value(true));
  EXPECT_EQ(string.at("length"), json::value(text.size()));
  EXPECT_EQ(string.at("value"), json::value(text.substr(0, command::view_bytes - 1)));

  for (const auto& [add, name] : std::vector<std::pair<std::string, std::string>>{{"RPUSH", "list"}, {"SADD", "numbers"}, {"SADD", "words"}}) {
    std::vector<std::string> command{add, name};
    for (size_t i = 0; i < command::view_items; ++i) command.push_back((name == "words" ? "w" : "") + std::to_string(1000 + i));
    EXPECT_EQ(all.bed.run(command), integer(command::view_items));
    // Exactly as many as a view holds is all of it.
    EXPECT_EQ(all.view(name).at("truncated"), json::value(false)) << name;
    // RPUSH answers with the length, SADD with how many were added.
    EXPECT_EQ(all.bed.run({add, name, name == "words" ? "w1" : "1"}), integer(add == "SADD" ? 1 : command::view_items + 1));
    const auto view = all.view(name);
    EXPECT_EQ(view.at("truncated"), json::value(true)) << name;
    EXPECT_EQ(view.at("value").as_array().size(), command::view_items) << name;
    EXPECT_EQ(view.at("length"), json::value(command::view_items + 1)) << name;
  }

  // One entry of many fields is bounded as many entries are.
  std::vector<std::string> command{"XADD", "stream", "1-1"};
  for (size_t i = 0; i < 2 * command::view_items; ++i) command.insert(command.end(), {"f", "v"});
  EXPECT_EQ(all.bed.run(command), bulk("1-1"));
  const auto stream = all.view("stream");
  EXPECT_EQ(stream.at("truncated"), json::value(true));
  EXPECT_LT(stream.at("value").as_array().at(0).as_object().at("fields").as_array().size(), command::view_items + 1);
}

TEST(AdminKeys, AnExpiredKeyIsNotGiven) {
  KeysBed all;
  EXPECT_EQ(all.bed.run({"SET", "gone", "v", "PX", "10"}), ok());
  EXPECT_EQ(all.bed.run({"SET", "kept", "v"}), ok());
  all.bed.wall.advance(11ms);
  EXPECT_EQ(all.walk("limit=10").keys, (std::map<std::string, int>{{"kept", 1}}));
  EXPECT_EQ(all.status("/api/v1/keys/" + admin::id_of_key("gone").value()), 404u);
}

TEST(AdminKeys, CountNoLookup) {
  KeysBed all;
  EXPECT_EQ(all.bed.run({"SET", "k", "v"}), ok());
  const auto before = all.bed.run({"INFO", "stats"});
  const auto figure = [](const std::string& info, const std::string& name) {
    const auto at = info.find(name + ":");
    return at == std::string::npos ? std::string("none") : info.substr(at, info.find('\r', at) - at);
  };
  ASSERT_NE(figure(before, "keyspace_hits"), "none");
  all.view("k");
  all.walk("limit=10");
  EXPECT_EQ(all.status("/api/v1/keys/" + admin::id_of_key("absent").value()), 404u);
  const auto after = all.bed.run({"INFO", "stats"});
  EXPECT_EQ(figure(after, "keyspace_hits"), figure(before, "keyspace_hits"));
  EXPECT_EQ(figure(after, "keyspace_misses"), figure(before, "keyspace_misses"));
}

TEST(AdminKeys, AQueryThatIsNotUnderstoodIsRefused) {
  KeysBed all;
  EXPECT_EQ(all.bed.run({"SET", "k", "v"}), ok());
  const std::string id = admin::id_of_key("k").value();
  for (const std::string& target :
       {std::string("/api/v1/keys?db=16"), std::string("/api/v1/keys?db=-1"), std::string("/api/v1/keys?db=x"), std::string("/api/v1/keys?limit=0"),
        std::string("/api/v1/keys?limit=ten"), std::string("/api/v1/keys?cursor=1x"), std::string("/api/v1/keys?cursor="),
        std::string("/api/v1/keys?type=number"), std::string("/api/v1/keys?db=0&db=1"), "/api/v1/keys/" + id + "?db=16", std::string("/api/v1/keys/a"),
        std::string("/api/v1/keys/aw=="), std::string("/api/v1/keys/ax")})
    EXPECT_EQ(all.status(target), 400u) << target;
}

TEST(AdminKeys, AnIdIsOneKeysAlone) {
  EXPECT_EQ(admin::id_of_key(""), "-");
  EXPECT_EQ(admin::key_of_id("-"), "");
  EXPECT_EQ(admin::id_of_key("k"), "aw");
  EXPECT_EQ(admin::key_of_id("aw"), "k");
  // The same byte with other bits left over, which another decoder might take.
  EXPECT_EQ(admin::key_of_id("ax"), std::nullopt);
  EXPECT_EQ(admin::key_of_id(""), std::nullopt);
}

TEST(CommandBrowse, AHeadEndsWithAWholeCharacter) {
  EXPECT_EQ(command::head_of("abc", 3), "abc");
  EXPECT_EQ(command::head_of("abc", 2), "ab");
  EXPECT_EQ(command::head_of("abc", 0), "");
  EXPECT_EQ(command::head_of("a\xc3\xa9", 2), "a");
  EXPECT_EQ(command::head_of("a\xf0\x9f\x98\x80z", 4), "a");
  EXPECT_EQ(command::head_of("a\xf0\x9f\x98\x80z", 5), "a\xf0\x9f\x98\x80");
  // Not UTF-8: cut where asked.
  EXPECT_EQ(command::head_of("\x80\x80\x80\x80\x80\x80", 5), "\x80\x80\x80\x80\x80");
}

}  // namespace
}  // namespace mimir::test
