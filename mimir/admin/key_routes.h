//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

#pragma once

#include <optional>
#include <string>
#include <string_view>

#include "dannan/admin/api.h"

namespace mimir::command {
class Database;
}

namespace mimir::admin {

// GET /api/v1/keys and /api/v1/keys/{id}: the keys this node holds and the
// first part of one's value, at mimir:data.read alone. No list of the kit's: a
// keyspace is walked in its own order, as SCAN walks it, never copied and
// sorted for a page. `database` outlives the Api.
void add_key_routes(dannan::admin::Api& api, command::Database& database);

// The longest key an id names, in bytes: an HTTP request's head holds no
// longer one with room to spare. A longer key is listed without an id.
inline constexpr size_t longest_named_key = 32 * 1024;

// A key's bytes as a URL can carry them, for the text shown cannot be turned
// back: unpadded base64url, and "-" for the empty key.
std::optional<std::string> id_of_key(std::string_view key);
// The key an id names; none for a text that is no id.
std::optional<std::string> key_of_id(std::string_view id);

}  // namespace mimir::admin
