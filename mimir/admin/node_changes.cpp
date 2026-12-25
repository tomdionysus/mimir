//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

#include "mimir/admin/node_changes.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "mimir/admin/changes.h"
#include "mimir/admin/node_lists.h"
#include "mimir/admin/values.h"
#include "mimir/command/database.h"
#include "mimir/command/info.h"

namespace mimir::admin {

namespace {

namespace json = dannan::json;
using command::SettingInfo;
using dannan::admin::Call;
using dannan::admin::Code;
using dannan::http::Status;
using dannan::http::Verb;

constexpr const char* one_setting = "/api/v1/config/{name}";
constexpr const char* no_setting = "there is no setting of that name";

std::optional<SettingInfo> setting(command::Database& database, const std::string& name) {
  for (auto& each : database.settings_now())
    if (each.name == name) return std::move(each);
  return std::nullopt;
}

// The value in hex: whoever may read the tag may read the value, so never for
// a secret.
std::string setting_tag(const std::string& value) {
  static constexpr char digits[] = "0123456789abcdef";
  std::string out = "\"";
  for (const unsigned char c : value) {
    out += digits[c >> 4];
    out += digits[c & 15];
  }
  return out + "\"";
}

void answer(Call& call, const SettingInfo& now) {
  dannan::http::Headers headers;
  if (!secret_setting(now.name)) headers.set(boost::beast::http::field::etag, setting_tag(now.value));
  call.respond(Status::ok, setting_json(now), std::move(headers));
}

void patch_setting(command::Database& database, const Changes& changes, const std::shared_ptr<Call>& call) {
  const std::string name = call->exchange()->parameters().at("name");
  Change change{std::string("PATCH ") + one_setting, name, {}, {}, {}};
  const auto now = setting(database, name);
  if (!now) {
    changes.refuse(*call, change, Code::not_found(), no_setting);
    return;
  }
  if (secret_setting(name)) {
    changes.refuse(*call, change, Code::invalid(), "a secret is not changed here");
    return;
  }
  if (!changes.matches(*call, change, setting_tag(now->value))) return;
  change.setting_was = now->value;
  call->read_json({{"value", json::kind::string, true}}, [&database, &changes, call, change, name](std::optional<json::object> body) mutable {
    if (!body) {
      changes.refused(*call, change, Code::invalid().name);
      return;
    }
    change.args = {"CONFIG", "SET", name, std::string(body->at("value").as_string())};
    changes.run(call, std::move(change), [&database, call, name](const std::string&) {
      // No setting ever goes.
      answer(*call, setting(database, name).value());
    });
  });
}

// An action: it names no state, so it asks for no If-Match.
void act(const Changes& changes, const std::shared_ptr<Call>& call, Change change) {
  changes.run(call, std::move(change), [call](const std::string&) { call->respond_empty(Status::no_content); });
}

}  // namespace

void add_node_changes(dannan::admin::Api& api, command::Database& database, const Changes& changes) {
  api.add(
      Verb::get, one_setting, "mimir:read",
      [&database](std::shared_ptr<Call> call) {
        if (const auto now = setting(database, call->exchange()->parameters().at("name")))
          answer(*call, *now);
        else
          call->refuse(Code::not_found(), no_setting);
      },
      about("One setting as it stands on this node, with the ETag a change to it must name"));
  api.add(
      Verb::patch, one_setting, "mimir:config.write", [&database, &changes](std::shared_ptr<Call> call) { patch_setting(database, changes, call); },
      changes.stepped(
          "Changes a setting until the node restarts, as CONFIG SET does: on every node when its reach is cluster, on this node alone when it is node"));
  api.add(
      Verb::post, "/api/v1/clients/{id}/kill", "mimir:clients.write",
      [&changes](std::shared_ptr<Call> call) {
        const std::string id = call->exchange()->parameters().at("id");
        act(changes, call, Change{"POST /api/v1/clients/{id}/kill", id, {"CLIENT", "KILL", "ID", id}, {}, {}});
      },
      changes.stepped("Closes one of this node's connections, as CLIENT KILL ID does"));
  api.add(
      Verb::post, "/api/v1/slowlog/reset", "mimir:diagnostics.write",
      [&changes](std::shared_ptr<Call> call) { act(changes, call, Change{"POST /api/v1/slowlog/reset", "slowlog", {"SLOWLOG", "RESET"}, {}, {}}); },
      about("Empties this node's slow log"));
  api.add(
      Verb::post, "/api/v1/acl/log/reset", "mimir:diagnostics.write",
      [&changes](std::shared_ptr<Call> call) { act(changes, call, Change{"POST /api/v1/acl/log/reset", "acl log", {"ACL", "LOG", "RESET"}, {}, {}}); },
      about("Empties this node's log of refusals"));
}

}  // namespace mimir::admin
