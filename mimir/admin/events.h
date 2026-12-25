//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

#pragma once

#include <boost/asio/any_io_executor.hpp>
#include <cstddef>
#include <memory>

#include "dannan/admin/api.h"
#include "dannan/contract/time_source.h"

namespace mimir::command {
class Database;
}

namespace mimir::admin {

// How many event streams may be open: past either, 429 rate_limited. A token's
// subject is the token's, so programs that share one share its count.
struct EventLimits {
  size_t streams = 1024;
  size_t per_subject = 64;
};

// GET /api/v1/events: what this node is doing, once a second while it changes.
// A reading and not a log: a reader that falls behind gets the latest, never a
// queue. One reading a second serves every stream, and none is taken while no
// stream is open.
class Events {
 public:
  // Before the Api is installed; the database and `time` outlive this and
  // every call.
  Events(dannan::admin::Api& api, command::Database& database, const dannan::contract::TimeSource& time, boost::asio::any_io_executor executor,
         EventLimits limits);
  ~Events();
  Events(const Events&) = delete;
  Events& operator=(const Events&) = delete;

  // Ends every stream and takes no more: before the server stops, which waits
  // for what is in flight, and a stream has no end of its own. Any thread.
  void stop();

 private:
  class Streams;
  const std::shared_ptr<Streams> _streams;
};

}  // namespace mimir::admin
