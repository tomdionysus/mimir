//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

#pragma once

#include <boost/asio/any_io_executor.hpp>
#include <chrono>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "dannan/admin/api.h"
#include "dannan/admin/common.h"
#include "dannan/admin/dannan_routes.h"
#include "dannan/admin/lists.h"
#include "dannan/context.h"
#include "dannan/contract/hlc.h"
#include "dannan/contract/time_source.h"
#include "dannan/http/server.h"
#include "dannan/listen/listener.h"
#include "dannan/membership/node_record.h"
#include "dannan/status/log.h"
#include "mimir/admin/acl_routes.h"
#include "mimir/admin/changes.h"
#include "mimir/admin/events.h"
#include "mimir/admin/node_lists.h"
#include "mimir/admin/screens.h"
#include "mimir/admin/settings.h"

namespace mimir::command {
class Database;
}

namespace mimir::admin {

// The cluster as /api/v1/cluster lists it: each member's state is Dannan's
// reading (present is up, draining leaving, silent or departed down), its
// address is its record's and its version the one it advertises for Mimir,
// each empty when this node has none.
std::vector<dannan::admin::ClusterMember> cluster_members(const std::vector<dannan::admin::DannanMember>& members,
                                                          const std::vector<dannan::membership::NodeRecord>& roster);

// What the admin API answers from. Every reference outlives the Listener.
struct Sources {
  boost::asio::any_io_executor executor;
  const dannan::contract::TimeSource& time;
  const dannan::contract::WallClock& wall;
  dannan::admin::Verifier& verifier;
  command::Database& database;
  const dannan::Nodes& nodes;
  const dannan::contract::HlcClock& hlc;
  dannan::admin::DannanRoutes::Votes votes;
  std::chrono::milliseconds clock_offset_bound;
  // Whether this node's acceptors vote: before that it cannot take its part in a write.
  std::function<bool()> votes_here;
  dannan::status::ScopedLogger logger;
  // The screens the console loads from here; null: the API alone.
  const Screens* screens = nullptr;
};

// The admin API: the kit's routes, Dannan's and Mimir's on one HTTP server.
class Listener {
 public:
  Listener(const Settings& settings, Sources sources, const std::string& node_id, const std::string& version);
  Listener(const Listener&) = delete;
  Listener& operator=(const Listener&) = delete;

  // Serves `listener`, which it starts: not started before, and stopped
  // after stop() or before this goes.
  void serve(dannan::listen::StreamListener& listener);
  // Accepts no more, ends the event streams, and lets each other request in flight finish within its own
  // deadline: `done` is then posted to the executor.
  void stop(std::function<void()> done);

 private:
  Sources _sources;
  dannan::admin::Api _api;
  dannan::admin::DannanRoutes _dannan;
  NodeLists _lists;
  Changes _changes;
  AclRoutes _acl;
  Events _events;
  dannan::admin::ListSpec<dannan::admin::ClusterMember> _members_spec;
  dannan::admin::VectorSource<dannan::admin::ClusterMember> _members;
  dannan::admin::Common _common;
  std::unique_ptr<dannan::http::Server> _server;
};

}  // namespace mimir::admin
