//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

#pragma once

#include "dannan/admin/api.h"

namespace mimir::command {
class Database;
}

namespace mimir::admin {

class Changes;

// GET and PATCH /api/v1/config/{name}, POST /api/v1/clients/{id}/kill, POST
// /api/v1/slowlog/reset and POST /api/v1/acl/log/reset: each what its command
// does at this node, which only a cluster-wide setting's change goes beyond.
// Before the Api is installed; the database and `changes` outlive every call.
void add_node_changes(dannan::admin::Api& api, command::Database& database, const Changes& changes);

}  // namespace mimir::admin
