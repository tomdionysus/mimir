//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

#include "mimir/admin/acl_routes.h"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "mimir/admin/values.h"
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
  return json::object{{"name", text(u.name)}, {"enabled", u.enabled},   {"nopass", u.nopass}, {"passwords", u.passwords},
                      {"skip_sanitize", u.skip_sanitize}, {"rules", text(u.rules)}};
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

}  // namespace

AclRoutes::AclRoutes(dannan::admin::Api& api, command::Database& database)
    : _users_spec(users_spec()),
      _log_spec(log_spec(false)),
      _log_data_spec(log_spec(true)),
      _users(_users_spec, [&database] { return database.users().users; }),
      _log(_log_spec, [&database] { return database.refusals(); }) {
  dannan::admin::add_list(api, "/api/v1/acl/users", "mimir:read", _users_spec, _users,
                          about("The cluster's users and their rules, as ACL LIST gives them, without a password or its hash"));
  api.add(
      dannan::http::Verb::get, "/api/v1/acl/users/{name}", "mimir:read",
      [&database](std::shared_ptr<dannan::admin::Call> call) {
        const auto now = database.users();
        const std::string& name = call->exchange()->parameters().at("name");
        const auto found = std::find_if(now.users.begin(), now.users.end(), [&name](const UserInfo& u) { return u.name == name; });
        if (found == now.users.end()) {
          call->refuse(dannan::admin::Code::not_found(), "there is no user of that name");
          return;
        }
        call->respond(dannan::http::Status::ok, user_json(*found), {{"ETag", users_tag(now.serial)}});
      },
      about("One user, with the ETag a change to it must name"));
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
