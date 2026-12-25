//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

#pragma once

#include <gtest/gtest.h>

#include <boost/asio/executor_work_guard.hpp>
#include <chrono>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "dannan/json/json.h"
#include "dannan/test/fixtures/recording_sink.h"
#include "mimir/admin/acl_routes.h"
#include "mimir/admin/changes.h"
#include "mimir/admin/node_changes.h"
#include "mimir/test/fixtures/admin_bed.h"
#include "mimir/test/fixtures/bed.h"

namespace mimir::test {

inline constexpr const char* strong = "urn:test:strong";

// A node whose admin API may change it, and the log it writes. "writer" holds
// every scope and has signed on strongly, a minute ago.
struct ChangesBed {
  static command::DatabaseSettings settings() {
    command::DatabaseSettings made;
    made.auth_plaintext = true;
    return made;
  }
  Bed bed{settings()};
  std::shared_ptr<dannan::test::RecordingSink> sink = std::make_shared<dannan::test::RecordingSink>();
  admin::Changes changes{bed.database, dannan::status::ScopedLogger(sink, "admin"), {strong}, std::chrono::seconds(300)};
  std::optional<admin::AclRoutes> routes;
  AdminBed served{[this](dannan::admin::Api& api) {
    routes.emplace(api, bed.database, changes);
    admin::add_node_changes(api, bed.database, changes);
  }};

  ChangesBed() { allow("writer", std::chrono::seconds(60)); }
  // A change still undecided holds its connection, which the server waits for.
  ~ChangesBed() { bed.settle(); }

  void allow(const std::string& who, std::chrono::milliseconds ago) {
    served.verifier.allow(who, {"mimir:read", "mimir:acl.write", "mimir:config.write", "mimir:clients.write", "mimir:diagnostics.write"}, strong,
                          served.wall.unix_ms() - static_cast<uint64_t>(ago.count()));
  }
  std::string tag_of(const std::string& target) { return std::string(served.ask("GET", target, "writer")["ETag"]); }

  // One request, the cluster deciding what it proposes meanwhile.
  AdminBed::Response ask(const std::string& method, const std::string& target, const std::string& body = {}, const std::string& if_match = {},
                         const std::string& who = "writer") {
    bed.io.restart();
    // Joined when this ends, after `deciding` has let it finish.
    std::jthread cluster;
    const auto deciding = boost::asio::make_work_guard(bed.io);
    cluster = std::jthread([this] { bed.io.run(); });
    return served.ask(method, target, who, body, if_match);
  }

  std::vector<std::string> audit() const { return sink->lines(dannan::status::LogLevel::info); }
  std::string last_audit() const {
    const auto lines = audit();
    return lines.empty() ? "<none>" : lines.back();
  }
  static std::string line(const std::string& route, const std::string& target, const std::string& outcome, const std::string& who = "writer") {
    return "change by \"" + who + "\" acr \"" + strong + "\": " + route + " \"" + target + "\": " + outcome;
  }
};

inline std::string code_of(const AdminBed::Response& answer) {
  const auto parsed = dannan::json::parse(answer.body());
  if (!parsed || !parsed->is_object() || !parsed->as_object().contains("error")) return "no error: " + answer.body();
  return std::string(parsed->as_object().at("error").as_object().at("code").as_string());
}

inline dannan::json::object object_of(const AdminBed::Response& answer) {
  const auto parsed = dannan::json::parse(answer.body());
  if (parsed && parsed->is_object()) return parsed->as_object();
  ADD_FAILURE() << answer.body();
  return {};
}

}  // namespace mimir::test
