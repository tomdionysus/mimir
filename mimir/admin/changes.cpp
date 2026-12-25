//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

#include "mimir/admin/changes.h"

#include <boost/asio/post.hpp>
#include <boost/asio/strand.hpp>
#include <utility>

#include "mimir/admin/values.h"
#include "mimir/command/args.h"
#include "mimir/command/database.h"

namespace mimir::admin {

namespace {

using dannan::admin::Call;
using dannan::admin::Code;

// Every outside word quoted and escaped: a newline in one would make a line of
// its own.
void record(const dannan::status::ScopedLogger& logger, const Call& call, const Change& change, std::string_view outcome) {
  std::string line = "change by ";
  command::quote_into(line, call.principal().subject);
  line += " acr ";
  command::quote_into(line, call.principal().acr.value_or(std::string()));
  line += ": " + change.route + " ";
  command::quote_into(line, change.target);
  line += ": " + std::string(outcome);
  logger.info(line);
}

struct Refusal {
  Code code;
  std::string message;
};

// Why the command changed nothing, or may have; none when it did what it was
// asked.
std::optional<Refusal> refusal_of(const std::string& reply) {
  if (reply == ":0\r\n") return Refusal{Code::not_found(), "there is nothing of that name"};
  if (!reply.empty() && reply.front() != '-') return std::nullopt;
  // No reply is no word on what became of it.
  if (reply.empty()) return Refusal{Code::timed_out(), std::string(command::outcome_unknown)};
  std::string said = reply.substr(1, reply.find("\r\n") - 1);
  if (said.starts_with("STALE ")) return Refusal{Code::changed(), said.substr(said.find(' ') + 1)};
  if (said.find(command::outcome_unknown) != std::string::npos) return Refusal{Code::timed_out(), std::move(said)};
  if (said.starts_with("CLUSTERDOWN ") || said.starts_with("LOADING ")) return Refusal{Code::unavailable(), std::move(said)};
  if (said.starts_with("ERR ")) said.erase(0, 4);
  return Refusal{Code::invalid(), text(said)};
}

}  // namespace

Changes::Changes(command::Database& database, dannan::status::ScopedLogger logger, std::vector<std::string> step_up_acr, std::chrono::seconds step_up_max_age)
    : _database(database), _logger(std::move(logger)), _step_up_acr(std::move(step_up_acr)), _step_up_max_age(step_up_max_age) {}

dannan::admin::RouteOptions Changes::stepped(std::string summary) const {
  auto options = about(std::move(summary));
  if (_step_up_acr.empty()) return options;
  options.acr_values = _step_up_acr;
  options.max_age = _step_up_max_age;
  return options;
}

bool Changes::matches(Call& call, const Change& change, const std::string& current) const {
  if (call.if_match(current)) return true;
  const bool given = call.exchange()->head().count(boost::beast::http::field::if_match) > 0;
  record(_logger, call, change, (given ? Code::changed() : Code::if_match_required()).name);
  return false;
}

void Changes::refuse(Call& call, const Change& change, const Code& code, const std::string& message) const {
  record(_logger, call, change, code.name);
  call.refuse(code, message);
}

void Changes::refused(const Call& call, const Change& change, std::string_view code) const { record(_logger, call, change, code); }

void Changes::run(std::shared_ptr<Call> call, Change change, std::function<void(const std::string& reply)> done) const {
  auto session = std::make_shared<command::Session>();
  session->id = _database.next_client_id();
  session->internal = true;
  // The admin listener is TLS, or loopback: a password reached it unseen.
  session->tls = true;
  session->address = "admin-api";
  session->users_serial = change.users_serial;
  session->setting_was = change.setting_was;
  // The reply may come from any thread, and before execute() has returned: the
  // strand keeps the session to one of them at a time, as a connection's does.
  auto strand = boost::asio::make_strand(call->executor());
  auto ended = [&database = _database, logger = _logger, call, change, session, done = std::move(done)](const std::string& reply) {
    database.forget(*session);
    if (const auto why = refusal_of(reply)) {
      record(logger, *call, change, why->code.name);
      call->refuse(why->code, why->message);
      return;
    }
    record(logger, *call, change, "done");
    done(reply);
  };
  boost::asio::post(strand, [&database = _database, strand, session, args = std::move(change.args), ended = std::move(ended)] {
    std::string out;
    const auto executed = database.execute(
        *session, args, out, [strand, ended](std::string reply) { boost::asio::post(strand, [ended, reply = std::move(reply)] { ended(reply); }); });
    if (!executed.wait) ended(out);
  });
}

}  // namespace mimir::admin
