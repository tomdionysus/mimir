//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

#include "mimir/admin/info_routes.h"

#include <cmath>
#include <memory>
#include <string>
#include <utility>
#include <variant>

#include "mimir/command/args.h"
#include "mimir/command/database.h"

namespace mimir::admin {

namespace {

namespace json = dannan::json;
using command::Info;

struct Json {
  json::value operator()(uint64_t value) const { return value; }
  // To the places INFO's text shows.
  json::value operator()(const Info::Decimal& value) const {
    const double scale = std::pow(10.0, value.places);
    return std::round(value.value * scale) / scale;
  }
  json::value operator()(const std::string& value) const { return json::value(json::string(value)); }
  json::value operator()(const Info::Fields& fields) const {
    json::object out;
    for (const auto& [name, value] : fields) out[name] = std::visit(*this, value);
    return out;
  }
  json::value operator()(const Info::Numbers& numbers) const {
    json::array out;
    for (const auto number : numbers) out.emplace_back(number);
    return out;
  }
};

}  // namespace

json::object info_json(const Info& info) {
  json::object out;
  for (const auto& section : info.sections) {
    json::object figures;
    for (const auto& [name, value] : section.figures) figures[name] = std::visit(Json{}, value);
    out[command::lower(section.title)] = std::move(figures);
  }
  return out;
}

void add_info_routes(dannan::admin::Api& api, command::Database& database) {
  dannan::admin::RouteOptions options;
  options.summary = "This node's figures, as INFO gives them, by section";
  api.add(
      dannan::http::Verb::get, "/api/v1/info", "mimir:read",
      [&database](const std::shared_ptr<dannan::admin::Call>& call) {
        call->respond(dannan::http::Status::ok, info_json(database.info({"everything"})));
      },
      options);
}

}  // namespace mimir::admin
