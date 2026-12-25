//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

#include "mimir/admin/listener.h"

#include <map>
#include <utility>

#include "dannan/identity/node_identity.h"
#include "mimir/admin/info_routes.h"
#include "mimir/admin/key_routes.h"
#include "mimir/admin/node_changes.h"
#include "mimir/cluster/register.h"

namespace mimir::admin {

namespace {

dannan::admin::ApiOptions api_options(const Settings& settings, const std::string& version) {
  dannan::admin::ApiOptions options;
  options.service = "mimir";
  options.version = version;
  options.cors_origins = settings.cors_origins;
  options.stream_idle = settings.stream_idle;
  options.page_ceiling = settings.page_ceiling;
  options.page_default = settings.page_default;
  return options;
}

dannan::admin::CommonOptions common_options(const std::string& node_id, const std::string& version, const Screens* screens) {
  dannan::admin::CommonOptions options;
  options.cluster_id = "mimir";
  options.node_id = node_id;
  options.version = version;
  if (screens) {
    options.manifest = screens->manifest;
    options.module_prefix = screens_prefix;
  }
  return options;
}

dannan::admin::Readiness readiness(bool votes) { return votes ? dannan::admin::Readiness{} : dannan::admin::Readiness{false, "catching up with the cluster"}; }

std::string state_of(const std::string& reading) {
  if (reading == "present") return "up";
  return reading == "draining" ? "leaving" : "down";
}

std::string address_of(const dannan::membership::NodeRecord& record) {
  if (record.host.empty()) return {};
  const bool six = record.host.find(':') != std::string::npos;
  return (six ? "[" + record.host + "]" : record.host) + ":" + std::to_string(record.port);
}

}  // namespace

std::vector<dannan::admin::ClusterMember> cluster_members(const std::vector<dannan::admin::DannanMember>& members,
                                                          const std::vector<dannan::membership::NodeRecord>& roster) {
  std::map<std::string, const dannan::membership::NodeRecord*> known;
  for (const auto& record : roster) known.emplace(dannan::identity::to_string(record.id), &record);
  std::vector<dannan::admin::ClusterMember> out;
  out.reserve(members.size());
  for (const auto& member : members) {
    dannan::admin::ClusterMember listed{member.id, {}, state_of(member.state), {}};
    if (const auto found = known.find(member.id); found != known.end()) {
      listed.address = address_of(*found->second);
      if (const auto version = found->second->advert(std::string(cluster::space))) listed.version.assign(version->begin(), version->end());
    }
    out.push_back(std::move(listed));
  }
  return out;
}

Listener::Listener(const Settings& settings, Sources sources, const std::string& node_id, const std::string& version)
    : _sources(std::move(sources)),
      _api(api_options(settings, version), _sources.verifier, _sources.time, _sources.wall, _sources.executor, _sources.logger),
      _dannan(_api, _sources.nodes, _sources.hlc, _sources.time, _sources.wall, _sources.votes, _sources.clock_offset_bound),
      _lists(_api, _sources.database),
      _changes(_sources.database, _sources.logger, settings.step_up_acr, settings.step_up_max_age),
      _acl(_api, _sources.database, _changes),
      _events(_api, _sources.database, _sources.time, _sources.executor, {settings.streams, settings.streams_per_subject}),
      _members_spec(dannan::admin::cluster_spec()),
      _members(_members_spec, [this] { return cluster_members(_dannan.members(), _sources.nodes.roster()); }),
      _common(
          common_options(node_id, version, _sources.screens), _api, _sources.time, [this] { return readiness(_sources.votes_here()); },
          [this] {
            const auto now = readiness(_sources.votes_here());
            dannan::admin::Check check{"acceptors", now.ready, {}};
            if (!now.ready) check.detail = now.why;
            return std::vector<dannan::admin::Check>{std::move(check)};
          },
          _members, _sources.screens ? &_sources.screens->site : nullptr) {
  add_info_routes(_api, _sources.database);
  add_key_routes(_api, _sources.database);
  add_node_changes(_api, _sources.database, _changes);
  dannan::http::Router router;
  _api.install(router);
  _common.install(router);
  dannan::http::ServerOptions options;
  options.time = &_sources.time;
  options.error_body = _api.error_body();
  _server = std::make_unique<dannan::http::Server>(_sources.executor, std::move(options), std::move(router), nullptr, _sources.logger);
}

void Listener::serve(dannan::listen::StreamListener& listener) { _server->serve(listener); }

void Listener::stop(std::function<void()> done) {
  _events.stop();
  _server->stop(std::move(done));
}

}  // namespace mimir::admin
