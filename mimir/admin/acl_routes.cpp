//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

#include "mimir/admin/acl_routes.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "mimir/admin/changes.h"
#include "mimir/admin/values.h"
#include "mimir/command/args.h"
#include "mimir/command/database.h"

namespace mimir::admin {

namespace {

namespace json = dannan::json;
using command::Acl;
using command::UserInfo;
using dannan::admin::FieldKind;
using dannan::admin::FieldValue;
using dannan::admin::ListField;
using dannan::admin::ListSpec;

json::value user_json(const UserInfo& u) {
  return json::object{{"name", text(u.name)},  {"enabled", u.enabled}, {"nopass", u.nopass}, {"passwords", u.passwords}, {"skip_sanitize", u.skip_sanitize},
                      {"rules", text(u.rules)}};
}

ListSpec<UserInfo> users_spec() {
  using Field = ListSpec<UserInfo>::Field;
  return ListSpec<UserInfo>(
      {
          Field{ListField("name", FieldKind::string, {}, true), [](const UserInfo& u) { return FieldValue(text(u.name)); }},
          Field{ListField("enabled", FieldKind::boolean), [](const UserInfo& u) { return FieldValue(u.enabled); }},
          Field{ListField("nopass", FieldKind::boolean), [](const UserInfo& u) { return FieldValue(u.nopass); }},
          Field{ListField("passwords", FieldKind::number), [](const UserInfo& u) { return FieldValue(u.passwords); }},
      },
      [](const UserInfo& u) { return text(u.name); }, user_json, "name");
}

// A command refused, or an AUTH, is the server's own word; a key or a channel
// is a user's.
bool users_data(const Acl::LogEntry& e) { return e.reason != "command" && e.reason != "auth"; }

// ACL LOG's entries, each with its key or channel only when `data` says so.
ListSpec<Acl::LogEntry> log_spec(bool data) {
  using Entry = Acl::LogEntry;
  using Field = ListSpec<Entry>::Field;
  return ListSpec<Entry>(
      {
          Field{ListField("id", FieldKind::number), [](const Entry& e) { return FieldValue(e.id); }},
          Field{ListField("reason", FieldKind::enumeration, {"command", "key", "channel", "auth"}), [](const Entry& e) { return FieldValue(e.reason); }},
          Field{ListField("context", FieldKind::string), [](const Entry& e) { return FieldValue(e.context); }},
          Field{ListField("user", FieldKind::string, {}, true), [](const Entry& e) { return FieldValue(text(e.username)); }},
          Field{ListField("count", FieldKind::number), [](const Entry& e) { return FieldValue(e.count); }},
          Field{ListField("address", FieldKind::string, {}, true), [](const Entry& e) { return FieldValue(e.address); }},
          Field{ListField("created_unix_ms", FieldKind::time), [](const Entry& e) { return FieldValue(static_cast<int64_t>(e.created_ms)); }},
          Field{ListField("updated_unix_ms", FieldKind::time), [](const Entry& e) { return FieldValue(static_cast<int64_t>(e.updated_ms)); }},
      },
      [](const Entry& e) { return std::to_string(e.id); },
      [data](const Entry& e) {
        json::object out{{"id", e.id},
                         {"reason", e.reason},
                         {"context", e.context},
                         {"user", text(e.username)},
                         {"count", e.count},
                         {"address", e.address},
                         {"created_unix_ms", static_cast<int64_t>(e.created_ms)},
                         {"updated_unix_ms", static_cast<int64_t>(e.updated_ms)}};
        if (data || !users_data(e)) out["object"] = text(e.object);
        return json::value(std::move(out));
      },
      "-updated_unix_ms");
}

// How many changes to the users have committed, the same on every node and no
// digest of what they are: a tag made from the users would let whoever may
// read it try passwords against it. A change to any user changes it.
std::string users_tag(uint64_t serial) { return "\"" + std::to_string(serial) + "\""; }

dannan::http::Headers etag(uint64_t serial) {
  dannan::http::Headers headers;
  headers.set(boost::beast::http::field::etag, users_tag(serial));
  return headers;
}

constexpr const char* one_user = "/api/v1/acl/users/{name}";

std::vector<UserInfo>::const_iterator named(const command::UsersInfo& now, const std::string& name) {
  return std::find_if(now.users.begin(), now.users.end(), [&name](const UserInfo& u) { return u.name == name; });
}

bool administered(const command::UsersInfo& now) {
  return std::any_of(now.users.begin(), now.users.end(), [](const UserInfo& u) { return u.administers; });
}

std::vector<std::string> words_of(std::string_view rules) {
  std::vector<std::string> words(1);
  for (const char c : rules) {
    if (!std::isspace(static_cast<unsigned char>(c)))
      words.back() += c;
    else if (!words.back().empty())
      words.emplace_back();
  }
  if (words.back().empty()) words.pop_back();
  return words;
}

// A rule that is a password, its hash or a flag, which have fields of their
// own: this one is shown to whoever may read it.
bool misplaced(std::string_view word) {
  while (!word.empty() && word.front() == '(') word.remove_prefix(1);
  if (word.empty()) return false;
  if (std::string_view("><#!").find(word.front()) != std::string_view::npos) return true;
  for (const char* flag : {"on", "off", "nopass", "resetpass", "reset", "skip-sanitize-payload", "sanitize-payload"})
    if (command::iequals(word, flag)) return true;
  return false;
}

void put_user(command::Database& database, const Changes& changes, const std::shared_ptr<dannan::admin::Call>& call) {
  const std::string name = call->exchange()->parameters().at("name");
  Change change{std::string("PUT ") + one_user, name, {}, {}, {}};
  const auto now = database.users();
  if (!changes.matches(*call, change, users_tag(now.serial))) return;
  change.users_serial = now.serial;
  const bool made = named(now, name) == now.users.end();
  call->read_json({{"enabled", json::kind::bool_, true}, {"rules", json::kind::string, true}, {"password", json::kind::string}},
                  [&database, &changes, call, change, name, made](std::optional<json::object> body) mutable {
                    if (!body) {
                      changes.refused(*call, change, dannan::admin::Code::invalid().name);
                      return;
                    }
                    const auto rules = words_of(std::string_view(body->at("rules").as_string()));
                    if (std::any_of(rules.begin(), rules.end(), misplaced)) {
                      changes.refuse(*call, change, dannan::admin::Code::invalid(),
                                     "rules takes keys, channels and commands: a password goes in password, and on or off in enabled");
                      return;
                    }
                    change.args = {"ACL",           "SETUSER",        name,    "resetkeys",
                                   "resetchannels", "clearselectors", "-@all", body->at("enabled").as_bool() ? "on" : "off"};
                    if (const auto* password = body->if_contains("password")) {
                      if (password->as_string().empty()) {
                        changes.refuse(*call, change, dannan::admin::Code::invalid(), "password is empty");
                        return;
                      }
                      change.args.push_back("resetpass");
                      change.args.push_back(">" + std::string(password->as_string()));
                    }
                    // Last: a parenthesis left open takes in whatever follows it, and
                    // the refusal repeats it.
                    change.args.insert(change.args.end(), rules.begin(), rules.end());
                    changes.run(call, std::move(change), [&database, call, name, made](const std::string&) {
                      const auto after = database.users();
                      const auto found = named(after, name);
                      if (found == after.users.end()) {
                        // Removed again since.
                        call->respond_empty(dannan::http::Status::no_content);
                        return;
                      }
                      auto answer = user_json(*found);
                      if (!administered(after)) answer.as_object()["administrators"] = 0;
                      call->respond(made ? dannan::http::Status::created : dannan::http::Status::ok, answer, etag(after.serial));
                    });
                  });
}

void delete_user(command::Database& database, const Changes& changes, const std::shared_ptr<dannan::admin::Call>& call) {
  const std::string name = call->exchange()->parameters().at("name");
  const Change what{std::string("DELETE ") + one_user, name, {"ACL", "DELUSER", name}, {}, {}};
  const auto now = database.users();
  if (named(now, name) == now.users.end()) {
    changes.refuse(*call, what, dannan::admin::Code::not_found(), "there is no user of that name");
    return;
  }
  if (!changes.matches(*call, what, users_tag(now.serial))) return;
  Change change = what;
  change.users_serial = now.serial;
  changes.run(call, std::move(change), [&database, call](const std::string&) {
    if (administered(database.users()))
      call->respond_empty(dannan::http::Status::no_content);
    else
      call->respond(dannan::http::Status::ok, json::object{{"administrators", 0}});
  });
}

}  // namespace

AclRoutes::AclRoutes(dannan::admin::Api& api, command::Database& database, const Changes& changes)
    : _users_spec(users_spec()),
      _log_spec(log_spec(false)),
      _log_data_spec(log_spec(true)),
      _users(_users_spec, [&database] { return database.users().users; }),
      _log(_log_spec, [&database] { return database.refusals(); }) {
  dannan::admin::add_list(api, "/api/v1/acl/users", "mimir:read", _users_spec, _users,
                          about("The cluster's users and their rules, as ACL LIST gives them, without a password or its hash"));
  api.add(
      dannan::http::Verb::get, one_user, "mimir:read",
      [&database](std::shared_ptr<dannan::admin::Call> call) {
        const auto now = database.users();
        const std::string& name = call->exchange()->parameters().at("name");
        const auto found = named(now, name);
        if (found == now.users.end()) {
          call->refuse(dannan::admin::Code::not_found(), "there is no user of that name");
          return;
        }
        call->respond(dannan::http::Status::ok, user_json(*found), etag(now.serial));
      },
      about("One user, with the ETag a change to it must name"));
  api.add(
      dannan::http::Verb::put, one_user, "mimir:acl.write",
      [&database, &changes](std::shared_ptr<dannan::admin::Call> call) { put_user(database, changes, call); },
      changes.stepped("Makes a user, or replaces its rules, on every node; its passwords are kept unless one is given. If-Match names any user's ETag"));
  api.add(
      dannan::http::Verb::delete_, one_user, "mimir:acl.write",
      [&database, &changes](std::shared_ptr<dannan::admin::Call> call) { delete_user(database, changes, call); },
      changes.stepped("Removes a user on every node and closes its connections; default cannot be removed"));
  auto log = about("This node's refusals, as ACL LOG gives them; the key or channel refused only with mimir:data.read");
  log.list = _log_spec.schema();
  api.add(
      dannan::http::Verb::get, "/api/v1/acl/log", "mimir:read",
      [this](std::shared_ptr<dannan::admin::Call> call) {
        const auto& spec = holds(call->principal(), "mimir:data.read") ? _log_data_spec : _log_spec;
        dannan::admin::page(call, spec, _log);
      },
      std::move(log));
}

}  // namespace mimir::admin
