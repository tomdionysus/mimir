//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

#pragma once

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "dannan/admin/api.h"
#include "dannan/status/log.h"

namespace mimir::command {
class Database;
}

namespace mimir::admin {

// What a change asks: the route as the API declares it, what it names, and the
// command that makes it. `users_serial`, for a change to the users, and
// `setting_was`, for one to a setting: refused when they have changed since.
struct Change {
  std::string route;
  std::string target;
  std::vector<std::string> args;
  std::optional<uint64_t> users_serial;
  std::optional<std::string> setting_was;
};

// The routes that change something: each runs a command of Mimir's own on an
// internal session (Session::internal), so the route's scope is its gate, and
// writes one line to the node's log saying who changed what and how it ended,
// never a value, a password or a token. Thread-safe. What it starts may end
// after it has gone; the database outlives both.
class Changes {
 public:
  // `step_up_acr` empty: step-up is off.
  Changes(command::Database& database, dannan::status::ScopedLogger logger, std::vector<std::string> step_up_acr, std::chrono::seconds step_up_max_age);

  // The options of a route that asks for step-up.
  dannan::admin::RouteOptions stepped(std::string summary) const;

  // Whether If-Match names `current`; when not, answered and recorded.
  bool matches(dannan::admin::Call& call, const Change& change, const std::string& current) const;
  // Answers a refusal of the route's own, and records it.
  void refuse(dannan::admin::Call& call, const Change& change, const dannan::admin::Code& code, const std::string& message) const;
  // Records a request the kit has refused already.
  void refused(const dannan::admin::Call& call, const Change& change, std::string_view code) const;

  // Runs the command, once, and records how it ended: a refusal is answered
  // here; otherwise `done` answers, given the reply's bytes, on the call's
  // executor. Not for a command that blocks, nor MIGRATE.
  void run(std::shared_ptr<dannan::admin::Call> call, Change change, std::function<void(const std::string& reply)> done) const;

 private:
  command::Database& _database;
  const dannan::status::ScopedLogger _logger;
  const std::vector<std::string> _step_up_acr;
  const std::chrono::seconds _step_up_max_age;
};

}  // namespace mimir::admin
