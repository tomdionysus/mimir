//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

#pragma once

#include <boost/asio/any_io_executor.hpp>
#include <chrono>
#include <cstddef>
#include <memory>

#include "dannan/contract/thread_safety.h"
#include "dannan/contract/time_source.h"
#include "dannan/contract/time_wait.h"

namespace mimir::command {

class Database;

// Active expiry: the keys whose life has ended are removed though nobody asks
// for them. A turn each `period`, ten a second as Valkey's default hz, each
// bounded, so that a turn never holds the database for long.
//
// Every turn runs on `executor`. start() and stop() may be called from any
// thread and wait for nothing: a turn already running when stop() is called
// ends in its own time, and none begins after it. This object, the database
// and `time` outlive the executor's running.
class Expiry {
 public:
  static constexpr std::chrono::milliseconds period{100};
  // The keys with an expiry looked at in each database in one turn.
  static constexpr size_t budget = 200;

  Expiry(Database& database, boost::asio::any_io_executor executor, const dannan::contract::TimeSource& time);
  ~Expiry();
  Expiry(const Expiry&) = delete;
  Expiry& operator=(const Expiry&) = delete;

  // Called once: the first turn is one period from now.
  void start();
  void stop();

 private:
  void turn();
  void arm();

  Database& _database;
  const boost::asio::any_io_executor _executor;
  const dannan::contract::TimeSource& _time;
  // Never held while the database is called.
  dannan::contract::Mutex _mutex;
  bool _stopped DANNAN_GUARDED_BY(_mutex) = false;
  std::shared_ptr<dannan::contract::TimeWait> _wait DANNAN_GUARDED_BY(_mutex);
};

}  // namespace mimir::command
