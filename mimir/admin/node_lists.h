//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

#pragma once

#include <string_view>

#include "dannan/admin/api.h"
#include "dannan/admin/lists.h"
#include "dannan/json/json.h"
#include "mimir/command/command_log.h"
#include "mimir/command/info.h"

namespace mimir::command {
class Database;
}

namespace mimir::admin {

// Whether a setting of this name (lower case) is a secret, whose value no
// route gives: Valkey's own, none of which Mimir has yet.
bool secret_setting(std::string_view name) noexcept;

// A setting as the routes give it: its value null when it is a secret.
dannan::json::value setting_json(const command::SettingInfo& setting);

// What this node alone knows, as lists at mimir:read: GET /api/v1/keyspace,
// the databases that hold keys; GET /api/v1/clients, its connections; GET
// /api/v1/config, its settings as they stand here; and GET /api/v1/slowlog,
// SLOWLOG's entries, whose arguments (users' keys and values) only a caller
// with mimir:data.read as well is given. The constructor adds the routes,
// before the Api is installed; the Api and the database outlive this, and this
// outlives every call.
class NodeLists {
 public:
  NodeLists(dannan::admin::Api& api, command::Database& database);
  NodeLists(const NodeLists&) = delete;
  NodeLists& operator=(const NodeLists&) = delete;

 private:
  const dannan::admin::ListSpec<command::KeyspaceInfo> _keyspace_spec;
  const dannan::admin::ListSpec<command::ClientInfo> _clients_spec;
  const dannan::admin::ListSpec<command::SettingInfo> _config_spec;
  // The slow log's entries without their arguments, and with them.
  const dannan::admin::ListSpec<command::CommandLog::Entry> _slowlog_spec;
  const dannan::admin::ListSpec<command::CommandLog::Entry> _slowlog_data_spec;
  dannan::admin::VectorSource<command::KeyspaceInfo> _keyspace;
  dannan::admin::VectorSource<command::ClientInfo> _clients;
  dannan::admin::VectorSource<command::SettingInfo> _config;
  dannan::admin::VectorSource<command::CommandLog::Entry> _slowlog;
};

}  // namespace mimir::admin
