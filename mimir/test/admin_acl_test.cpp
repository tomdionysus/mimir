//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

// GET /api/v1/acl/users, /api/v1/acl/users/{name} and /api/v1/acl/log: who may
// do what, and who was refused, never with a password or its hash.

#include <gtest/gtest.h>

#include <chrono>
#include <optional>
#include <string>
#include <vector>

#include "dannan/json/json.h"
#include "mimir/admin/acl_routes.h"
#include "mimir/admin/changes.h"
#include "mimir/test/fixtures/admin_bed.h"
#include "mimir/test/fixtures/bed.h"

namespace mimir::test {
namespace {

namespace json = dannan::json;

// SHA-256 of "hunter2", as ACL LIST shows it.
constexpr const char* hunter2_hash = "f52fbd32b2b3b86ff88ef6c490628285f482af15ddcb29541f94bcf526a3f6c7";

struct AclBed {
  // Passwords are taken without TLS, as these sessions have none.
  static command::DatabaseSettings settings() {
    command::DatabaseSettings made;
    made.auth_plaintext = true;
    return made;
  }
  Bed bed{settings()};
  admin::Changes changes{bed.database, AdminBed::quiet("admin"), {}, std::chrono::seconds(300)};
  std::optional<admin::AclRoutes> routes;
  AdminBed served{[this](dannan::admin::Api& api) { routes.emplace(api, bed.database, changes); }};

  json::object get(const std::string& target, const std::string& who = "reader") {
    const auto answer = served.ask("GET", target, who);
    EXPECT_EQ(answer.result_int(), 200u) << answer.body();
    const auto parsed = json::parse(answer.body());
    if (!parsed || !parsed->is_object()) {
      ADD_FAILURE() << answer.body();
      return {};
    }
    return parsed->as_object();
  }
  json::array items(const std::string& target, const std::string& who = "reader") {
    const auto page = get(target, who);
    if (!page.contains("items")) {
      ADD_FAILURE() << json_text(page);
      return {};
    }
    return page.at("items").as_array();
  }
  std::string tag(const std::string& name) { return std::string(served.ask("GET", "/api/v1/acl/users/" + name, "reader")["ETag"]); }
};

TEST(AdminAcl, UsersWithoutTheirPasswords) {
  AclBed all;
  EXPECT_EQ(all.bed.run({"ACL", "SETUSER", "alice", "on", ">hunter2", "~app:*", "&news", "+get", "(~other +set)"}), ok());
  const auto users = all.items("/api/v1/acl/users");
  ASSERT_EQ(users.size(), 2u);
  const auto& alice = users[0].as_object();
  EXPECT_EQ(alice.at("name"), json::value("alice"));
  EXPECT_EQ(alice.at("enabled"), json::value(true));
  EXPECT_EQ(alice.at("nopass"), json::value(false));
  EXPECT_EQ(alice.at("passwords"), json::value(uint64_t{1}));
  EXPECT_EQ(alice.at("rules"), json::value("~app:* resetchannels &news -@all +get (~other resetchannels -@all +set)"));
  const auto& fallback = users[1].as_object();
  EXPECT_EQ(fallback.at("name"), json::value("default"));
  EXPECT_EQ(fallback.at("nopass"), json::value(true));
  EXPECT_EQ(fallback.at("rules"), json::value("~* &* +@all"));

  EXPECT_EQ(all.get("/api/v1/acl/users/alice"), alice);
  // Neither the password nor its hash, in the list, the one or its headers;
  // the command that may show the hash does, so the search is a true one.
  EXPECT_NE(all.bed.run({"ACL", "LIST"}).find(hunter2_hash), std::string::npos);
  for (const char* path : {"/api/v1/acl/users", "/api/v1/acl/users/alice"}) {
    const auto answer = all.served.ask("GET", path, "reader");
    std::string whole = answer.body();
    for (const auto& field : answer.base()) whole += "\n" + std::string(field.value());
    EXPECT_EQ(whole.find("hunter2"), std::string::npos) << path;
    EXPECT_EQ(whole.find(std::string(hunter2_hash).substr(0, 16)), std::string::npos) << path;
  }
}

TEST(AdminAcl, AUserThereIsNot) {
  AclBed all;
  EXPECT_EQ(all.served.ask("GET", "/api/v1/acl/users/nobody", "reader").result_int(), 404u);
}

TEST(AdminAcl, EveryChangeToTheUsersChangesTheTag) {
  AclBed all;
  const std::string seeded = all.tag("default");
  EXPECT_FALSE(seeded.empty());
  EXPECT_EQ(all.bed.run({"ACL", "SETUSER", "alice", "on", ">hunter2"}), ok());
  const std::string made = all.tag("alice");
  EXPECT_NE(made, seeded);
  // A read changes nothing.
  EXPECT_NE(all.bed.run({"ACL", "LIST"}), "");
  EXPECT_EQ(all.tag("alice"), made);
  // A new password alone is a change, though nothing shown differs.
  const auto before = all.get("/api/v1/acl/users/alice");
  EXPECT_EQ(all.bed.run({"ACL", "SETUSER", "alice", "resetpass", ">other"}), ok());
  EXPECT_EQ(all.get("/api/v1/acl/users/alice"), before);
  EXPECT_NE(all.tag("alice"), made);
}

TEST(AdminAcl, LogTellsWhoWasRefusedAndWhatOnlyWithDataRead) {
  AclBed all;
  all.served.verifier.allow("data", {"mimir:read", "mimir:data.read"});
  EXPECT_EQ(all.bed.run({"ACL", "SETUSER", "alice", "on", ">hunter2", "~app:*", "+get", "+publish"}), ok());
  auto theirs = all.bed.make_session();
  theirs.address = "192.0.2.7:4000";
  EXPECT_EQ(all.bed.run_as(theirs, {"AUTH", "alice", "wrong"}).substr(0, 10), "-WRONGPASS");
  EXPECT_EQ(all.bed.run_as(theirs, {"AUTH", "alice", "hunter2"}), ok());
  for (const std::vector<std::string>& refused :
       std::vector<std::vector<std::string>>{{"GET", "secret-key"}, {"GET", "secret-key"}, {"PUBLISH", "secret-channel", "m"}, {"DEL", "app:1"}})
    EXPECT_EQ(all.bed.run_as(theirs, refused).substr(0, 7), "-NOPERM");

  const auto plain = all.items("/api/v1/acl/log?sort=id");
  ASSERT_EQ(plain.size(), 4u);
  const char* reasons[] = {"auth", "key", "channel", "command"};
  for (size_t i = 0; i < 4; ++i) {
    const auto& entry = plain[i].as_object();
    EXPECT_EQ(entry.at("reason"), json::value(reasons[i]));
    EXPECT_EQ(entry.at("user"), json::value("alice"));
    EXPECT_EQ(entry.at("address"), json::value("192.0.2.7:4000"));
    EXPECT_EQ(entry.at("context"), json::value("toplevel"));
  }
  EXPECT_EQ(plain[1].as_object().at("count"), json::value(uint64_t{2}));
  EXPECT_FALSE(plain[1].as_object().contains("object"));
  EXPECT_FALSE(plain[2].as_object().contains("object"));
  EXPECT_EQ(plain[3].as_object().at("object"), json::value("del"));
  EXPECT_EQ(json_text(plain).find("secret"), std::string::npos);
  EXPECT_EQ(all.served.ask("GET", "/api/v1/acl/log?filter%5Bobject%5D=secret-key", "reader").result_int(), 400u);
  EXPECT_TRUE(all.items("/api/v1/acl/log?q=secret").empty());

  const auto whole = all.items("/api/v1/acl/log?sort=id", "data");
  ASSERT_EQ(whole.size(), 4u);
  EXPECT_EQ(whole[1].as_object().at("object"), json::value("secret-key"));
  EXPECT_EQ(whole[2].as_object().at("object"), json::value("secret-channel"));
  EXPECT_EQ(json_text(whole).find("hunter2"), std::string::npos);
  all.bed.database.forget(theirs);
}

TEST(AdminAcl, NeedTheReadScope) {
  AclBed all;
  for (const char* path : {"/api/v1/acl/users", "/api/v1/acl/users/default", "/api/v1/acl/log"}) {
    EXPECT_EQ(all.served.ask("GET", path).result_int(), 401u) << path;
    EXPECT_EQ(all.served.ask("GET", path, "other").result_int(), 403u) << path;
  }
}

}  // namespace
}  // namespace mimir::test
