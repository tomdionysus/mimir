//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

#pragma once

#include "dannan/admin/api.h"
#include "dannan/admin/lists.h"
#include "mimir/command/acl.h"
#include "mimir/command/info.h"

namespace mimir::command {
class Database;
}

namespace mimir::admin {

class Changes;

// The ACL at mimir:read: GET /api/v1/acl/users, the cluster's users, and
// /api/v1/acl/users/{name}, one of them with the ETag a change must name;
// neither gives a password or its hash. GET /api/v1/acl/log, this node's
// refusals, where the key or channel refused (users' data) is given only to a
// caller with mimir:data.read as well. The constructor adds the routes, before
// the Api is installed; the Api and the database outlive this, and this
// outlives every call.
//
// At mimir:acl.write, with step-up: PUT /api/v1/acl/users/{name} makes the user
// or replaces its rules, and DELETE removes it, each by agreement on every node
// and each naming in If-Match the users as last read.
class AclRoutes {
 public:
  AclRoutes(dannan::admin::Api& api, command::Database& database, const Changes& changes);
  AclRoutes(const AclRoutes&) = delete;
  AclRoutes& operator=(const AclRoutes&) = delete;

 private:
  const dannan::admin::ListSpec<command::UserInfo> _users_spec;
  // The log's entries without users' data, and with it.
  const dannan::admin::ListSpec<command::Acl::LogEntry> _log_spec;
  const dannan::admin::ListSpec<command::Acl::LogEntry> _log_data_spec;
  dannan::admin::VectorSource<command::UserInfo> _users;
  dannan::admin::VectorSource<command::Acl::LogEntry> _log;
};

}  // namespace mimir::admin
