//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

#pragma once

#include "dannan/admin/api.h"
#include "dannan/json/json.h"
#include "mimir/command/info.h"

namespace mimir::command {
class Database;
}

namespace mimir::admin {

// INFO as JSON: an object of sections, named in lower case, each an object of
// its figures by their INFO names.
dannan::json::object info_json(const command::Info& info);

// GET /api/v1/info (mimir:read): this node's figures, every section, answered
// whether or not the node's view is whole. `database` outlives the Api.
void add_info_routes(dannan::admin::Api& api, command::Database& database);

}  // namespace mimir::admin
