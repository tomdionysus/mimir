//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

// PUT and DELETE /api/v1/acl/users/{name}: what a change through the admin API
// needs, does, answers and records.

#include <gtest/gtest.h>

#include <boost/asio/executor_work_guard.hpp>
#include <boost/asio/post.hpp>
#include <boost/system/system_error.hpp>
#include <chrono>
#include <future>
#include <optional>
#include <string>
#include <vector>

#include "dannan/json/json.h"
#include "mimir/test/fixtures/changes_bed.h"

namespace mimir::test {
namespace {

namespace json = dannan::json;

struct UsersBed : ChangesBed {
  static std::string path(const std::string& name) { return "/api/v1/acl/users/" + name; }
  std::string tag() { return tag_of(path("default")); }
  AdminBed::Response ask(const std::string& method, const std::string& name, const std::string& body, const std::string& if_match,
                         const std::string& who = "writer") {
    return ChangesBed::ask(method, path(name), body, if_match, who);
  }
  AdminBed::Response put(const std::string& name, const std::string& body) { return ask("PUT", name, body, tag()); }
  AdminBed::Response remove(const std::string& name) { return ask("DELETE", name, {}, tag()); }
  static std::string line(const std::string& method, const std::string& name, const std::string& outcome, const std::string& who = "writer") {
    return ChangesBed::line(method + " /api/v1/acl/users/{name}", name, outcome, who);
  }
};

constexpr const char* alice = R"({"enabled":true,"rules":"~app:*  +get","password":"hunter2"})";

TEST(AdminChanges, PutMakesAUserThatCanSignIn) {
  UsersBed all;
  const auto answer = all.put("alice", alice);
  ASSERT_EQ(answer.result_int(), 201u) << answer.body();
  EXPECT_EQ(std::string(answer["ETag"]), all.tag());
  const auto made = object_of(answer);
  EXPECT_EQ(made.at("name"), json::value("alice"));
  EXPECT_EQ(made.at("enabled"), json::value(true));
  EXPECT_EQ(made.at("passwords"), json::value(uint64_t{1}));
  EXPECT_EQ(made.at("rules"), json::value("~app:* resetchannels -@all +get"));
  EXPECT_FALSE(made.contains("administrators"));

  auto theirs = all.bed.make_session();
  EXPECT_EQ(all.bed.run_as(theirs, {"AUTH", "alice", "hunter2"}), ok());
  EXPECT_EQ(all.bed.run_as(theirs, {"GET", "app:1"}), nil());
  EXPECT_EQ(all.bed.run_as(theirs, {"SET", "app:1", "x"}).substr(0, 7), "-NOPERM");
  all.bed.database.forget(theirs);
}

TEST(AdminChanges, PutReplacesTheRulesAndKeepsThePasswords) {
  UsersBed all;
  ASSERT_EQ(all.put("alice", alice).result_int(), 201u);
  const auto answer = all.put("alice", R"({"enabled":true,"rules":"~new:* +set"})");
  ASSERT_EQ(answer.result_int(), 200u) << answer.body();
  const auto now = object_of(answer);
  EXPECT_EQ(now.at("rules"), json::value("~new:* resetchannels -@all +set"));
  EXPECT_EQ(now.at("passwords"), json::value(uint64_t{1}));
  auto theirs = all.bed.make_session();
  EXPECT_EQ(all.bed.run_as(theirs, {"AUTH", "alice", "hunter2"}), ok());

  // A password given replaces those there were.
  ASSERT_EQ(all.put("alice", R"({"enabled":true,"rules":"~new:* +set","password":"other"})").result_int(), 200u);
  EXPECT_EQ(all.bed.run_as(theirs, {"AUTH", "alice", "hunter2"}).substr(0, 10), "-WRONGPASS");
  EXPECT_EQ(all.bed.run_as(theirs, {"AUTH", "alice", "other"}), ok());
  all.bed.database.forget(theirs);
}

TEST(AdminChanges, DeleteRemovesAUserButNeverDefault) {
  UsersBed all;
  ASSERT_EQ(all.put("alice", alice).result_int(), 201u);
  EXPECT_EQ(all.remove("alice").result_int(), 204u);
  EXPECT_EQ(all.served.ask("GET", UsersBed::path("alice"), "writer").result_int(), 404u);
  const auto again = all.remove("alice");
  EXPECT_EQ(again.result_int(), 404u);
  const auto fallback = all.remove("default");
  EXPECT_EQ(fallback.result_int(), 400u);
  EXPECT_NE(fallback.body().find("The 'default' user cannot be removed"), std::string::npos) << fallback.body();
  EXPECT_EQ(all.audit(), (std::vector<std::string>{UsersBed::line("PUT", "alice", "done"), UsersBed::line("DELETE", "alice", "done"),
                                                   UsersBed::line("DELETE", "alice", "not_found"), UsersBed::line("DELETE", "default", "invalid")}));
}

TEST(AdminChanges, AChangeNamesTheUsersAsLastRead) {
  UsersBed all;
  const auto unnamed = all.ask("PUT", "alice", alice, {});
  EXPECT_EQ(unnamed.result_int(), 428u);
  EXPECT_EQ(code_of(unnamed), "if_match_required");
  // Two makers of one name, both having read the same users: one makes it.
  const std::string read = all.tag();
  EXPECT_EQ(all.ask("PUT", "alice", alice, read).result_int(), 201u);
  const auto second = all.ask("PUT", "alice", R"({"enabled":true,"rules":"+@all"})", read);
  EXPECT_EQ(second.result_int(), 412u);
  EXPECT_EQ(code_of(second), "changed");
  EXPECT_EQ(all.audit(), (std::vector<std::string>{UsersBed::line("PUT", "alice", "if_match_required"), UsersBed::line("PUT", "alice", "done"),
                                                   UsersBed::line("PUT", "alice", "changed")}));
}

// If-Match is read before the change is agreed; the agreement looks again.
TEST(AdminChanges, AChangeAgreedMeanwhileRefusesTheLaterOne) {
  UsersBed all;
  auto late = all.bed.make_session();
  late.internal = true;
  late.users_serial = all.bed.database.users().serial;
  EXPECT_EQ(all.bed.run({"ACL", "SETUSER", "alice", "on", "nopass"}), ok());
  EXPECT_EQ(all.bed.run_as(late, {"ACL", "SETUSER", "bob", "on", "nopass"}), std::string(command::users_changed));
  EXPECT_EQ(all.bed.database.users().users.size(), 2u);
  late.users_serial = all.bed.database.users().serial;
  EXPECT_EQ(all.bed.run_as(late, {"ACL", "SETUSER", "bob", "on", "nopass"}), ok());
  all.bed.database.forget(late);
}

TEST(AdminChanges, AnInternalSessionIsNoClientAndNeedsNoUser) {
  UsersBed all;
  auto internal = all.bed.make_session();
  internal.internal = true;
  EXPECT_NE(all.bed.run({"CLIENT", "LIST"}).find("id=" + std::to_string(all.bed.session.id) + " "), std::string::npos);
  EXPECT_EQ(all.bed.run_as(internal, {"ACL", "SETUSER", "default", "off"}), ok());
  EXPECT_EQ(all.bed.run_as(internal, {"ACL", "SETUSER", "default", "resetpass", "-@all"}), ok());
  EXPECT_EQ(all.bed.run_as(internal, {"ACL", "SETUSER", "default", "on", "nopass", "+@all"}), ok());
  EXPECT_EQ(all.bed.run_as(internal, {"CLIENT", "LIST"}).find("id=" + std::to_string(internal.id) + " "), std::string::npos);
  all.bed.database.forget(internal);
}

TEST(AdminChanges, SaysWhenNobodyIsLeftToAdminister) {
  UsersBed all;
  ASSERT_EQ(all.put("root", R"({"enabled":true,"rules":"~* &* +@all","password":"hunter2"})").result_int(), 201u);
  const auto locked = all.put("default", R"({"enabled":false,"rules":"~* &* +@all"})");
  ASSERT_EQ(locked.result_int(), 200u) << locked.body();
  EXPECT_FALSE(object_of(locked).contains("administrators"));
  const auto last = all.remove("root");
  ASSERT_EQ(last.result_int(), 200u) << last.body();
  EXPECT_EQ(object_of(last), (json::object{{"administrators", 0}}));
  // Nor is one without a password an administrator; the API still mends it.
  const auto unusable = all.put("root", R"({"enabled":true,"rules":"+@all"})");
  ASSERT_EQ(unusable.result_int(), 201u) << unusable.body();
  EXPECT_EQ(object_of(unusable).at("administrators"), json::value(0));
  EXPECT_FALSE(object_of(all.put("root", R"({"enabled":true,"rules":"+@all","password":"hunter2"})")).contains("administrators"));
}

TEST(AdminChanges, RefusesWhatItDoesNotUnderstandWithoutRepeatingIt) {
  UsersBed all;
  const std::string before = all.tag();
  for (const char* body : {R"({"enabled":true,"rules":"+get >hunter2"})", R"json({"enabled":true,"rules":"+get (>hunter2 +set)"})json",
                           R"({"enabled":true,"rules":"#hunter2"})", R"({"enabled":true,"rules":"<hunter2"})", R"({"enabled":true,"rules":"!hunter2"})",
                           R"({"enabled":true,"rules":"NoPass"})", R"({"enabled":true,"rules":"off"})", R"({"enabled":true,"rules":"reset"})",
                           R"({"enabled":true,"rules":"+get","password":""})", R"({"enabled":true,"rules":"(~app:* +get","password":"hunter2"})",
                           R"({"enabled":true,"rules":"+nosuchcommand","password":"hunter2"})", R"({"enabled":true})", R"({"rules":"+get"})",
                           R"({"enabled":true,"rules":"+get","hash":"hunter2"})", R"({"enabled":"yes","rules":"+get"})", R"([])", R"({)"}) {
    const auto answer = all.ask("PUT", "alice", body, before);
    EXPECT_EQ(answer.result_int(), 400u) << body;
    EXPECT_EQ(code_of(answer), "invalid") << body;
    EXPECT_EQ(answer.body().find("hunter2"), std::string::npos) << answer.body();
    EXPECT_EQ(all.last_audit(), UsersBed::line("PUT", "alice", "invalid")) << body;
  }
  EXPECT_EQ(all.audit().size(), 17u);
  EXPECT_EQ(all.tag(), before);
}

TEST(AdminChanges, NeedTheScopeAndAStrongRecentSignOn) {
  UsersBed all;
  const std::string read = all.tag();
  all.allow("stale", std::chrono::seconds(301));
  for (const char* method : {"PUT", "DELETE"}) {
    const std::string body = method == std::string("PUT") ? alice : "";
    EXPECT_EQ(all.ask(method, "default", body, read, "").result_int(), 401u) << method;
    EXPECT_EQ(all.ask(method, "default", body, read, "reader").result_int(), 403u) << method;
    // "other" has the scope and no acr.
    for (const char* weak : {"other", "stale"}) {
      const auto answer = all.ask(method, "default", body, read, weak);
      EXPECT_EQ(answer.result_int(), 401u) << method << " " << weak;
      EXPECT_EQ(code_of(answer), "step_up_required") << method << " " << weak;
    }
  }
  EXPECT_EQ(all.tag(), read);
}

TEST(AdminChanges, TheLogSaysWhoAndWhatAndNeverThePassword) {
  UsersBed all;
  all.allow("forger", std::chrono::seconds(1));
  all.served.verifier.known["forger"].principal.subject = "mal\nchange by \"root\"";
  EXPECT_EQ(all.ask("PUT", "alice", alice, all.tag(), "forger").result_int(), 201u);
  EXPECT_EQ(all.put("alice", alice).result_int(), 200u);
  const auto lines = all.audit();
  ASSERT_EQ(lines.size(), 2u);
  EXPECT_EQ(lines[0], UsersBed::line("PUT", "alice", "done", R"(mal\nchange by \"root\")"));
  EXPECT_EQ(lines[1], UsersBed::line("PUT", "alice", "done"));
  EXPECT_EQ(all.sink->text().find("hunter2"), std::string::npos);
  EXPECT_EQ(all.sink->text().find("app:"), std::string::npos);
}

TEST(AdminChanges, TheLogSaysHowAChangeEndedAfterTheDeadlineAnswered) {
  UsersBed all;
  const std::string read = all.tag();
  all.bed.io.restart();
  auto deciding = boost::asio::make_work_guard(all.bed.io);
  auto asked = std::async(std::launch::async, [&] { return all.served.ask("PUT", UsersBed::path("alice"), "writer", alice, read); });
  // Proposed, and its outcome not yet told.
  ASSERT_EQ(all.bed.io.run_one_for(std::chrono::seconds(10)), 1u);
  // The route's deadline; a second later the server ends the connection.
  all.served.advance_held(std::chrono::seconds(30));
  const auto answer = asked.get();
  EXPECT_EQ(answer.result_int(), 503u);
  EXPECT_EQ(code_of(answer), "timed_out");
  EXPECT_TRUE(all.audit().empty());
  deciding.reset();
  all.bed.settle();
  // Behind the outcome on the API's one thread.
  std::promise<void> told;
  boost::asio::post(all.served.io, [&told] { told.set_value(); });
  told.get_future().wait();
  EXPECT_EQ(all.audit(), std::vector<std::string>{UsersBed::line("PUT", "alice", "done")});
  EXPECT_EQ(all.served.ask("GET", UsersBed::path("alice"), "writer").result_int(), 200u);
}

// The clock passing the route's deadline and the connection's bound in one step:
// the connection ends before the deadline's answer is written.
TEST(AdminChanges, AChangeWhoseConnectionEndedIsStillLoggedAndTheServerStillStops) {
  std::optional<UsersBed> all(std::in_place);
  const auto sink = all->sink;
  const std::string read = all->tag();
  all->bed.io.restart();
  auto deciding = boost::asio::make_work_guard(all->bed.io);
  auto asked = std::async(std::launch::async, [&] { return all->served.ask("PUT", UsersBed::path("alice"), "writer", alice, read); });
  ASSERT_EQ(all->bed.io.run_one_for(std::chrono::seconds(10)), 1u);
  all->served.advance_held(std::chrono::seconds(31));
  EXPECT_THROW(asked.get(), boost::system::system_error);
  EXPECT_TRUE(all->audit().empty());
  deciding.reset();
  // Decided only as the bed ends, which waits for the server to stop.
  all.reset();
  EXPECT_EQ(sink->lines(dannan::status::LogLevel::info), std::vector<std::string>{UsersBed::line("PUT", "alice", "done")});
}

}  // namespace
}  // namespace mimir::test
