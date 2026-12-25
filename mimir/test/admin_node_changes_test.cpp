//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

// PATCH /api/v1/config/{name}, POST /api/v1/clients/{id}/kill and the two
// logs' resets: what each needs, does, answers and records.

#include <gtest/gtest.h>

#include <atomic>
#include <string>
#include <vector>

#include "dannan/json/json.h"
#include "mimir/test/fixtures/changes_bed.h"

namespace mimir::test {
namespace {

namespace json = dannan::json;

struct NodeBed : ChangesBed {
  static std::string path(const std::string& name) { return "/api/v1/config/" + name; }
  AdminBed::Response patch(const std::string& name, const std::string& body, const std::string& if_match) { return ask("PATCH", path(name), body, if_match); }
  AdminBed::Response set(const std::string& name, const std::string& value) {
    return patch(name, json_text(json::object{{"value", value}}), tag_of(path(name)));
  }
  static std::string patched(const std::string& name, const std::string& outcome) { return line("PATCH /api/v1/config/{name}", name, outcome); }
  std::string value(const std::string& name) { return bed.run({"CONFIG", "GET", name}); }
};

std::string shown(const std::string& name, const std::string& value) { return array({bulk(name), bulk(value)}); }

TEST(AdminNodeChanges, PatchChangesASettingAndSaysHowFarItReaches) {
  NodeBed all;
  const auto before = object_of(all.served.ask("GET", NodeBed::path("slowlog-max-len"), "writer"));
  EXPECT_EQ(before, (json::object{{"name", "slowlog-max-len"}, {"value", "128"}, {"reach", "node"}, {"secret", false}}));
  const auto here = all.set("slowlog-max-len", "64");
  ASSERT_EQ(here.result_int(), 200u) << here.body();
  EXPECT_EQ(object_of(here), (json::object{{"name", "slowlog-max-len"}, {"value", "64"}, {"reach", "node"}, {"secret", false}}));
  EXPECT_EQ(std::string(here["ETag"]), all.tag_of(NodeBed::path("slowlog-max-len")));
  EXPECT_EQ(all.value("slowlog-max-len"), shown("slowlog-max-len", "64"));

  const auto everywhere = all.set("hash-max-listpack-value", "1kb");
  ASSERT_EQ(everywhere.result_int(), 200u) << everywhere.body();
  // As CONFIG GET answers it, not as it was written.
  EXPECT_EQ(object_of(everywhere), (json::object{{"name", "hash-max-listpack-value"}, {"value", "1024"}, {"reach", "cluster"}, {"secret", false}}));
  EXPECT_EQ(all.value("hash-max-listpack-value"), shown("hash-max-listpack-value", "1024"));
  EXPECT_EQ(all.audit(), (std::vector<std::string>{NodeBed::patched("slowlog-max-len", "done"), NodeBed::patched("hash-max-listpack-value", "done")}));
}

// CONFIG GET leaves n out beside A, and the agreed settings keep it.
TEST(AdminNodeChanges, ASettingShownOtherwiseThanItIsKeptCanBeChangedAgain) {
  NodeBed all;
  ASSERT_EQ(all.set("notify-keyspace-events", "nAKE").result_int(), 200u);
  EXPECT_EQ(all.value("notify-keyspace-events"), shown("notify-keyspace-events", "AKE"));
  const auto off = all.set("notify-keyspace-events", "");
  ASSERT_EQ(off.result_int(), 200u) << off.body();
  EXPECT_EQ(object_of(off).at("value"), json::value(""));
  EXPECT_EQ(all.set("notify-keyspace-events", "Kg").result_int(), 200u);
}

TEST(AdminNodeChanges, PatchNamesTheSettingAsLastRead) {
  NodeBed all;
  for (const std::string name : {"slowlog-max-len", "hash-max-listpack-entries"}) {
    const auto unnamed = all.patch(name, R"({"value":"64"})", {});
    EXPECT_EQ(unnamed.result_int(), 428u) << name;
    EXPECT_EQ(code_of(unnamed), "if_match_required") << name;
    const std::string read = all.tag_of(NodeBed::path(name));
    EXPECT_EQ(all.patch(name, R"({"value":"64"})", read).result_int(), 200u) << name;
    const auto second = all.patch(name, R"({"value":"32"})", read);
    EXPECT_EQ(second.result_int(), 412u) << name;
    EXPECT_EQ(code_of(second), "changed") << name;
    EXPECT_EQ(all.value(name), shown(name, "64"));
  }
}

// If-Match is read before the change is made; the change looks again.
TEST(AdminNodeChanges, ASettingChangedMeanwhileRefusesTheLaterChange) {
  NodeBed all;
  for (const std::string name : {"slowlog-max-len", "hash-max-listpack-entries"}) {
    auto late = all.bed.make_session();
    late.internal = true;
    late.setting_was = std::string(name == "slowlog-max-len" ? "128" : "512");
    ASSERT_EQ(all.value(name), shown(name, *late.setting_was));
    EXPECT_EQ(all.bed.run({"CONFIG", "SET", name, "64"}), ok());
    EXPECT_EQ(all.bed.run_as(late, {"CONFIG", "SET", name, "32"}), error(command::setting_changed)) << name;
    EXPECT_EQ(all.value(name), shown(name, "64"));
    late.setting_was = "64";
    EXPECT_EQ(all.bed.run_as(late, {"CONFIG", "SET", name, "32"}), ok()) << name;
    all.bed.database.forget(late);
  }
}

TEST(AdminNodeChanges, PatchRefusesWhatConfigSetRefuses) {
  NodeBed all;
  const std::string length = all.tag_of(NodeBed::path("slowlog-max-len"));
  for (const char* body : {R"({"value":"many"})", R"({"value":"-1"})", R"({"value":64})", R"({})", R"({"value":"64","reach":"cluster"})", R"({)"}) {
    const auto answer = all.patch("slowlog-max-len", body, length);
    EXPECT_EQ(answer.result_int(), 400u) << body;
    EXPECT_EQ(code_of(answer), "invalid") << body;
  }
  EXPECT_EQ(all.tag_of(NodeBed::path("slowlog-max-len")), length);
  const auto fixed = all.set("databases", "4");
  EXPECT_EQ(fixed.result_int(), 400u);
  EXPECT_NE(fixed.body().find("can't set immutable config"), std::string::npos) << fixed.body();
  EXPECT_EQ(all.patch("nosuchsetting", R"({"value":"1"})", length).result_int(), 404u);
  EXPECT_EQ(all.served.ask("GET", NodeBed::path("nosuchsetting"), "writer").result_int(), 404u);
  EXPECT_EQ(all.audit().size(), 8u);
  EXPECT_EQ(all.last_audit(), NodeBed::patched("nosuchsetting", "not_found"));
}

TEST(AdminNodeChanges, KillClosesOneConnection) {
  NodeBed all;
  std::atomic<int> killed{0};
  std::atomic<int> spared{0};
  all.bed.session.kill = [&spared] { ++spared; };
  auto theirs = all.bed.make_session();
  theirs.kill = [&killed] { ++killed; };
  EXPECT_EQ(all.bed.run({"PING"}), "+PONG\r\n");
  EXPECT_EQ(all.bed.run_as(theirs, {"PING"}), "+PONG\r\n");
  const std::string id = std::to_string(theirs.id);
  EXPECT_EQ(all.ask("POST", "/api/v1/clients/" + id + "/kill").result_int(), 204u);
  EXPECT_EQ(killed, 1);
  EXPECT_EQ(spared, 0);
  all.bed.database.forget(theirs);
  EXPECT_EQ(all.ask("POST", "/api/v1/clients/" + id + "/kill").result_int(), 404u);
  EXPECT_EQ(all.ask("POST", "/api/v1/clients/0/kill").result_int(), 400u);
  EXPECT_EQ(all.ask("POST", "/api/v1/clients/x/kill").result_int(), 400u);
  const std::string route = "POST /api/v1/clients/{id}/kill";
  EXPECT_EQ(all.audit(), (std::vector<std::string>{NodeBed::line(route, id, "done"), NodeBed::line(route, id, "not_found"),
                                                   NodeBed::line(route, "0", "invalid"), NodeBed::line(route, "x", "invalid")}));
}

TEST(AdminNodeChanges, ResetsEmptyTheLogs) {
  NodeBed all;
  EXPECT_EQ(all.bed.run({"CONFIG", "SET", "slowlog-log-slower-than", "0"}), ok());
  EXPECT_EQ(all.bed.run({"PING"}), "+PONG\r\n");
  EXPECT_EQ(all.bed.run({"CONFIG", "SET", "slowlog-log-slower-than", "-1"}), ok());
  EXPECT_NE(all.bed.run({"SLOWLOG", "LEN"}), integer(0));
  EXPECT_EQ(all.ask("POST", "/api/v1/slowlog/reset").result_int(), 204u);
  EXPECT_EQ(all.bed.run({"SLOWLOG", "LEN"}), integer(0));

  EXPECT_EQ(all.bed.run({"AUTH", "nobody", "wrong"}).substr(0, 10), "-WRONGPASS");
  EXPECT_NE(all.bed.run({"ACL", "LOG"}), array({}));
  EXPECT_EQ(all.ask("POST", "/api/v1/acl/log/reset").result_int(), 204u);
  EXPECT_EQ(all.bed.run({"ACL", "LOG"}), array({}));
  EXPECT_EQ(all.audit(), (std::vector<std::string>{NodeBed::line("POST /api/v1/slowlog/reset", "slowlog", "done"),
                                                   NodeBed::line("POST /api/v1/acl/log/reset", "acl log", "done")}));
}

TEST(AdminNodeChanges, NeedTheirScopesAndPatchAndKillAStrongRecentSignOn) {
  NodeBed all;
  all.allow("stale", std::chrono::seconds(301));
  const std::string read = all.tag_of(NodeBed::path("slowlog-max-len"));
  struct Case {
    std::string method, target, body;
    bool stepped;
  };
  for (const auto& each : {Case{"PATCH", NodeBed::path("slowlog-max-len"), R"({"value":"64"})", true}, Case{"POST", "/api/v1/clients/999/kill", "", true},
                           Case{"POST", "/api/v1/slowlog/reset", "", false}, Case{"POST", "/api/v1/acl/log/reset", "", false}}) {
    EXPECT_EQ(all.ask(each.method, each.target, each.body, read, "").result_int(), 401u) << each.target;
    EXPECT_EQ(all.ask(each.method, each.target, each.body, read, "reader").result_int(), 403u) << each.target;
    // "other" has the scope and no acr.
    for (const char* weak : {"other", "stale"}) {
      const auto answer = all.ask(each.method, each.target, each.body, read, weak);
      EXPECT_EQ(answer.result_int(), each.stepped ? 401u : 204u) << each.target << " " << weak;
      if (each.stepped) {
        EXPECT_EQ(code_of(answer), "step_up_required") << each.target << " " << weak;
      }
    }
  }
  EXPECT_EQ(all.tag_of(NodeBed::path("slowlog-max-len")), read);
}

}  // namespace
}  // namespace mimir::test
