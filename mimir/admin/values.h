//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

#pragma once

#include <string>
#include <string_view>

#include "dannan/admin/api.h"

// What the admin routes share in giving Mimir's values as JSON.
namespace mimir::admin {

// A client's bytes as JSON text: themselves when they are UTF-8, otherwise
// quoted and escaped as MONITOR shows them, since JSON carries no other bytes.
std::string text(const std::string& bytes);

// Whether the caller holds `scope`, by its exact name.
bool holds(const dannan::admin::Principal& principal, std::string_view scope);

// A route's options, with its line for the OpenAPI document.
dannan::admin::RouteOptions about(std::string summary);

}  // namespace mimir::admin
