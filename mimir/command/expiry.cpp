//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

#include "mimir/command/expiry.h"

#include <utility>

#include "mimir/command/database.h"

namespace mimir::command {

Expiry::Expiry(Database& database, boost::asio::any_io_executor executor, const dannan::contract::TimeSource& time)
    : _database(database), _executor(std::move(executor)), _time(time) {}

Expiry::~Expiry() { stop(); }

void Expiry::start() { arm(); }

void Expiry::stop() {
  dannan::contract::Lock lock(_mutex);
  _stopped = true;
  if (_wait) _wait->cancel();
}

void Expiry::turn() {
  {
    dannan::contract::Lock lock(_mutex);
    if (_stopped) return;
  }
  _database.expire_step(budget);
  arm();
}

void Expiry::arm() {
  dannan::contract::Lock lock(_mutex);
  if (_stopped) return;
  _wait = dannan::contract::TimeWait::start(_executor, _time, _time.now() + period, [this] { turn(); });
}

}  // namespace mimir::command
