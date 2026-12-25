//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

#include "mimir/admin/node_lists.h"

#include <algorithm>
#include <iterator>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

#include "mimir/admin/values.h"
#include "mimir/command/args.h"
#include "mimir/command/database.h"

namespace mimir::admin {

namespace {

namespace json = dannan::json;
using command::ClientInfo;
using command::CommandLog;
using command::KeyspaceInfo;
using command::SettingInfo;
using dannan::admin::FieldKind;
using dannan::admin::FieldValue;
using dannan::admin::ListField;
using dannan::admin::ListSpec;

ListSpec<KeyspaceInfo> keyspace_spec() {
  using Field = ListSpec<KeyspaceInfo>::Field;
  return ListSpec<KeyspaceInfo>(
      {
          Field{ListField("db", FieldKind::number), [](const KeyspaceInfo& d) { return FieldValue(d.db); }},
          Field{ListField("keys", FieldKind::number), [](const KeyspaceInfo& d) { return FieldValue(d.keys); }},
          Field{ListField("expires", FieldKind::number), [](const KeyspaceInfo& d) { return FieldValue(d.expires); }},
      },
      [](const KeyspaceInfo& d) { return std::to_string(d.db); },
      [](const KeyspaceInfo& d) { return json::value(json::object{{"db", d.db}, {"keys", d.keys}, {"expires", d.expires}}); }, "db");
}

ListSpec<ClientInfo> clients_spec() {
  using Field = ListSpec<ClientInfo>::Field;
  return ListSpec<ClientInfo>(
      {
          Field{ListField("id", FieldKind::number), [](const ClientInfo& c) { return FieldValue(c.id); }},
          Field{ListField("address", FieldKind::string, {}, true), [](const ClientInfo& c) { return FieldValue(c.address); }},
          Field{ListField("name", FieldKind::string, {}, true), [](const ClientInfo& c) { return FieldValue(text(c.name)); }},
          Field{ListField("user", FieldKind::string, {}, true), [](const ClientInfo& c) { return FieldValue(text(c.user)); }},
          Field{ListField("db", FieldKind::number), [](const ClientInfo& c) { return FieldValue(c.db); }},
          Field{ListField("age_s", FieldKind::number), [](const ClientInfo& c) { return FieldValue(c.age_seconds); }},
          Field{ListField("idle_s", FieldKind::number), [](const ClientInfo& c) { return FieldValue(c.idle_seconds); }},
          Field{ListField("commands", FieldKind::number), [](const ClientInfo& c) { return FieldValue(c.commands); }},
          Field{ListField("last_command", FieldKind::string, {}, true), [](const ClientInfo& c) { return FieldValue(c.last_command); }},
      },
      [](const ClientInfo& c) { return std::to_string(c.id); },
      [](const ClientInfo& c) {
        return json::value(json::object{{"id", c.id},
                                        {"address", c.address},
                                        {"name", text(c.name)},
                                        {"user", text(c.user)},
                                        {"db", c.db},
                                        {"age_s", c.age_seconds},
                                        {"idle_s", c.idle_seconds},
                                        {"commands", c.commands},
                                        {"last_command", c.last_command},
                                        {"subscriptions", c.subscriptions},
                                        {"shard_subscriptions", c.shard_subscriptions},
                                        {"queued", c.queued ? json::value(*c.queued) : json::value(nullptr)},
                                        {"watched", c.watched},
                                        {"protocol", c.protocol},
                                        {"lib_name", text(c.lib_name)},
                                        {"lib_version", text(c.lib_version)},
                                        {"strict", c.strict}});
      },
      "id");
}

std::string reach_of(const SettingInfo& s) { return s.cluster_wide ? "cluster" : "node"; }

// The value is no field to sort or filter on: a filter would tell a secret's.
ListSpec<SettingInfo> config_spec() {
  using Field = ListSpec<SettingInfo>::Field;
  return ListSpec<SettingInfo>(
      {
          Field{ListField("name", FieldKind::string, {}, true), [](const SettingInfo& s) { return FieldValue(s.name); }},
          Field{ListField("reach", FieldKind::enumeration, {"cluster", "node"}), [](const SettingInfo& s) { return FieldValue(reach_of(s)); }},
          Field{ListField("secret", FieldKind::boolean), [](const SettingInfo& s) { return FieldValue(secret_setting(s.name)); }},
      },
      [](const SettingInfo& s) { return s.name; },
      [](const SettingInfo& s) {
        const bool secret = secret_setting(s.name);
        return json::value(json::object{
            {"name", s.name}, {"value", secret ? json::value(nullptr) : json::value(json::string(text(s.value)))}, {"reach", reach_of(s)}, {"secret", secret}});
      },
      "name");
}

// SLOWLOG's entries, each with its arguments only when `arguments` says so.
ListSpec<CommandLog::Entry> slowlog_spec(bool arguments) {
  using Entry = CommandLog::Entry;
  using Field = ListSpec<Entry>::Field;
  const auto at = [](const Entry& e) { return static_cast<int64_t>(e.unix_seconds * 1000); };
  // The command's name is the server's own word, never a user's data.
  const auto command = [](const Entry& e) { return e.args.empty() ? std::string() : command::lower(e.args.front()); };
  return ListSpec<Entry>(
      {
          Field{ListField("id", FieldKind::number), [](const Entry& e) { return FieldValue(e.id); }},
          Field{ListField("at_unix_ms", FieldKind::time), [at](const Entry& e) { return FieldValue(at(e)); }},
          Field{ListField("duration_us", FieldKind::number), [](const Entry& e) { return FieldValue(e.value); }},
          Field{ListField("command", FieldKind::string, {}, true), [command](const Entry& e) { return FieldValue(command(e)); }},
          Field{ListField("argument_count", FieldKind::number), [](const Entry& e) { return FieldValue(uint64_t{e.given}); }},
          Field{ListField("address", FieldKind::string, {}, true), [](const Entry& e) { return FieldValue(e.address); }},
          Field{ListField("name", FieldKind::string, {}, true), [](const Entry& e) { return FieldValue(text(e.name)); }},
      },
      [](const Entry& e) { return std::to_string(e.id); },
      [at, command, arguments](const Entry& e) {
        json::object out{{"id", e.id},
                         {"at_unix_ms", at(e)},
                         {"duration_us", e.value},
                         {"command", command(e)},
                         {"argument_count", uint64_t{e.given}},
                         {"address", e.address},
                         {"name", text(e.name)}};
        if (arguments) {
          json::array given;
          for (const auto& arg : e.args) given.push_back(json::string(text(arg)));
          out["arguments"] = std::move(given);
        }
        return json::value(std::move(out));
      },
      "-id");
}

}  // namespace

bool secret_setting(std::string_view name) noexcept {
  static constexpr std::string_view secrets[] = {"requirepass", "masterauth", "primaryauth", "tls-key-file-pass", "tls-client-key-file-pass"};
  return std::find(std::begin(secrets), std::end(secrets), name) != std::end(secrets);
}

NodeLists::NodeLists(dannan::admin::Api& api, command::Database& database)
    : _keyspace_spec(keyspace_spec()),
      _clients_spec(clients_spec()),
      _config_spec(config_spec()),
      _slowlog_spec(slowlog_spec(false)),
      _slowlog_data_spec(slowlog_spec(true)),
      _keyspace(_keyspace_spec, [&database] { return database.keyspace(); }),
      _clients(_clients_spec, [&database] { return database.clients(); }),
      _config(_config_spec, [&database] { return database.settings_now(); }),
      _slowlog(_slowlog_spec, [&database] { return database.logged(command::LogType::slow); }) {
  dannan::admin::add_list(api, "/api/v1/keyspace", "mimir:read", _keyspace_spec, _keyspace,
                          about("The databases that hold keys, as this node's view has them"));
  dannan::admin::add_list(api, "/api/v1/clients", "mimir:read", _clients_spec, _clients, about("This node's connections, as CLIENT LIST gives them"));
  dannan::admin::add_list(api, "/api/v1/config", "mimir:read", _config_spec, _config,
                          about("The settings as they stand on this node, as CONFIG GET gives them, and whether each is the cluster's or this node's"));
  auto slowlog = about("This node's slow log, as SLOWLOG GET gives it; each entry's arguments only with mimir:data.read");
  slowlog.list = _slowlog_spec.schema();
  api.add(
      dannan::http::Verb::get, "/api/v1/slowlog", "mimir:read",
      [this](std::shared_ptr<dannan::admin::Call> call) {
        const auto& spec = holds(call->principal(), "mimir:data.read") ? _slowlog_data_spec : _slowlog_spec;
        dannan::admin::page(call, spec, _slowlog);
      },
      std::move(slowlog));
}

}  // namespace mimir::admin
