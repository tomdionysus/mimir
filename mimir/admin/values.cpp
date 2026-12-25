//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

#include "mimir/admin/values.h"

#include <algorithm>
#include <utility>

#include "dannan/encoding/base.h"
#include "mimir/command/args.h"

namespace mimir::admin {

std::string text(const std::string& bytes) {
  if (dannan::encoding::valid_utf8(bytes)) return bytes;
  std::string out;
  command::quote_into(out, bytes);
  return out;
}

bool holds(const dannan::admin::Principal& principal, std::string_view scope) {
  return std::find(principal.scopes.begin(), principal.scopes.end(), scope) != principal.scopes.end();
}

dannan::admin::RouteOptions about(std::string summary) {
  dannan::admin::RouteOptions options;
  options.summary = std::move(summary);
  return options;
}

}  // namespace mimir::admin
