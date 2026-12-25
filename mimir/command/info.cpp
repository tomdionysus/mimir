//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

#include "mimir/command/info.h"

#include <algorithm>
#include <iomanip>
#include <map>
#include <sstream>
#include <string_view>

#include "mimir/command/args.h"
#include "mimir/command/database.h"
#include "mimir/version.h"

namespace mimir::command {

namespace {

// A figure as INFO's text shows it.
struct Text {
  std::ostringstream& out;

  void operator()(uint64_t value) const { out << value; }
  void operator()(const Info::Decimal& value) const { out << std::fixed << std::setprecision(value.places) << value.value; }
  void operator()(const std::string& value) const { out << value; }
  void operator()(const Info::Fields& fields) const {
    for (size_t i = 0; i < fields.size(); ++i) {
      out << (i ? "," : "") << fields[i].first << '=';
      std::visit(*this, fields[i].second);
    }
  }
  void operator()(const Info::Numbers& numbers) const {
    for (size_t i = 0; i < numbers.size(); ++i) out << (i ? "," : "") << numbers[i];
  }
};

}  // namespace

Info info_of(Database& database, const std::vector<std::string>& asked, uint64_t now) DANNAN_NO_THREAD_SAFETY_ANALYSIS {
  std::vector<std::string> names;
  for (const auto& name : asked) names.push_back(lower(name));
  const auto named = [&](std::string_view section) { return std::find(names.begin(), names.end(), section) != names.end(); };
  const bool everything = named("all") || named("everything");
  const bool usual = everything || names.empty() || named("default");
  const auto wanted = [&](std::string_view section) { return usual || named(section); };

  Info info;
  const auto section = [&info](std::string title) { info.sections.push_back({std::move(title), {}}); };
  // The value is made in place: GCC 14 warns wrongly of a moved Info::Value.
  const auto add = [&info](std::string name, auto value) { info.sections.back().figures.emplace_back(std::move(name), std::move(value)); };
  const auto number = [&add](std::string name, uint64_t value) { add(std::move(name), value); };
  const auto word = [&add](std::string name, std::string value) { add(std::move(name), std::move(value)); };

  const DatabaseSettings& settings = database.settings();
  if (wanted("server")) {
    const uint64_t uptime = (now - std::min(now, database.started_ms())) / 1000;
    section("Server");
    word("redis_version", settings.redis_version);
    word("server_name", settings.server_name);
    word("valkey_version", settings.compatible_version);
    word("mimir_version", std::string(mimir::version));
    word("server_mode", "standalone");
    word("redis_mode", "standalone");
    number("process_id", 0);
    number("uptime_in_seconds", uptime);
    number("uptime_in_days", uptime / 86400);
    number("hz", 10);
  }
  if (wanted("clients")) {
    uint64_t pubsub = 0, watching = 0;
    std::map<std::string, uint64_t> groups;
    for (const auto& [id, s] : database.sessions_locked()) {
      pubsub += (s->subscriptions > 0 || s->shard_subscriptions > 0) ? 1 : 0;
      watching += s->watched.empty() ? 0 : 1;
      if (!s->tls_group.empty()) ++groups[s->tls_group];
    }
    section("Clients");
    number("connected_clients", database.sessions_locked().size());
    number("blocked_clients", database.waiting_locked());
    number("pubsub_clients", pubsub);
    number("watching_clients", watching);
    // The TLS connections open now by key exchange group: who still needs the
    // classical ones, before their relaxation is taken back.
    add("mimir_tls_groups", Info::Fields(groups.begin(), groups.end()));
  }
  if (wanted("memory")) {
    section("Memory");
    word("maxmemory", database.config_locked()["maxmemory"]);
    word("maxmemory_policy", database.config_locked()["maxmemory-policy"]);
  }
  if (wanted("persistence")) {
    const auto health = settings.agreements->store_health();
    section("Persistence");
    // `loading` stays 0 while a restarted node catches up: clients hold back
    // every command on it, and this node still serves them.
    number("loading", 0);
    number("aof_enabled", 0);
    number("mimir_catching_up", settings.agreements->voting() ? 0 : 1);
    number("mimir_store_damaged_records", health.damaged_records);
    number("mimir_store_repairs", health.repairs);
    add("mimir_store_repair_failed", Info::Numbers(health.repair_failed.begin(), health.repair_failed.end()));
    number("mimir_store_damaged_records_not_kept", health.damaged_not_kept);
  }
  if (wanted("stats")) {
    const auto batched = database.batched();
    const CommandStats& stats = database.stats_locked();
    const AclDenials& denials = database.denials_locked();
    section("Stats");
    number("total_commands_processed", stats.calls());
    number("expired_keys", stats.expired_keys());
    number("evicted_keys", 0);
    number("keyspace_hits", stats.hits());
    number("keyspace_misses", stats.misses());
    number("acl_access_denied_auth", denials.auth);
    number("acl_access_denied_cmd", denials.command);
    number("acl_access_denied_key", denials.key);
    number("acl_access_denied_channel", denials.channel);
    number("unexpected_error_replies", 0);
    number("total_error_replies", stats.error_replies());
    number("mimir_batched_changes", batched.changes);
    number("mimir_batched_writes", batched.writes);
  }
  if (wanted("replication")) {
    section("Replication");
    word("role", "master");
    number("connected_slaves", 0);
  }
  if (everything || named("commandstats")) {
    section("Commandstats");
    for (const auto& [name, line] : database.stats_locked().commands()) {
      const double each = line.calls ? static_cast<double>(line.usec) / static_cast<double>(line.calls) : 0;
      add("cmdstat_" + name, Info::Fields{{"calls", line.calls},
                                          {"usec", line.usec},
                                          {"usec_per_call", Info::Decimal{each, 2}},
                                          {"rejected_calls", line.rejected},
                                          {"failed_calls", line.failed}});
    }
  }
  if (wanted("errorstats")) {
    section("Errorstats");
    for (const auto& [name, count] : database.stats_locked().errors()) add("errorstat_" + name, Info::Fields{{"count", count}});
  }
  if (everything || named("latencystats")) {
    std::vector<std::string> percents;
    std::istringstream setting(database.config_locked()["latency-tracking-info-percentiles"]);
    for (std::string percent; setting >> percent;) percents.push_back(percent);
    section("Latencystats");
    for (const auto& [name, histogram] : database.latency_locked()) {
      Info::Fields times;
      for (const auto& percent : percents)
        times.emplace_back("p" + percent, Info::Decimal{static_cast<double>(histogram.percentile(std::stod(percent))) / 1000, 3});
      add("latency_percentiles_usec_" + name, std::move(times));
    }
  }
  if (wanted("keyspace")) {
    section("Keyspace");
    for (size_t i = 0; i < database.databases(); ++i) {
      auto& keys = database.db_locked(i);
      if (keys.size() > 0)
        add("db" + std::to_string(i), Info::Fields{{"keys", uint64_t{keys.size()}}, {"expires", uint64_t{keys.expiring()}}, {"avg_ttl", uint64_t{0}}});
    }
  }
  return info;
}

Info Database::info(const std::vector<std::string>& asked) {
  dannan::contract::Lock lock(_mutex);
  return info_of(*this, asked, now_ms());
}

std::vector<ClientInfo> Database::clients() {
  dannan::contract::Lock lock(_mutex);
  const uint64_t now = now_ms();
  std::vector<ClientInfo> out;
  out.reserve(sessions_locked().size());
  for (const auto& [id, session] : sessions_locked()) out.push_back(client_info_of(*session, now));
  return out;
}

std::vector<KeyspaceInfo> Database::keyspace() {
  dannan::contract::Lock lock(_mutex);
  std::vector<KeyspaceInfo> out;
  for (size_t i = 0; i < databases(); ++i) {
    auto& keys = db_locked(i);
    if (keys.size() > 0) out.push_back({i, keys.size(), keys.expiring()});
  }
  return out;
}

std::vector<SettingInfo> Database::settings_now() {
  dannan::contract::Lock lock(_mutex);
  std::vector<SettingInfo> out;
  for (const auto& [name, value] : config_locked()) out.push_back({name, value, cluster_setting(name)});
  return out;
}

std::vector<CommandLog::Entry> Database::logged(LogType type) {
  dannan::contract::Lock lock(_mutex);
  const CommandLog& log = log_locked(type);
  return log.newest(log.size());
}

std::string info_text(const Info& info) {
  std::ostringstream out;
  for (size_t i = 0; i < info.sections.size(); ++i) {
    out << (i ? "\r\n" : "") << "# " << info.sections[i].title << "\r\n";
    for (const auto& [name, value] : info.sections[i].figures) {
      out << name << ':';
      std::visit(Text{out}, value);
      out << "\r\n";
    }
  }
  return out.str();
}

ClientInfo client_info_of(const Session& s, uint64_t now) {
  ClientInfo client;
  client.id = s.id;
  client.address = s.address;
  client.name = s.name;
  client.age_seconds = (now - std::min(now, s.created_ms)) / 1000;
  client.idle_seconds = (now - std::min(now, s.last_ms)) / 1000;
  client.db = s.db;
  client.subscriptions = s.subscriptions;
  client.shard_subscriptions = s.shard_subscriptions;
  if (s.in_multi) client.queued = s.queued.size();
  client.watched = s.watched.size();
  client.last_command = s.last_command;
  client.user = s.user;
  client.protocol = s.protocol == resp::Protocol::resp3 ? 3 : 2;
  client.lib_name = s.lib_name;
  client.lib_version = s.lib_version;
  client.commands = s.commands;
  client.strict = s.strict;
  return client;
}

std::string client_text(const ClientInfo& c) {
  std::string flags;
  if (c.subscriptions > 0 || c.shard_subscriptions > 0) flags += "P";
  if (c.queued) flags += "x";
  if (flags.empty()) flags = "N";
  std::ostringstream line;
  line << "id=" << c.id << " addr=" << c.address << " laddr= fd=-1 name=" << c.name << " age=" << c.age_seconds << " idle=" << c.idle_seconds
       << " flags=" << flags << " capa= db=" << c.db << " sub=" << c.subscriptions << " psub=0 ssub=" << c.shard_subscriptions
       << " multi=" << (c.queued ? std::to_string(*c.queued) : "-1") << " watch=" << c.watched << " qbuf=0 qbuf-free=0 argv-mem=0 multi-mem=0"
       << " rbs=0 rbp=0 obl=0 oll=0 omem=0 tot-mem=0 events=r cmd=" << c.last_command << " user=" << c.user << " redir=-1 resp=" << c.protocol
       << " lib-name=" << c.lib_name << " lib-ver=" << c.lib_version << " tot-cmds=" << c.commands;
  // Mimir's own field, shown only where it is on, so a Valkey client's line
  // reads as Valkey's.
  if (c.strict) line << " strict=1";
  line << "\n";
  return line.str();
}

}  // namespace mimir::command
