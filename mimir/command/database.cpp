//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

#include "mimir/command/database.h"

#include <algorithm>
#include <bit>
#include <functional>
#include <initializer_list>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <stdexcept>
#include <tuple>
#include <variant>

#include "dannan/net/codec.h"
#include "mimir/command/args.h"
#include "mimir/command/handlers.h"
#include "mimir/command/info.h"
#include "mimir/keyspace/rdb.h"

namespace mimir::command {

namespace {

// Valkey's words for a command it does not know: the name and the first
// arguments, each cut so the whole stays short.
std::string unknown_command(const std::vector<std::string>& args) {
  std::string listed;
  for (size_t i = 1; i < args.size() && listed.size() < 128; ++i) {
    listed += "'" + args[i].substr(0, 128 - listed.size()) + "' ";
  }
  return "ERR unknown command '" + args[0].substr(0, 128) + "', with args beginning with: " + listed;
}

// The cluster's own state lives in registers of a database number no
// keyspace has (there are at most 1024): the users (ruling 27) and the
// function libraries (ruling 39).
constexpr size_t system_db = 0xffff;
const std::string acl_key = "acl";
const std::string functions_key = "functions";
const std::string config_key = "config";

// The settings CONFIG SET changes on every node, by agreement (the
// maintainer, 2026-11-23): those that change what a command answers.
constexpr std::string_view cluster_settings[] = {
    "notify-keyspace-events",  "set-max-intset-entries",    "set-max-listpack-entries", "set-max-listpack-value", "hash-max-listpack-entries",
    "hash-max-listpack-value", "zset-max-listpack-entries", "zset-max-listpack-value",  "list-max-listpack-size", "hll-sparse-max-bytes",
    "stream-node-max-entries", "stream-node-max-bytes",     "lua-time-limit",           "busy-reply-threshold",   "mimir-max-applied"};

// A write refused because its record would hold more operations than the
// setting allows: which bound, and its value.
std::string crowded(const std::string& what, size_t limit) {
  return "-ERR too many " + what + " in flight (mimir-max-applied is " + std::to_string(limit) + "); try again\r\n";
}

// A list restored from a record: a quicklist keeps the payload's nodes; one
// the record says was a listpack is one again (one node's bytes are the same).
void keep_list_encoding(keyspace::Entry& entry, const cluster::Record& record) {
  if (auto* list = std::get_if<keyspace::List>(&entry.value); list && !record.quicklist) list->make_listpack();
}

// CONFIG SET naming a cluster-wide setting.
bool changes_config(const std::vector<std::string>& args) {
  if (args.size() < 4 || !iequals(args[0], "config") || !iequals(args[1], "set")) return false;
  for (size_t i = 2; i < args.size(); i += 2)
    if (Database::cluster_setting(lower(args[i]))) return true;
  return false;
}

bool changes_users(const std::vector<std::string>& args) {
  return args.size() >= 2 && iequals(args[0], "acl") && (iequals(args[1], "setuser") || iequals(args[1], "deluser"));
}

bool changes_functions(const std::vector<std::string>& args) {
  return args.size() >= 2 && iequals(args[0], "function") &&
         (iequals(args[1], "load") || iequals(args[1], "delete") || iequals(args[1], "flush") || iequals(args[1], "restore"));
}

// The users' record: ACL LIST's lines, in Dannan's codec.
std::string encode_lines(const std::vector<std::string>& lines) {
  dannan::net::Writer out;
  out.u32(static_cast<uint32_t>(lines.size()));
  for (const auto& line : lines) out.bytes(std::span(reinterpret_cast<const uint8_t*>(line.data()), line.size()));
  const auto bytes = out.take();
  return std::string(bytes.begin(), bytes.end());
}

std::optional<std::vector<std::string>> decode_lines(std::string_view bytes) {
  try {
    dannan::net::Reader in(std::span(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size()));
    const uint32_t count = in.u32();
    std::vector<std::string> out;
    for (uint32_t i = 0; i < count; ++i) {
      const auto line = in.view_bytes(1 << 20);
      out.emplace_back(reinterpret_cast<const char*>(line.data()), line.size());
    }
    in.finish();
    return out;
  } catch (const dannan::net::DecodeError&) {
    return std::nullopt;
  }
}

// notify-keyspace-events' classes as bits, in Valkey's letters.
constexpr std::string_view notify_letters = "g$lshzxetdnmKE";
constexpr uint32_t notify_bit(char letter) {
  for (size_t i = 0; i < notify_letters.size(); ++i) {
    if (notify_letters[i] == letter) return 1u << i;
  }
  return 0;
}
// 'A': every class of event but "new" and "keymiss".
constexpr uint32_t notify_all = (1u << 10) - 1;
constexpr uint32_t notify_keyspace = notify_bit('K');
constexpr uint32_t notify_keyevent = notify_bit('E');

std::optional<uint32_t> parse_notify_flags(std::string_view text) {
  uint32_t flags = 0;
  for (char c : text) {
    if (c == 'A') {
      flags |= notify_all;
    } else if (const uint32_t bit = notify_bit(c)) {
      flags |= bit;
    } else {
      return std::nullopt;
    }
  }
  return flags;
}

// CONFIG GET's answer: 'A' or the classes in Valkey's order, then K, E, m.
std::string notify_flags_text(uint32_t flags) {
  std::string out;
  if ((flags & notify_all) == notify_all) {
    out = "A";
  } else {
    for (char c : std::string_view("g$lshzxetdn")) {
      if (flags & notify_bit(c)) out += c;
    }
  }
  for (char c : std::string_view("KEm")) {
    if (flags & notify_bit(c)) out += c;
  }
  return out;
}

// Every class taken, by its letter: what the agreed settings carry, since
// CONFIG GET's answer drops n beside A, as Valkey's does.
std::string notify_flags_kept(uint32_t flags) {
  std::string out;
  for (char c : notify_letters) {
    if (flags & notify_bit(c)) out += c;
  }
  return out;
}

// Whether `flags` (COMMAND's, space-separated) holds `flag` as a whole word.
bool has_flag(std::string_view flags, std::string_view flag) {
  while (!flags.empty()) {
    const size_t space = flags.find(' ');
    if (flags.substr(0, space) == flag) return true;
    flags = space == std::string_view::npos ? std::string_view() : flags.substr(space + 1);
  }
  return false;
}

bool reads_its_keys(const Spec& spec) {
  // A script's keys are the script's to read, not the command's.
  if (spec.flags.find("noscript") != std::string_view::npos) return false;
  if (spec.name == "getdel" || spec.name == "getex") return true;
  return spec.flags.find("readonly") != std::string_view::npos;
}

bool read_only_script(const Spec& spec) { return spec.name == "eval_ro" || spec.name == "evalsha_ro" || spec.name == "fcall_ro"; }

// SORT, or SORT_RO, that stores nothing.
bool sort_only_reads(const Spec& spec, const std::vector<std::string>& args) {
  if (spec.name == "sort_ro") return true;
  if (spec.name != "sort") return false;
  for (size_t i = 2; i < args.size(); ++i)
    if (iequals(args[i], "STORE")) return false;
  return true;
}

// KEYS, SCAN, DBSIZE and RANDOMKEY: a read of the whole keyspace.
bool reads_whole_keyspace(const Spec& spec) {
  const std::string_view name = spec.name;
  return name == "scan" || name == "keys" || name == "dbsize" || name == "randomkey";
}

// Whether a command reads more of the view than the keys it names: all of it,
// or the keys SORT's patterns make from the elements it finds.
bool reads_unnamed_keys(const Spec& spec, const std::vector<std::string>& args) {
  const std::string_view name = spec.name;
  if (reads_whole_keyspace(spec)) return true;
  if (name != "sort" && name != "sort_ro") return false;
  for (size_t i = 2; i + 1 < args.size(); ++i) {
    if (iequals(args[i], "BY") && args[i + 1].find('*') != std::string::npos) return true;
    if (iequals(args[i], "GET") && args[i + 1] != "#") return true;
  }
  return false;
}

// What a node catching up answers for a read it cannot confirm: clients know
// the code, and try again.
constexpr std::string_view loading_refusal =
    "LOADING this node is catching up with the cluster and cannot confirm this read with a majority; try again, or ask another node";

bool spec_allowed_subscribed(std::string_view name) {
  for (std::string_view allowed : {"subscribe", "ssubscribe", "psubscribe", "unsubscribe", "sunsubscribe", "punsubscribe", "ping", "quit", "reset"}) {
    if (name == allowed) return true;
  }
  return false;
}

// Runs its function when it goes: declared before a lock, it runs once the
// lock is let go, however the block is left.
struct AfterUnlock {
  std::function<void()> fn;
  ~AfterUnlock() {
    if (fn) fn();
  }
};

// The clock a write runs on by agreement: its issue time, on every attempt.
class FixedClock final : public dannan::contract::WallClock {
 public:
  explicit FixedClock(uint64_t ms) : _ms(ms) {}
  uint64_t unix_ms() const noexcept override { return _ms; }

 private:
  uint64_t _ms;
};

// How long a write by agreement may take, retries included, before its
// connection is told its outcome is not known; and how far in the future its
// issue time may be, where this node's wall clock has been set back.
constexpr uint64_t proposal_window_ms = 15'000;
constexpr uint64_t proposal_ahead_ms = 5'000;

constexpr std::string_view clock_refusal = "this node's clock does not agree with the cluster's; nothing was written";
constexpr std::string_view queued_too_long = "this write waited for its key's earlier writes past its time; nothing was written";

// A batch's bounds: they split the work and refuse nothing; a write larger
// than the bytes goes alone (m4-write-rate 3.2).
constexpr size_t batch_ops = 256;
constexpr size_t batch_bytes = 1024 * 1024;

// Writes of one key that do not go in its batch yet, though they name only it.
bool unbatched(std::string_view name) {
  for (std::string_view one : {"eval", "evalsha", "fcall", "flushall", "flushdb", "swapdb", "move", "copy", "migrate"}) {
    if (name == one) return true;
  }
  return false;
}

// A notification a write raises: its database, event and key.
using Raised = std::tuple<size_t, std::string, std::string>;

// A write's result as the attempt that committed carries it: its reply, the
// notifications it raises once committed, and whether it wrote (its watchers
// and trackers are told).
struct Result {
  std::string reply;
  std::vector<Raised> raised;
  bool wrote = false;
  // A blocking command that found nothing: it waits for its key to be written.
  bool blocked = false;
};

std::string encode_result(std::string_view reply, const std::vector<Raised>& raised, bool wrote = false, bool blocked = false) {
  dannan::net::Writer out;
  out.bytes({reinterpret_cast<const uint8_t*>(reply.data()), reply.size()});
  out.u32(static_cast<uint32_t>(raised.size()));
  for (const auto& [db, event, key] : raised) {
    out.u64(db);
    out.string(event);
    out.string(key);
  }
  out.u8(static_cast<uint8_t>((wrote ? 1 : 0) | (blocked ? 2 : 0)));
  const auto bytes = out.take();
  return std::string(bytes.begin(), bytes.end());
}

// What a result holds; none for bytes that are not one.
std::optional<Result> decode_result(std::string_view bytes) {
  try {
    dannan::net::Reader in({reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size()});
    const auto reply = in.view_bytes(512ull * 1024 * 1024);
    Result out;
    out.reply.assign(reinterpret_cast<const char*>(reply.data()), reply.size());
    const uint32_t count = in.u32();
    if (count > 1u << 20) return std::nullopt;
    for (uint32_t i = 0; i < count; ++i) {
      const auto db = in.u64();
      auto event = in.string();
      auto key = in.string(512ull * 1024 * 1024);
      out.raised.emplace_back(static_cast<size_t>(db), std::move(event), std::move(key));
    }
    const uint8_t flags = in.u8();
    out.wrote = (flags & 1) != 0;
    out.blocked = (flags & 2) != 0;
    in.finish();
    return out;
  } catch (const dannan::net::DecodeError&) {
    return std::nullopt;
  }
}

// A batch's result: each member's, in order.
std::string encode_results(const std::vector<std::string>& results) {
  dannan::net::Writer out;
  out.u32(static_cast<uint32_t>(results.size()));
  for (const auto& result : results) out.bytes({reinterpret_cast<const uint8_t*>(result.data()), result.size()});
  const auto bytes = out.take();
  return std::string(bytes.begin(), bytes.end());
}

std::optional<std::vector<std::string>> decode_results(std::string_view bytes, size_t count) {
  try {
    dannan::net::Reader in({reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size()});
    if (in.u32() != count) return std::nullopt;
    std::vector<std::string> out;
    for (size_t i = 0; i < count; ++i) {
      const auto result = in.view_bytes(1024ull * 1024 * 1024);
      out.emplace_back(reinterpret_cast<const char*>(result.data()), result.size());
    }
    in.finish();
    return out;
  } catch (const dannan::net::DecodeError&) {
    return std::nullopt;
  }
}

// A reason as one line of an error reply.
std::string one_line(std::string text) {
  std::replace(text.begin(), text.end(), '\r', ' ');
  std::replace(text.begin(), text.end(), '\n', ' ');
  return text;
}

// One command's accept, timed as it ends, under the database's lock (declared
// after the lock is taken, so it ends first). A command answered here is told
// whole; one that waits (for its agreement, a majority's read or its keys)
// has the time kept with its wait, and is told when that ends.
struct LatencyRun {
  Database& database;
  const Session& session;
  const std::vector<std::string>& args;
  const Executed& executed;
  // What it answered; empty while it waits.
  const resp::Reply& reply;
  dannan::contract::TimePoint started;
  bool counted = true;
  bool error_counted = false;
  // What it pushed to its own connection (Call's).
  size_t pushed = 0;
  ~LatencyRun() DANNAN_NO_THREAD_SAFETY_ANALYSIS {
    if (!counted) return;
    const auto time = std::chrono::duration_cast<std::chrono::nanoseconds>(database.latency_now() - started);
    if (executed.wait && !executed.postponed)
      database.add_run_locked(*executed.wait, time);
    else
      database.ran_locked(session, args, time, reply.bytes(), error_counted, {session.request_bytes, (session.silent() ? 0 : reply.bytes().size()) + pushed});
  }
};

}  // namespace

Database::~Database() {
  if (_settings.agreements) _settings.agreements->close();
}

namespace {

// The settings' time source: a database without one cannot be made.
const dannan::contract::TimeSource& time_of(const DatabaseSettings& settings) {
  if (!settings.time) throw std::invalid_argument("a database needs a time source: commands are timed by it");
  return *settings.time;
}

// The settings' entropy: a database without one cannot be made.
dannan::crypto::Entropy& entropy_of(const DatabaseSettings& settings) {
  if (!settings.entropy) throw std::invalid_argument("a database needs an entropy source: random choices are drawn from it");
  return *settings.entropy;
}

// A seed for the database's own generator, drawn from `entropy`.
uint64_t seed_from(dannan::crypto::Entropy& entropy) {
  std::array<uint8_t, 8> bytes{};
  entropy.fill(bytes);
  uint64_t seed = 0;
  for (const auto byte : bytes) seed = (seed << 8) | byte;
  return seed;
}

}  // namespace

Database::Database(const dannan::contract::WallClock& wall, DatabaseSettings settings)
    : _wall(wall),
      _settings(std::move(settings)),
      _started_ms(wall.unix_ms()),
      _time(time_of(_settings)),
      _entropy(entropy_of(_settings)),
      _random(seed_from(_entropy)),
      _scripting(ScriptingNames{_settings.server_name, _settings.compatible_version, _settings.redis_version}) {
  // Every write commits by agreement (ruling 34): a database without the
  // cluster's agreements cannot be made.
  if (!_settings.agreements) throw std::invalid_argument("a database needs the cluster's agreements: every write commits by agreement");
  const size_t count = std::max<size_t>(1, _settings.databases);
  for (size_t i = 0; i < count; ++i) _dbs.push_back(std::make_unique<keyspace::Keyspace>(wall));
  // What CONFIG GET answers, in Valkey's names: no persistence of Valkey's
  // kind, nothing evicted (ruling 9's eviction comes later).
  _config = {{"databases", std::to_string(count)},
             {"maxmemory", "0"},
             {"maxmemory-policy", "noeviction"},
             {"notify-keyspace-events", ""},
             {"timeout", "0"},
             {"hz", "10"},
             {"save", ""},
             {"appendonly", "no"},
             {"proto-max-bulk-len", "536870912"},
             {"cluster-enabled", "no"},
             {"maxclients", "10000"},
             {"set-max-intset-entries", "512"},
             {"set-max-listpack-entries", "128"},
             {"set-max-listpack-value", "64"},
             {"hash-max-listpack-entries", "512"},
             {"hash-max-listpack-value", "64"},
             {"zset-max-listpack-entries", "128"},
             {"zset-max-listpack-value", "64"},
             {"list-max-listpack-size", "-2"},
             {"hll-sparse-max-bytes", "3000"},
             {"stream-node-max-entries", "100"},
             {"stream-node-max-bytes", "4096"},
             {"lua-time-limit", "5000"},
             {"busy-reply-threshold", "5000"},
             {"slowlog-log-slower-than", "10000"},
             {"slowlog-max-len", "128"},
             // Valkey 8.1's names for the same two, and its two other logs'.
             {"commandlog-execution-slower-than", "10000"},
             {"commandlog-slow-execution-max-len", "128"},
             {"commandlog-request-larger-than", "1048576"},
             {"commandlog-large-request-max-len", "128"},
             {"commandlog-reply-larger-than", "1048576"},
             {"commandlog-large-reply-max-len", "128"},
             {"latency-tracking", _settings.latency_tracking ? "yes" : "no"},
             {"latency-tracking-info-percentiles", "50 99 99.9"},
             // Mimir's own: how many damaged stored records are kept aside for
             // MIMIR DAMAGED, and how many bytes of each (0.3.0's design,
             // section 8). Bounds Redis has not, so settings.
             {"mimir-damaged-records-kept", std::to_string(damaged_records_kept)},
             {"mimir-damaged-record-bytes", std::to_string(damaged_record_bytes)},
             // How many operations a key's record holds at most: a protective
             // bound Redis has not (m4-write-rate 3.4), cluster-wide.
             {"mimir-max-applied", std::to_string(cluster::max_applied)}};
  _settings.agreements->keep_damaged(damaged_records_kept, damaged_record_bytes);
  dannan::contract::Lock lock(_mutex);
  bind_listeners();
  for (const std::string& line : _settings.users) {
    if (auto error = _acl.load_line(line)) throw std::invalid_argument("users: " + *error);
  }
  if (!set_notify_flags_locked(_settings.notify_keyspace_events))
    throw std::invalid_argument("notify keyspace events: not Valkey's letters: " + _settings.notify_keyspace_events);
  _settings.agreements->on_committed(
      [this](size_t db, const std::string& key, const std::string& version, const cluster::Record& record) { install_committed(db, key, version, record); });
}

void Database::welcome_locked(Session& session) {
  session.welcomed = true;
  // Known from its first moment, so it may be a REDIRECT's target before it
  // has run a command.
  _sessions.emplace(session.id, &session);
  session.user = "default";
  const Acl::User* user = _acl.find("default");
  session.authenticated = user && user->nopass && user->enabled;
}

std::optional<std::string> Database::acl_refusal_locked(Session& session, const std::vector<std::string>& args, std::string_view context, Denial* denial) {
  if (session.internal) return std::nullopt;
  const Acl::User* user = _acl.find(session.user);
  // A user deleted under a connection: it is being closed, and may do nothing.
  if (!user) {
    if (denial) *denial = Denial::command;
    return Acl::message(AclVerdict{Denial::command, 0}, session.user, args, false);
  }
  const AclVerdict verdict = Acl::check(*user, args);
  if (verdict.denial == Denial::none) return std::nullopt;
  if (denial) *denial = verdict.denial;
  AclDenials& denials = _speculating ? _called.denials : _denials;
  ++(verdict.denial == Denial::command ? denials.command : verdict.denial == Denial::key ? denials.key : denials.channel);
  std::string reason = verdict.denial == Denial::command ? "command" : verdict.denial == Denial::key ? "key" : "channel";
  std::string object = verdict.denial == Denial::command ? Acl::full_name(args) : args[verdict.position];
  _acl.log(std::move(reason), std::string(context), std::move(object), session.user, connection::client_line(session, _wall.unix_ms()), session.address,
           _wall.unix_ms());
  return Acl::message(verdict, session.user, args, false);
}

void Database::log_auth_failure_locked(Session& session, std::string_view username) {
  ++_denials.auth;
  _acl.log("auth", "toplevel", "AUTH", std::string(username), connection::client_line(session, _wall.unix_ms()), session.address, _wall.unix_ms());
}

void Call::notify(char cls, std::string_view event, std::string_view key) DANNAN_NO_THREAD_SAFETY_ANALYSIS { database.notify_locked(db, cls, event, key); }

void Call::looked_up(bool found) DANNAN_NO_THREAD_SAFETY_ANALYSIS { database.looked_up_locked(found ? 1 : 0, found ? 0 : 1); }

void Call::expired() DANNAN_NO_THREAD_SAFETY_ANALYSIS { database.expired_locked(); }

void Database::bind_listeners() {
  for (size_t i = 0; i < _dbs.size(); ++i) {
    keyspace::Keyspace::Listener listener;
    listener.expired = [this, i](std::string_view key) DANNAN_NO_THREAD_SAFETY_ANALYSIS {
      // Announced by every node whose view finds it, to its own subscribers,
      // in Valkey's order (before the miss of the read that found it).
      expired_locked();
      notify_locked(i, 'x', "expired", key);
      invalidate_locked(key, nullptr);
      if (!_writing_lookup) expire_by_agreement_locked(i, key);
    };
    listener.created = [this, i](std::string_view key) DANNAN_NO_THREAD_SAFETY_ANALYSIS {
      if (!_installing) notify_locked(i, 'n', "new", key);
    };
    _dbs[i]->set_listener(std::move(listener));
  }
}

bool Database::valid_notify_flags(std::string_view flags) { return parse_notify_flags(flags).has_value(); }

namespace {

// `into` from the setting `name`, when it is there and a number.
template <typename T>
void read_limit(const std::map<std::string, std::string>& config, const char* name, T& into) {
  const auto found = config.find(name);
  if (found == config.end()) return;
  if (const auto value = parse_integer(found->second)) into = static_cast<T>(*value);
}

}  // namespace

keyspace::Limits Database::limits_locked() {
  keyspace::Limits limits;
  read_limit(_config, "set-max-intset-entries", limits.set_max_intset_entries);
  read_limit(_config, "set-max-listpack-entries", limits.set_max_listpack_entries);
  read_limit(_config, "set-max-listpack-value", limits.set_max_listpack_value);
  read_limit(_config, "hash-max-listpack-entries", limits.hash_max_listpack_entries);
  read_limit(_config, "hash-max-listpack-value", limits.hash_max_listpack_value);
  read_limit(_config, "zset-max-listpack-entries", limits.zset_max_listpack_entries);
  read_limit(_config, "zset-max-listpack-value", limits.zset_max_listpack_value);
  read_limit(_config, "list-max-listpack-size", limits.list_max_listpack_size);
  read_limit(_config, "hll-sparse-max-bytes", limits.hll_sparse_max_bytes);
  read_limit(_config, "stream-node-max-entries", limits.stream_node_max_entries);
  read_limit(_config, "stream-node-max-bytes", limits.stream_node_max_bytes);
  return limits;
}

bool Database::cluster_setting(std::string_view name) noexcept {
  return std::find(std::begin(cluster_settings), std::end(cluster_settings), name) != std::end(cluster_settings);
}

std::string Database::setting_shown_locked(const std::string& name) {
  const std::string& value = config_locked().at(name);
  if (name != "notify-keyspace-events") return value;
  const auto flags = parse_notify_flags(value);
  return flags ? notify_flags_text(*flags) : value;
}

bool Database::set_notify_flags_locked(std::string_view text) {
  auto flags = parse_notify_flags(text);
  if (!flags) return false;
  // Speculatively, the setting changes only in its scratch copy; the classes
  // taken change when it commits.
  if (_scratch_config) {
    (*_scratch_config)["notify-keyspace-events"] = notify_flags_kept(*flags);
    return true;
  }
  _notify_flags = *flags;
  _config["notify-keyspace-events"] = notify_flags_text(*flags);
  return true;
}

void Database::notify_locked(size_t db, char cls, std::string_view event, std::string_view key) {
  if (!(_notify_flags & (notify_keyspace | notify_keyevent))) return;
  if (!(_notify_flags & notify_bit(cls))) return;
  _events.push_back(Event{db, std::string(event), std::string(key)});
}

void Database::look_up_keys(const Spec& spec, const std::vector<std::string>& args, size_t db) {
  if (!(_notify_flags & (notify_keyspace | notify_keyevent)) || !reads_its_keys(spec)) return;
  // MEMORY USAGE only measures its key: Valkey tells no miss of it.
  if (spec.name == "memory") return;
  keyspace::Keyspace& keys = _speculating && _scratches.count(db) ? *_scratches.at(db) : *_dbs[db];
  for (auto key : keys_of(spec, args)) {
    if (!keys.find(key)) notify_locked(db, 'm', "keymiss", key);
  }
}

namespace {

// The names a command reads, repeats kept, as Valkey counts its look-ups: a
// reader's keys, and of a writer what it answers or stores elsewhere. SORT's
// patterns name more, counted where it looks them up.
std::vector<std::string_view> names_read(const Spec& spec, const std::vector<std::string>& args) {
  // A script's keys are its calls' to read.
  if (has_flag(spec.flags, "noscript")) return {};
  const std::string_view name = spec.name;
  // It measures its key, which Valkey counts as no look-up.
  if (name == "memory") return {};
  const auto first = [&args] { return args.size() > 1 ? std::vector<std::string_view>{args[1]} : std::vector<std::string_view>{}; };
  const auto any_of = [&args](size_t from, std::initializer_list<std::string_view> options) {
    for (size_t i = from; i < args.size(); ++i)
      for (const auto option : options)
        if (iequals(args[i], option)) return true;
    return false;
  };
  if (has_flag(spec.flags, "readonly")) {
    auto keys = keys_of(spec, args);
    if (name == "xread") {
      const size_t count = keys.size();
      keys.reserve(2 * count);
      for (size_t i = 0; i < count; ++i) keys.push_back(keys[i]);
    }
    return keys;
  }
  if (!has_flag(spec.flags, "write")) return {};
  if (name == "set") return any_of(3, {"GET"}) ? first() : std::vector<std::string_view>{};
  if (name == "bitfield") return any_of(2, {"SET", "INCRBY"}) ? std::vector<std::string_view>{} : first();
  for (const std::string_view one : {"getex", "getdel", "getset", "copy", "sort", "xack", "xclaim", "xautoclaim", "georadius", "georadiusbymember"})
    if (name == one) return first();
  if (name == "pfmerge" || name == "xreadgroup") return keys_of(spec, args);
  for (const std::string_view storing :
       {"bitop", "sinterstore", "sunionstore", "sdiffstore", "zinterstore", "zunionstore", "zdiffstore", "zrangestore", "geosearchstore"}) {
    if (name != storing) continue;
    // The destination first, then what it is made from.
    auto keys = keys_of(spec, args);
    if (!keys.empty()) keys.erase(keys.begin());
    return keys;
  }
  return {};
}

}  // namespace

Database::LookUps Database::looked_up_by(const Spec& spec, const std::vector<std::string>& args, const keyspace::Keyspace& keys) {
  LookUps out;
  const bool group = spec.name == "xreadgroup";
  for (const auto key : names_read(spec, args)) {
    if (keys.contains(key)) {
      ++out.hits;
      continue;
    }
    ++out.misses;
    // Its check ends at the first stream that is not there.
    if (group) return out;
  }
  if (group) out.hits_if_answered = out.hits;
  return out;
}

void Database::count_look_ups_locked(const LookUps& look_ups, std::string_view reply) {
  if (look_ups.hits + look_ups.misses == 0) return;
  const bool failed = reply.starts_with('-');
  // Refused for its arguments, before it looked anything up; these few are
  // said of what was found.
  if (reply.starts_with("-ERR ") && !reply.starts_with("-ERR no such key") && !reply.starts_with("-ERR The specified keys must contain string values") &&
      !reply.starts_with("-ERR One or more scores"))
    return;
  looked_up_locked(look_ups.hits + (failed ? 0 : look_ups.hits_if_answered), look_ups.misses);
}

void Database::publish_events() {
  // A speculative run's events are its result's, published at its commit.
  if (_events.empty() || _speculating) return;
  // Taken first: a subscriber's push may not reach back here, but a
  // publication made now must not see events queued during it.
  std::vector<Event> events = std::move(_events);
  _events.clear();
  for (const auto& e : events) {
    const std::string db = std::to_string(e.db);
    // An expiry or a miss is this node's view's own: every node raises it for
    // its own subscribers. A write's events are raised by the node that
    // committed it and carried to every node (the cluster's fan-out).
    const bool own = e.event == "expired" || e.event == "keymiss";
    const auto send = [this, own](const std::string& channel, const std::string& message) DANNAN_NO_THREAD_SAFETY_ANALYSIS {
      if (own)
        _pubsub.deliver(PubSub::Kind::channel, channel, message);
      else
        _pubsub.publish(channel, message);
    };
    if (_notify_flags & notify_keyspace) send("__keyspace@" + db + "__:" + e.key, e.event);
    if (_notify_flags & notify_keyevent) send("__keyevent@" + db + "__:" + e.event, e.key);
  }
}

std::string Database::timeout_reply(resp::Protocol protocol, bool null_bulk) {
  resp::Reply reply(protocol);
  if (null_bulk)
    reply.null();
  else
    reply.null_array();
  return reply.take();
}

Executed Database::execute(Session& session, const std::vector<std::string>& args, std::string& out, Wake wake) {
  const size_t before = out.size();
  session.replied = 0;
  // CLIENT REPLY: OFF drops every reply; SKIP drops the reply of the command
  // after the one that set it. Read without the lock: only this connection's
  // own commands change them. A reply given later (by agreement) is silenced
  // as one given now.
  if (session.silent() && wake) {
    auto given = std::move(wake);
    wake = [given = std::move(given)](std::string reply) { given(reply.empty() ? std::move(reply) : std::string()); };
  }
  Executed executed = execute_one(session, args, out, std::move(wake));
  if (session.silent()) out.resize(before);
  // A command held to be run again spends nothing meant for the next command:
  // it is still that command when it runs.
  if (executed.postponed) return executed;
  session.reply_skip = false;
  if (session.reply_skip_next) {
    session.reply_skip = true;
    session.reply_skip_next = false;
  }
  // CLIENT CACHING is for the next command: spent by any but CLIENT's own,
  // and kept through a transaction until its EXEC.
  if (!session.in_multi && !args.empty() && !iequals(args[0], "client")) session.tracking.caching = false;
  return executed;
}

void Database::monitor_locked(Session& session) {
  session.monitoring = true;
  _monitors[session.id] = &session;
}

void Database::pause_locked(uint64_t until_ms, bool all) {
  const bool active = _pause_until_ms > _wall.unix_ms();
  _pause_all = all || (active && _pause_all);
  _pause_until_ms = std::max(active ? _pause_until_ms : 0, until_ms);
}

void Database::unpause_locked() {
  _pause_until_ms = 0;
  _pause_all = false;
  std::vector<uint64_t> held;
  for (const auto& [id, waiter] : _waiters)
    if (waiter.postponed) held.push_back(id);
  for (uint64_t id : held) {
    _released.emplace_back(std::move(_waiters.at(id).wake), std::string());
    forget_waiter(id, nullptr);
  }
}

bool Database::paused_locked(const Spec& spec, const Session& session) {
  if (_pause_until_ms == 0) return false;
  if (_wall.unix_ms() >= _pause_until_ms) {
    _pause_until_ms = 0;
    return false;
  }
  if (_pause_all) return true;
  // A write pause holds what writes or may replicate: EXEC when its queue
  // does.
  const auto writes = [](const Spec& s) { return has_flag(s.flags, "write") || has_flag(s.flags, "may_replicate"); };
  if (writes(spec)) return true;
  if (spec.name == "exec") {
    for (const auto& queued : session.queued) {
      const Spec* each = find_spec(queued[0]);
      if (each && writes(*each)) return true;
    }
  }
  return false;
}

bool Database::unblock_locked(int64_t client, bool error) {
  for (auto& [id, waiter] : _waiters) {
    // A write waiting for its agreement is not blocked: it is answered by its
    // commit. A blocking pop parked on its keys is, unless an attempt of it is
    // in flight, whose outcome it then waits for.
    const bool parked = waiter.blocked && !waiter.in_flight;
    if ((waiter.proposal && !parked) || !waiter.session || waiter.session->id != client || waiter.postponed) continue;
    std::string bytes;
    if (error) {
      resp::Reply reply(waiter.session->protocol);
      reply.error("UNBLOCKED client unblocked via CLIENT UNBLOCK");
      bytes = reply.take();
    } else {
      bytes = timeout_reply(waiter.session->protocol, waiter.null_bulk);
    }
    _released.emplace_back(std::move(waiter.wake), bytes);
    forget_waiter(id, &bytes);
    return true;
  }
  return false;
}

namespace {

// Whether argument `i` of `args` is a secret, by the command table's mark.
bool redacted(const std::vector<std::string>& args, size_t i) {
  const Spec* spec = find_spec(args[0]);
  return spec && spec->secret && spec->secret(args, i);
}

}  // namespace

void Database::LatencyHistogram::add(uint64_t ns) {
  size_t step = 0;
  while (step + 1 < latency_steps && ns > latency_step_ns(step)) ++step;
  ++calls;
  ++steps[step];
  // Each doubling is 128 buckets, as an HDR histogram of two digits has them.
  const int shift = std::max(0, static_cast<int>(std::bit_width(ns)) - 8);
  ++fine[(((ns >> shift) + 1) << shift) - 1];
}

void Database::LatencyHistogram::merge(const LatencyHistogram& other) {
  calls += other.calls;
  for (size_t step = 0; step < latency_steps; ++step) steps[step] += other.steps[step];
  for (const auto& [ns, runs] : other.fine) fine[ns] += runs;
}

uint64_t Database::LatencyHistogram::percentile(double percent) const {
  const uint64_t wanted = std::max<uint64_t>(1, static_cast<uint64_t>(percent / 100 * static_cast<double>(calls) + 0.5));
  uint64_t seen = 0;
  for (const auto& [ns, runs] : fine) {
    seen += runs;
    if (seen < wanted) continue;
    if (percent > 0) return ns;
    // The shortest run, as the least its bucket holds.
    const int shift = std::max(0, static_cast<int>(std::bit_width(ns)) - 8);
    return (ns >> shift) << shift;
  }
  return 0;
}

void Database::refused_locked(const std::vector<std::string>& args, std::string_view reply) {
  CommandStats& stats = _speculating ? _called.stats : _stats;
  // A container named without its subcommand is refused by its own name.
  if (!args.empty() && (Acl::known(args) || (args.size() == 1 && find_spec(args[0])))) stats.rejected(Acl::full_name(args));
  stats.error(reply);
}

namespace {
// Each command log's threshold (off below zero, everything at zero) and length,
// in LogType's order.
struct LogSettings {
  const char* threshold;
  const char* length;
};
constexpr std::array<LogSettings, log_types> log_settings{{{"slowlog-log-slower-than", "slowlog-max-len"},
                                                           {"commandlog-request-larger-than", "commandlog-large-request-max-len"},
                                                           {"commandlog-reply-larger-than", "commandlog-large-reply-max-len"}}};
}  // namespace

size_t Database::log_length_locked(LogType type) const {
  const auto found = _config.find(log_settings[static_cast<size_t>(type)].length);
  const auto length = found == _config.end() ? std::nullopt : parse_integer(found->second);
  return length && *length > 0 ? static_cast<size_t>(*length) : 0;
}

void Database::ran_locked(const Session& session, const std::vector<std::string>& args, std::chrono::nanoseconds time, std::string_view reply,
                          bool error_counted, Sizes sizes) {
  if (args.empty()) return;
  const std::string name = Acl::full_name(args);
  const bool failed = !reply.empty() && reply.front() == '-';
  // A container's handler checks its subcommand, which Valkey does before a
  // command is run.
  if (failed && (!Acl::known(args) || (name.find('|') != std::string::npos && reply == "-ERR wrong number of arguments for '" + name + "' command\r\n")))
    return refused_locked(args, reply);
  const auto setting = [this](const char* key) {
    const auto found = _config.find(key);
    return found == _config.end() ? std::string_view() : std::string_view(found->second);
  };
  // What a speculating handler calls is kept with that run.
  Called* const held = _speculating ? &_called : nullptr;
  CommandStats& stats = held ? held->stats : _stats;
  stats.ran(name, static_cast<uint64_t>(time.count() / 1000));
  if (failed) stats.failed(name);
  if (failed && !error_counted) stats.error(reply);
  if (setting("latency-tracking") == "yes") {
    // Valkey's bounds: a run is at least 1,024 ns and at most a second.
    (held ? held->latency : _latency)[name].add(static_cast<uint64_t>(std::clamp<int64_t>(time.count(), 1024, 1'000'000'000)));
  }
  // The command logs. EXEC asks not to be logged, as each command it ran was.
  const Spec* spec = find_spec(args[0]);
  if (!spec || spec->flags.find("skip_slowlog") != std::string_view::npos) return;
  const std::array<uint64_t, log_types> measured{static_cast<uint64_t>(std::max<int64_t>(time.count(), 0) / 1000), sizes.request, sizes.reply};
  std::array<size_t, log_types> lengths{};
  for (size_t i = 0; i < log_types; ++i) {
    const auto threshold = parse_integer(setting(log_settings[i].threshold));
    if (threshold && *threshold >= 0 && measured[i] >= static_cast<uint64_t>(*threshold)) lengths[i] = log_length_locked(static_cast<LogType>(i));
  }
  if (std::all_of(lengths.begin(), lengths.end(), [](size_t length) { return length == 0; })) return;
  CommandLog::Entry entry{0, _wall.unix_ms() / 1000, 0, CommandLog::kept(args), session.address, session.name, args.size()};
  // A secret is logged as MONITOR shows it; the place that stands for the
  // arguments cut off is no argument.
  const bool cut = args.size() > entry.args.size();
  for (size_t i = 0; i + (cut ? 1 : 0) < entry.args.size(); ++i)
    if (redacted(args, i)) entry.args[i] = "(redacted)";
  for (size_t i = 0; i < log_types; ++i) {
    if (lengths[i] == 0) continue;
    entry.value = measured[i];
    if (!held) {
      _logs[i].add(entry, lengths[i]);
      continue;
    }
    held->logged[i].push_back(entry);
    while (held->logged[i].size() > lengths[i]) held->logged[i].pop_front();
  }
}

void Database::add_run_locked(uint64_t wait, std::chrono::nanoseconds time) {
  const auto found = _waiters.find(wait);
  if (found == _waiters.end()) return;
  found->second.timed = true;
  found->second.ran += time;
}

void Database::feed_monitors(const Session& session, const Spec& spec, const std::vector<std::string>& args, size_t db) {
  if (_monitors.empty() || _speculating) return;
  // Valkey shows neither administrative commands nor those that ask not to be.
  if (spec.flags.find("admin") != std::string_view::npos || spec.flags.find("skip_monitor") != std::string_view::npos) return;
  const uint64_t now = _wall.unix_ms();
  std::string line = std::to_string(now / 1000) + ".";
  const std::string micros = std::to_string((now % 1000) * 1000);
  line += std::string(6 - micros.size(), '0') + micros;
  line += " [" + std::to_string(db) + " " + (session.scripted ? std::string("lua") : session.address) + "]";
  for (size_t i = 0; i < args.size(); ++i) {
    line += ' ';
    if (redacted(args, i))
      line += "\"(redacted)\"";
    else
      quote_into(line, args[i]);
  }
  for (const auto& [id, monitor] : _monitors) {
    if (!monitor->push) continue;
    resp::Reply reply(monitor->protocol);
    reply.simple(line);
    monitor->push(reply.take());
  }
}

void Database::track_on_locked(Session& session) {
  if (!session.tracking.bcast) return;
  for (const auto& prefix : session.tracking.prefixes) _prefixes[prefix].insert(session.id);
}

void Database::track_off_locked(Session& session) {
  for (const auto& prefix : session.tracking.prefixes) {
    auto found = _prefixes.find(prefix);
    if (found == _prefixes.end()) continue;
    found->second.erase(session.id);
    if (found->second.empty()) _prefixes.erase(found);
  }
  // The keys it read stay in the table until they change, as Valkey's do; a
  // connection no longer tracking is passed over then.
  session.tracking = Session::Tracking{};
}

void Database::track_reads_locked(Session& tracker, const Spec& spec, const std::vector<std::string>& args) {
  const auto& t = tracker.tracking;
  if (!t.on || t.bcast || _speculating) return;
  // A read-only script is not tracked itself, only the commands it runs.
  if (!has_flag(spec.flags, "readonly") || spec.name == "eval_ro" || spec.name == "evalsha_ro" || spec.name == "fcall_ro") return;
  if ((t.optin && !t.caching) || (t.optout && t.caching)) return;
  for (const auto& [position, flags] : Acl::keys_with_flags(args)) _tracked[args[position]].insert(tracker.id);
}

void Database::invalidate_locked(std::string_view key, const Session* modifier) {
  const int64_t by = modifier ? modifier->id : 0;
  for (const auto& [prefix, ids] : _prefixes) {
    if (key.substr(0, prefix.size()) != prefix) continue;
    auto [it, inserted] = _broadcast[prefix].emplace(std::string(key), by);
    // Changed by more than one connection: NOLOOP keeps it from none.
    if (!inserted && it->second != by) it->second = 0;
  }
  auto found = _tracked.find(std::string(key));
  if (found == _tracked.end()) return;
  const std::set<int64_t> readers = std::move(found->second);
  _tracked.erase(found);
  for (int64_t id : readers) {
    auto session = _sessions.find(id);
    if (session == _sessions.end()) continue;
    Session& target = *session->second;
    if (!target.tracking.on || target.tracking.bcast) continue;
    if (target.tracking.noloop && &target == modifier) continue;
    if (&target == _current) {
      _own_invalidations.emplace_back(std::string(key));
    } else {
      const std::vector<std::string> keys{std::string(key)};
      deliver_locked(target, &keys, nullptr);
    }
  }
}

void Database::invalidate_all_locked() {
  for (const auto& [id, session] : _sessions) {
    if (!session->tracking.on) continue;
    if (session == _current)
      _own_invalidations.emplace_back(std::nullopt);
    else
      deliver_locked(*session, nullptr, nullptr);
  }
  _tracked.clear();
}

void Database::flush_tracking_locked(std::string* out) {
  if (_current && out) {
    auto own = std::move(_own_invalidations);
    for (const auto& key : own) {
      if (key) {
        const std::vector<std::string> keys{*key};
        deliver_locked(*_current, &keys, out);
      } else {
        deliver_locked(*_current, nullptr, out);
      }
    }
  }
  _own_invalidations.clear();
  if (_broadcast.empty()) return;
  auto pending = std::move(_broadcast);
  _broadcast.clear();
  // One message per prefix, in the prefixes' order, as Valkey sends them.
  for (const auto& [prefix, keys] : pending) {
    auto clients = _prefixes.find(prefix);
    if (clients == _prefixes.end()) continue;
    for (int64_t id : clients->second) {
      auto session = _sessions.find(id);
      if (session == _sessions.end() || !session->second->tracking.on) continue;
      std::vector<std::string> list;
      for (const auto& [key, by] : keys)
        if (!(session->second->tracking.noloop && by == id)) list.push_back(key);
      if (!list.empty()) deliver_locked(*session->second, &list, out);
    }
  }
}

void Database::deliver_locked(Session& tracker, const std::vector<std::string>* keys, std::string* out) {
  Session* const current = _current;
  const auto emit = [&](Session& target, std::string bytes) {
    if (out && &target == current)
      out->append(bytes);
    else if (target.push)
      target.push(std::move(bytes));
  };
  Session* target = &tracker;
  bool redirected = false;
  if (tracker.tracking.redirect != 0) {
    auto found = _sessions.find(tracker.tracking.redirect);
    if (found == _sessions.end()) {
      // The connection it redirects to has gone: told so, in RESP3.
      tracker.tracking.broken = true;
      if (tracker.protocol == resp::Protocol::resp3) {
        resp::Reply reply(resp::Protocol::resp3);
        reply.push(2);
        reply.bulk("tracking-redir-broken");
        reply.integer(tracker.tracking.redirect);
        emit(tracker, reply.take());
      }
      return;
    }
    target = found->second;
    redirected = true;
  }
  resp::Reply reply(target->protocol);
  if (target->protocol == resp::Protocol::resp3) {
    reply.push(2);
    reply.bulk("invalidate");
  } else if (redirected && (target->subscriptions > 0 || target->shard_subscriptions > 0)) {
    // RESP2 has no push: a redirected connection in Pub/Sub mode is told as
    // a message on __redis__:invalidate.
    reply.array(3);
    reply.bulk("message");
    reply.bulk("__redis__:invalidate");
  } else {
    return;
  }
  if (keys) {
    reply.array(keys->size());
    for (const auto& key : *keys) reply.bulk(key);
  } else {
    // A flush: null, in the tracking connection's own protocol.
    reply.raw(tracker.protocol == resp::Protocol::resp3 ? "_\r\n" : "$-1\r\n");
  }
  emit(*target, reply.take());
}

Executed Database::execute_one(Session& session, const std::vector<std::string>& args, std::string& out, Wake wake) {
  Executed executed;
  resp::Reply reply(session.protocol);
  if (args.empty()) return executed;
  const Spec* spec = find_spec(args[0]);
  // A command refused before it runs fails a transaction being queued.
  if (!spec) {
    session.multi_failed = session.multi_failed || session.in_multi;
    reply.error(unknown_command(args));
    out.append(reply.bytes());
    dannan::contract::Lock lock(_mutex);
    refused_locked(args, reply.bytes());
    return executed;
  }
  const int count = static_cast<int>(args.size());
  if ((spec->arity > 0 && count != spec->arity) || (spec->arity < 0 && count < -spec->arity)) {
    session.multi_failed = session.multi_failed || session.in_multi;
    reply.error("ERR wrong number of arguments for '" + std::string(spec->name) + "' command");
    out.append(reply.bytes());
    dannan::contract::Lock lock(_mutex);
    refused_locked(args, reply.bytes());
    return executed;
  }
  Woken woken;
  {
    // A write by agreement is proposed once the lock is let go: the change runs
    // under the lock, from the agreement's own thread.
    AfterUnlock after;
    dannan::contract::Lock lock(_mutex);
    if (!session.internal) {
      if (!session.welcomed) welcome_locked(session);
      _sessions.emplace(session.id, &session);
    }
    _current = &session;
    _own_invalidations.clear();
    session.last_ms = _wall.unix_ms();
    session.last_command = Acl::full_name(args);
    // Valkey's order: authentication, then a transaction's own refusals, then
    // ACL; each refusal before queueing fails the transaction.
    const bool no_auth = spec->flags.find("no_auth") != std::string_view::npos;
    if (!no_auth && !session.internal && !session.authenticated && _acl.auth_required()) {
      session.multi_failed = session.multi_failed || session.in_multi;
      reply.error("NOAUTH Authentication required.");
      refused_locked(args, reply.bytes());
      out.append(reply.bytes());
      return executed;
    }
    // Inside a transaction MULTI and WATCH are refused, and the refusal aborts
    // the EXEC, as Valkey 8 has it (the differential gate's finding).
    if (session.in_multi && (spec->name == "multi" || spec->name == "watch" || has_flag(spec->flags, "no_multi"))) {
      session.multi_failed = true;
      reply.error("ERR Command not allowed inside a transaction");
      refused_locked(args, reply.bytes());
      out.append(reply.bytes());
      return executed;
    }
    if (auto refused = acl_refusal_locked(session, args, session.in_multi ? "multi" : "toplevel")) {
      session.multi_failed = session.multi_failed || session.in_multi;
      reply.error("NOPERM " + *refused);
      refused_locked(args, reply.bytes());
      out.append(reply.bytes());
      return executed;
    }
    // CLIENT PAUSE holds the command, unrun, until the pause ends; a caller
    // that cannot wait has it run at once.
    if (wake && !session.internal && paused_locked(*spec, session)) {
      const uint64_t id = _next_wait++;
      _waiters.emplace(id, Waiter{&session, args, {}, false, std::move(wake), true});
      const uint64_t now = _wall.unix_ms();
      executed.wait = id;
      executed.wait_seconds = std::max(0.001, static_cast<double>(_pause_until_ms - std::min(now, _pause_until_ms)) / 1000.0);
      executed.postponed = true;
      return executed;
    }
    // Between MULTI and EXEC a command is queued, but for those that steer the
    // transaction itself.
    if (session.in_multi && spec->name != "exec" && spec->name != "discard" && spec->name != "quit" && spec->name != "reset") {
      session.queued.push_back(args);
      reply.simple("QUEUED");
      out.append(reply.bytes());
      return executed;
    }
    // A RESP2 connection with subscriptions takes only the pub/sub commands,
    // PING, QUIT and RESET, as Valkey's subscribed mode does; RESP3 takes all.
    if (session.protocol == resp::Protocol::resp2 && (session.subscriptions > 0 || session.shard_subscriptions > 0) && !spec_allowed_subscribed(spec->name)) {
      reply.error("ERR Can't execute '" + std::string(spec->name) +
                  "': only (P|S)SUBSCRIBE / (P|S)UNSUBSCRIBE / PING / QUIT / RESET are allowed in this context");
      refused_locked(args, reply.bytes());
      out.append(reply.bytes());
      return executed;
    }
    _touched.clear();
    ++session.commands;
    // Its run is timed from here, its refusals past, as Valkey times a command
    // it calls; one held to run again is counted when it does.
    LatencyRun timed{*this, session, args, executed, reply, _time.now()};
    // The database the command ran in, before it may change it (SELECT).
    const size_t db = session.db;
    // Every write naming a key commits by agreement, on every node, a
    // cluster of one included (ruling 34; no single-node path); the
    // connection waits for it. Keyless writes (CONFIG, SCRIPT FLUSH) hold this
    // node's own state and run here, as reads run on this node's view.
    {
      if (auto refused = cluster_refusal_locked(*spec, args, session)) {
        if (spec->name == "exec") {
          session.in_multi = false;
          session.multi_failed = false;
          session.queued.clear();
          unwatch_locked(session);
        }
        reply.error(*refused);
        timed.counted = false;
        refused_locked(args, reply.bytes());
        out.append(reply.bytes());
        return executed;
      }
      // ACL SETUSER and DELUSER change the users, FUNCTION's changes the
      // libraries, and CONFIG SET of a cluster-wide setting the settings,
      // which are cluster state: by agreement on their one register each
      // (rulings 27 and 39; the maintainer, 2026-11-23).
      const bool users = changes_users(args);
      const bool settings = !users && changes_config(args);
      if (users || settings || changes_functions(args)) {
        if (!wake) {
          reply.error("ERR this write needs a connection that can wait for its agreement");
          out.append(reply.bytes());
          return executed;
        }
        feed_monitors(session, *spec, args, db);
        auto proposal = std::make_shared<Proposal>();
        proposal->acl = users;
        proposal->config = settings;
        proposal->functions = !users && !settings;
        proposal->wait = _next_wait++;
        proposal->session = session;
        proposal->spec = spec;
        proposal->args = args;
        proposal->db = system_db;
        proposal->key = users ? acl_key : settings ? config_key : functions_key;
        begin(*proposal);
        _waiters.emplace(proposal->wait, Waiter{&session, args, {}, false, std::move(wake), false, true});
        executed.wait = proposal->wait;
        executed.wait_seconds = 0;
        after.fn = [this, proposal] { propose(proposal); };
        return executed;
      }
      // Scripts are shared with the cluster on the register of their SHA
      // (ruling 39): SCRIPT LOAD by agreement, an EVAL's in the background.
      // SCRIPT FLUSH empties this node's cache only.
      if (iequals(args[0], "script") && args.size() == 3 && iequals(args[1], "load")) {
        if (!wake) {
          reply.error("ERR this write needs a connection that can wait for its agreement");
          out.append(reply.bytes());
          return executed;
        }
        feed_monitors(session, *spec, args, db);
        auto proposal = std::make_shared<Proposal>();
        proposal->script = true;
        proposal->wait = _next_wait++;
        proposal->session = session;
        proposal->spec = spec;
        proposal->args = args;
        proposal->db = system_db;
        proposal->key = "script:" + sha1_hex(args[2]);
        begin(*proposal);
        _shared_scripts.insert(sha1_hex(args[2]));
        _waiters.emplace(proposal->wait, Waiter{&session, args, {}, false, std::move(wake), false, true});
        executed.wait = proposal->wait;
        executed.wait_seconds = 0;
        after.fn = [this, proposal] { propose(proposal); };
        return executed;
      }
      if (iequals(args[0], "script") && args.size() >= 2 && iequals(args[1], "flush")) {
        _scripts_flushed_ms = _wall.unix_ms();
        _shared_scripts.clear();
      }
      if (spec->name == "eval" || spec->name == "eval_ro") share_script_locked(args[1]);
      // An EVALSHA whose script this node has not seen looks for it in the
      // cluster first, then runs again.
      if ((spec->name == "evalsha" || spec->name == "evalsha_ro") && wake) {
        const std::string sha = lower(args[1]);
        if (session.script_looked_up == sha) {
          session.script_looked_up.clear();
        } else if (!_scripting.body(sha)) {
          const uint64_t id = _next_wait++;
          _waiters.emplace(id, Waiter{&session, args, {}, false, std::move(wake), true});
          executed.wait = id;
          executed.wait_seconds = 0;
          executed.postponed = true;
          timed.counted = false;
          after.fn = [this, id, sha] { find_script(id, sha); };
          return executed;
        }
      }
      // A subscription whose names the other nodes do not yet route here waits
      // until they do (the fan-out's push acknowledged, or its deadline), then
      // runs again: its confirmation then promises what Valkey's does, that a
      // PUBLISH made after it, on any node, reaches it.
      if ((spec->name == "subscribe" || spec->name == "psubscribe" || spec->name == "ssubscribe") && wake && session.push && !session.in_multi) {
        if (session.subscribe_routed) {
          session.subscribe_routed = false;
        } else {
          const auto kind = spec->name == "psubscribe" ? PubSub::Kind::pattern : spec->name == "ssubscribe" ? PubSub::Kind::shard : PubSub::Kind::channel;
          const std::vector<std::string> names(args.begin() + 1, args.end());
          const uint64_t id = _next_wait++;
          // The fan-out answers later, under this lock's wait: the waiter is
          // in place before its answer can look for it.
          if (!_pubsub.prepare(kind, names, [this, id] { subscribe_routed(id); })) {
            _waiters.emplace(id, Waiter{&session, args, {}, false, std::move(wake), true});
            executed.wait = id;
            executed.wait_seconds = 0;
            executed.postponed = true;
            timed.counted = false;
            return executed;
          }
        }
      }
      auto keys = spec->find_keys ? spec->find_keys(args) : keys_of(*spec, args);
      // WATCH reads each key's write count from a majority (ruling 5's strict
      // read), so the EXEC's agreement can tell whether anything wrote it.
      if (spec->name == "watch" && !session.in_multi && wake) {
        const uint64_t wait = _next_wait++;
        _waiters.emplace(wait, Waiter{&session, args, {}, false, std::move(wake), false, true});
        executed.wait = wait;
        std::vector<std::string> named(args.begin() + 1, args.end());
        after.fn = [this, wait, db, named = std::move(named)]() mutable { watch_strictly(wait, db, std::move(named)); };
        return executed;
      }
      // While this node catches up its view lacks keys the cluster holds, so
      // no read is answered from it: one naming its keys is confirmed as a
      // strict connection's is, and any other refused. A slot whose stored
      // records did not all decode is the same for its own keys alone.
      const bool partial = !view_whole_locked();
      bool unsettled = false;
      for (const auto key : keys) unsettled = unsettled || !key_settled_locked(key);
      const bool names_its_keys =
          !keys.empty() && ((!has_flag(spec->flags, "write") && reads_its_keys(*spec)) || sort_only_reads(*spec, args) || (partial && read_only_script(*spec)));
      if (partial) {
        const bool exec_reads = spec->name == "exec" && session.in_multi && !session.multi_failed && exec_only_reads_locked(session);
        if (exec_reads || reads_unnamed_keys(*spec, args) || (names_its_keys && unsettled && !wake)) {
          if (exec_reads) {
            session.in_multi = false;
            session.queued.clear();
            unwatch_locked(session);
          }
          reply.error(loading_refusal_locked());
          out.append(reply.bytes());
          return executed;
        }
      }
      // A strict connection's read (ruling 37) is confirmed with a majority
      // first; a read naming no key (DBSIZE, SCAN) is served plain.
      if ((session.strict || unsettled) && wake && !session.in_multi && names_its_keys) {
        const uint64_t wait = _next_wait++;
        Waiter waiter{&session, args, {}, false, std::move(wake), false, true};
        waiter.in_flight = true;
        _waiters.emplace(wait, std::move(waiter));
        executed.wait = wait;
        // A blocking read's timeout counts from now, not from its confirming.
        if (has_flag(spec->flags, "blocking")) executed.wait_seconds = blocking_locked(*spec, args, session, db).seconds;
        std::vector<Agreements::Name> named;
        for (const auto key : keys) named.push_back({db, std::string(key)});
        after.fn = [this, wait, db, named = std::move(named), args]() mutable { read_strictly(wait, db, std::move(named), args); };
        return executed;
      }
      // An EXEC that only reads, its watches read from a majority: no
      // agreement compares them, so each watched key is read from a majority
      // again, and the EXEC answers only if every one holds the write the
      // WATCH saw, here as on the majority (read_strictly).
      if (spec->name == "exec" && wake && session.in_multi && !session.multi_failed && !session.watched_serials.empty() && !exec_key_locked(session).writes) {
        const uint64_t wait = _next_wait++;
        Waiter waiter{&session, args, {}, false, std::move(wake), false, true};
        waiter.in_flight = true;
        _waiters.emplace(wait, std::move(waiter));
        executed.wait = wait;
        std::vector<Agreements::Name> named;
        for (const auto& [watched, serial] : session.watched_serials) {
          const auto [in, key] = unscoped(watched);
          named.push_back({in, std::string(key)});
        }
        after.fn = [this, wait, db, named = std::move(named), args]() mutable { read_strictly(wait, db, std::move(named), args); };
        return executed;
      }
      // A write commits by agreement on every key it names, an EXEC that
      // writes on every key its queue and watches name, and a script on the
      // keys it declares (ruling 36). A write naming no key (CONFIG, SCRIPT
      // FLUSH, a flush of an empty view), a script declaring none, and an
      // EXEC that only reads run here.
      const bool script = spec->name == "eval" || spec->name == "evalsha" || spec->name == "fcall";
      const bool exec = spec->name == "exec" && session.in_multi && !session.multi_failed && exec_key_locked(session).writes;
      std::vector<Agreements::Name> names;
      // MIGRATE runs here: it reads what it moves, and each key it moved is
      // removed by agreement once the target has it (finish_migrate).
      // SORT without STORE only reads (its BY and GET read other keys), and
      // runs here as reads do.
      const bool sort_reads = sort_only_reads(*spec, args);
      if (spec->name != "migrate" && !sort_reads && (exec || has_flag(spec->flags, "write") || (script && !keys.empty())))
        names = names_locked(*spec, args, session, db);
      if (!names.empty()) {
        if (!wake && has_flag(spec->flags, "blocking")) {
          // Nowhere to wait: with nothing to take in this node's view, the
          // timeout's answer at once, as Valkey answers where it cannot block.
          bool empty = true;
          for (const auto& named : names) empty = empty && !_dbs[named.db]->contains(named.key);
          if (empty) {
            const auto blocking = blocking_locked(*spec, args, session, db);
            reply.raw(timeout_reply(session.protocol, blocking.null_bulk));
            out.append(reply.bytes());
            return executed;
          }
        }
        if (!wake) {
          reply.error("ERR this write needs a connection that can wait for its agreement");
          out.append(reply.bytes());
          return executed;
        }
        look_up_keys(*spec, args, db);
        feed_monitors(session, *spec, args, db);
        // An expired key is found here, as Valkey's write finds it: its
        // "expired" is this node's to announce, once, before the write's own.
        // The write's own agreement takes it out of the record.
        _writing_lookup = true;
        for (const auto& named : names) _dbs[named.db]->find(named.key);
        _writing_lookup = false;
        publish_events();
        auto proposal = std::make_shared<Proposal>();
        proposal->wait = _next_wait++;
        proposal->session = session;
        proposal->spec = spec;
        proposal->args = args;
        proposal->db = db;
        proposal->key = names.front().key;
        // One key in this database: a change of one register; otherwise a
        // change of several at once.
        if (names.size() > 1 || names.front().db != db) proposal->names = names;
        if (exec) {
          // The transaction is the agreement's now: this connection's ends.
          session.in_multi = false;
          session.multi_failed = false;
          session.queued.clear();
          unwatch_locked(session);
        }
        begin(*proposal);
        Waiter waiter{&session, args, {}, false, std::move(wake), false, true};
        executed.wait_seconds = 0;
        if (!exec && has_flag(spec->flags, "blocking")) {
          // A blocking pop waits on its keys with its own timeout; while an
          // attempt is proposed a timeout waits for it.
          const auto blocking = blocking_locked(*spec, args, session, db);
          if (!blocking.error.empty()) {
            reply.error(blocking.error);
            out.append(reply.bytes());
            return executed;
          }
          for (const auto& named : names) waiter.keys.push_back(scoped(named.db, named.key));
          waiter.null_bulk = blocking.null_bulk;
          waiter.blocked = proposal;
          waiter.in_flight = true;
          for (const auto& key : waiter.keys) _waiting_on[key].push_back(proposal->wait);
          executed.wait_seconds = blocking.seconds;
        }
        // Plain writes of one key go in batches (m4-write-rate 3.2); not yet a
        // transaction, a script, a blocking pop, or what names more than its key.
        proposal->batched = !exec && !waiter.blocked && proposal->names.empty() && !unbatched(spec->name);
        proposal->seen = versions_of_locked(*proposal);
        _waiters.emplace(proposal->wait, std::move(waiter));
        executed.wait = proposal->wait;
        after.fn = [this, proposal] { propose(proposal); };
        return executed;
      }
    }
    Call call{session, *this, *_dbs[db], reply, args};
    call.db = db;
    look_up_keys(*spec, args, db);
    feed_monitors(session, *spec, args, db);
    const LookUps look_ups = looked_up_by(*spec, args, call.keys);
    try {
      spec->handler(call);
    } catch (const CommandError& e) {
      // A handler refuses before it changes anything; what it wrote is dropped.
      call.blocked = false;
      reply = resp::Reply(session.protocol);
      reply.error(e.what());
    }
    count_look_ups_locked(look_ups, reply.bytes());
    timed.error_counted = call.error_counted;
    timed.pushed = call.pushed;
    for (auto& released : _released) woken.push_back(std::move(released));
    _released.clear();
    if (call.migrate) {
      // MIGRATE's talk with its target is its connection's, off the lock; a
      // caller that cannot wait for it is refused.
      if (wake) {
        executed.migrate = std::move(call.migrate);
        publish_events();
        flush_tracking_locked(&out);
      } else {
        reply.error("ERR MIGRATE needs a connection that can wait for its target");
        out.append(reply.bytes());
      }
      for (auto& [wake_one, bytes] : woken) wake_one(std::move(bytes));
      return executed;
    }
    if (call.blocked) {
      if (wake) {
        const uint64_t id = _next_wait++;
        std::vector<std::string> keys;
        for (const auto& key : call.block_keys) keys.push_back(scoped(db, key));
        for (const auto& key : keys) _waiting_on[key].push_back(id);
        _waiters.emplace(id, Waiter{&session, call.block_args ? *call.block_args : args, std::move(keys), call.block_null_bulk, std::move(wake), false});
        executed.wait = id;
        executed.wait_seconds = call.block_seconds;
        publish_events();
        return executed;
      }
      // Nowhere to wait: the answer is the timeout's, at once.
      reply.raw(timeout_reply(session.protocol, call.block_null_bulk));
      out.append(reply.bytes());
    } else {
      out.append(reply.bytes());
      track_reads_locked(session, *spec, args);
      touch(*spec, args, db, &session);
    }
    if (!_waiters.empty()) serve_ready(woken);
    publish_events();
    // Invalidations for this connection go after its reply.
    flush_tracking_locked(&out);
  }
  for (auto& [wake_one, bytes] : woken) wake_one(std::move(bytes));
  start_pending();
  return executed;
}

void Database::repropose_locked(const std::shared_ptr<Proposal>& proposal) {
  // A new attempt is a new operation: the last one found nothing and changed
  // nothing.
  begin(*proposal);
  proposal->woken = true;
  proposal->seen = versions_of_locked(*proposal);
  _pending.push_back(proposal);
}

void Database::expire_by_agreement_locked(size_t db, std::string_view key) {
  std::string named = scoped(db, key);
  if (!_expiring.insert(named).second) return;
  auto proposal = std::make_shared<Proposal>();
  proposal->expiry = true;
  proposal->db = db;
  proposal->key = std::string(key);
  begin(*proposal);
  _pending.push_back(std::move(proposal));
}

Agreements::Changed Database::speculate_expiry(const Proposal& proposal, const cluster::Record& base) {
  // Gone already, or given a later expiry (or none) since: nothing to do.
  if (!base.payload || !base.expires_at || *base.expires_at > proposal.issued_ms) return {base, encode_result("", {}, false)};
  // Its "expired" was announced by each node's view as it found it; the
  // deletion raises nothing more. It counts as a write, for WATCH.
  cluster::Record out = cluster::successor(base, true);
  std::string result = encode_result("", {}, true);
  if (!note(out, {proposal.operation, proposal.issued_ms, result})) return {base, encode_result("", {}, false)};
  return {std::move(out), std::move(result)};
}

void Database::start_pending() {
  std::vector<std::shared_ptr<Proposal>> pending;
  {
    dannan::contract::Lock lock(_mutex);
    pending = std::move(_pending);
    _pending.clear();
  }
  for (auto& proposal : pending) propose(std::move(proposal));
}

Database::Blocking Database::blocking_locked(const Spec& spec, const std::vector<std::string>& args, Session& session, size_t db) {
  (void)session;
  (void)db;
  // A blocking command's timeout, read from its arguments as its handler reads
  // it: the last argument, BLMPOP's and BZMPOP's first, the streams' BLOCK
  // (milliseconds; without it the command never waits).
  Blocking out;
  const std::string_view name = spec.name;
  out.null_bulk = name == "blmove" || name == "brpoplpush";
  try {
    if (name == "xreadgroup" || name == "xread") {
      for (size_t i = 1; i + 1 < args.size(); ++i) {
        if (iequals(args[i], "STREAMS")) break;
        if (!iequals(args[i], "BLOCK")) continue;
        const auto ms = parse_integer(args[i + 1]);
        // The handler refuses a bad one; it answers through the agreement.
        if (ms && *ms > 0) out.seconds = static_cast<double>(*ms) / 1000.0;
        break;
      }
    } else if (name == "blmpop" || name == "bzmpop") {
      out.seconds = block_timeout(args.at(1));
    } else {
      out.seconds = block_timeout(args.back());
    }
  } catch (const CommandError& e) {
    out.error = e.what();
  }
  return out;
}

std::optional<std::string> Database::cluster_refusal_locked(const Spec& spec, const std::vector<std::string>& args, const Session& session) {
  static const std::string strict_whole_refusal =
      "ERR Mimir does not yet support KEYS, SCAN, DBSIZE or RANDOMKEY on a strict connection: it waits on Dannan 0.16.0's strict slot listing";
  static const std::string several =
      "ERR this command writes more than one key, which Mimir refuses until Dannan's atomic commit across replica sets (ruling 35)";
  const std::string_view name = spec.name;
  if (name == "exec" && session.in_multi && !session.multi_failed) {
    for (const auto& queued : session.queued) {
      if (changes_users(queued)) return "ERR in a cluster ACL SETUSER and DELUSER commit on their own, not inside MULTI (ruling 27)";
      if (changes_functions(queued)) return "ERR in a cluster FUNCTION's changes commit on their own, not inside MULTI (ruling 39)";
      if (changes_config(queued)) return "ERR in a cluster CONFIG SET of a cluster-wide setting commits on its own, not inside MULTI";
    }
    // A writing EXEC runs over its named keys alone, so a read of the whole
    // keyspace inside it could not answer for the database (the transactions
    // addendum, section 7; M5 2.10 closes it).
    const auto whole = [](const std::vector<std::string>& queued) {
      const Spec* read = find_spec(queued[0]);
      return read && reads_whole_keyspace(*read);
    };
    if (std::any_of(session.queued.begin(), session.queued.end(), whole)) {
      if (exec_key_locked(session).writes) return "ERR Mimir does not yet support reading the whole keyspace inside a transaction that writes";
      if (session.strict) return strict_whole_refusal;
    }
  }
  // A strict connection asked for a majority's keyspace, which only Dannan's
  // strict slot listing can give; served plain it would break that quietly
  // (the coordinating session, 2026-12-14).
  if (session.strict && !session.in_multi && reads_whole_keyspace(spec)) return strict_whole_refusal;
  // Several keys commit together only where the cluster can commit them so:
  // a capability of the cluster, not of a node (ruling 35).
  if (_settings.agreements->several_keys()) return std::nullopt;
  // A script runs by agreement on the keys it declares (none: it runs here,
  // reading only).
  if (name == "eval" || name == "evalsha" || name == "fcall") {
    const auto keys = spec.find_keys ? spec.find_keys(args) : keys_of(spec, args);
    if (std::set<std::string_view>(keys.begin(), keys.end()).size() > 1) return several;
    return std::nullopt;
  }
  if (name == "exec") {
    if (!session.in_multi || session.multi_failed) return std::nullopt;
    if (exec_key_locked(session).several) return several;
    return std::nullopt;
  }
  if (!has_flag(spec.flags, "write")) return std::nullopt;
  // These name keys in two databases, or every key there is.
  if (name == "flushall" || name == "flushdb" || name == "swapdb" || name == "move" || name == "copy" || name == "migrate") return several;
  const auto keys = spec.find_keys ? spec.find_keys(args) : keys_of(spec, args);
  if (keys.size() > 1) return several;
  return std::nullopt;
}

Agreements::Changed Database::speculate(const Proposal& proposal, const cluster::Record& base) {
  auto changed = speculate_keys(proposal, {base});
  return {changed.records.empty() ? base : std::move(changed.records.front()), std::move(changed.result)};
}

Agreements::ChangedKeys Database::speculate_keys(const Proposal& proposal, const std::vector<cluster::Record>& bases) {
  const auto unchanged = [&bases](std::string result) { return Agreements::ChangedKeys{bases, std::move(result)}; };
  // A write of one key names it as the proposal does.
  const std::vector<Agreements::Name> one{{proposal.db, proposal.key}};
  const auto& named = proposal.names.empty() ? one : proposal.names;
  dannan::contract::Lock lock(_mutex);
  FixedClock clock(proposal.issued_ms);
  // A keyspace of each database the command names, holding only its named
  // keys as the agreement holds them.
  std::map<size_t, std::unique_ptr<keyspace::Keyspace>> scratches;
  const auto scratch_of = [&](size_t db) -> keyspace::Keyspace& {
    auto& made = scratches[db];
    if (!made) made = std::make_unique<keyspace::Keyspace>(clock);
    return *made;
  };
  scratch_of(proposal.db);
  // FLUSHALL empties every database, and SWAPDB exchanges two, empty or not.
  const std::string_view command = proposal.spec ? proposal.spec->name : std::string_view();
  if (command == "flushall")
    for (size_t i = 0; i < _dbs.size(); ++i) scratch_of(i);
  if (command == "swapdb" && proposal.args.size() > 2) {
    const auto a = parse_integer(proposal.args[1]);
    const auto b = parse_integer(proposal.args[2]);
    if (a && b && *a >= 0 && *b >= 0 && static_cast<size_t>(*a) < _dbs.size() && static_cast<size_t>(*b) < _dbs.size()) {
      scratch_of(static_cast<size_t>(*a));
      scratch_of(static_cast<size_t>(*b));
    }
  }
  std::set<std::string> names;
  std::map<std::string, uint64_t> serials;
  for (size_t i = 0; i < named.size() && i < bases.size(); ++i) {
    const auto& [db, key] = named[i];
    const auto& base = bases[i];
    keyspace::Keyspace& scratch = scratch_of(db);
    names.insert(scoped(db, key));
    serials[scoped(db, key)] = base.serial;
    if (!base.payload) continue;
    auto restored = keyspace::rdb::restore(*base.payload);
    auto* entry = std::get_if<keyspace::Entry>(&restored);
    if (!entry) return unchanged(encode_result("-ERR this key's stored value cannot be read\r\n", {}));
    entry->expires_at = base.expires_at;
    keep_list_encoding(*entry, base);
    scratch.put(key, std::move(*entry));
  }
  // Keys that come to be are announced from here on, not those restored.
  for (auto& [db, scratch] : scratches) {
    keyspace::Keyspace::Listener listener;
    listener.created = [this, db](std::string_view key) DANNAN_NO_THREAD_SAFETY_ANALYSIS { notify_locked(db, 'n', "new", key); };
    scratch->set_listener(std::move(listener));
  }
  const size_t before = _events.size();
  // This attempt's own session, clock and random choices: every attempt of
  // one operation chooses alike. An EXEC's queued commands and a script's
  // calls run against the scratch keyspaces too, and nothing they do leaves
  // them but by the result.
  Session session = proposal.session;
  const auto saved = _random;
  _random.seed(std::hash<std::string>{}(proposal.operation));
  _speculating = true;
  for (auto& [db, scratch] : scratches) _scratches[db] = scratch.get();
  _scratch_names = std::move(names);
  _scratch_serials = std::move(serials);
  resp::Reply reply(session.protocol);
  Call call{session, *this, *_scratches.at(proposal.db), reply, proposal.args};
  call.db = proposal.db;
  // The handler's run is the command's own time, wherever it is run: kept
  // with its wait, with what it called in this run (the last run's put by).
  _called = {};
  const LookUps look_ups = looked_up_by(*proposal.spec, proposal.args, call.keys);
  const auto started = _time.now();
  try {
    proposal.spec->handler(call);
  } catch (const CommandError& e) {
    call.blocked = false;
    reply = resp::Reply(session.protocol);
    reply.error(e.what());
  }
  add_run_locked(proposal.wait, std::chrono::duration_cast<std::chrono::nanoseconds>(_time.now() - started));
  count_look_ups_locked(look_ups, reply.bytes());
  _called.error_counted = call.error_counted;
  if (const auto waiting = _waiters.find(proposal.wait); waiting != _waiters.end()) waiting->second.called = std::move(_called);
  _called = {};
  // SWAPDB exchanged the scratch keyspaces: what each database holds now.
  std::map<size_t, keyspace::Keyspace*> held = _scratches;
  _speculating = false;
  _scratches.clear();
  _scratch_names.clear();
  _scratch_serials.clear();
  _random = saved;
  // A blocking pop woken by a write to a key now of another type finds
  // nothing there, as Valkey's waiter stays blocked. A move whose source is a
  // list was refused for its destination: it ends with that error.
  if (proposal.woken && reply.bytes().rfind("-WRONGTYPE", 0) == 0) {
    const bool moves = proposal.spec->name == "blmove" || proposal.spec->name == "brpoplpush";
    const keyspace::Entry* source = moves ? held.at(proposal.db)->find(proposal.args[1]) : nullptr;
    call.blocked = !source || !std::holds_alternative<keyspace::List>(source->value);
  }
  // A blocking pop that found nothing changes nothing: it waits for its keys.
  if (call.blocked) {
    _events.erase(_events.begin() + static_cast<std::ptrdiff_t>(before), _events.end());
    return unchanged(encode_result(timeout_reply(session.protocol, call.block_null_bulk), {}, false, true));
  }
  // A write that ran counts against WATCH; an error or an aborted EXEC does not.
  const std::string& bytes = reply.bytes();
  const bool exec = proposal.spec->name == "exec";
  const bool wrote = !bytes.empty() && bytes[0] != '-' && !(exec && (bytes == "*-1\r\n" || bytes == "_\r\n"));
  std::vector<Raised> raised;
  for (size_t i = before; i < _events.size(); ++i) raised.emplace_back(_events[i].db, _events[i].event, _events[i].key);
  _events.erase(_events.begin() + static_cast<std::ptrdiff_t>(before), _events.end());
  std::string result = encode_result(bytes, raised, wrote);
  Agreements::ChangedKeys out;
  for (size_t i = 0; i < named.size() && i < bases.size(); ++i) {
    const auto& [db, key] = named[i];
    cluster::Record record = cluster::successor(bases[i], wrote);
    if (const keyspace::Entry* entry = held.at(db)->find(key)) {
      record.payload = keyspace::rdb::dump(*entry);
      record.expires_at = entry->expires_at;
      if (const auto* list = std::get_if<keyspace::List>(&entry->value)) record.quicklist = list->quicklist();
    }
    if (!note(record, {proposal.operation, proposal.issued_ms, result})) return unchanged(encode_result(crowded("writes to this key are", _max_applied), {}));
    out.records.push_back(std::move(record));
  }
  out.result = std::move(result);
  return out;
}

void Database::Finished::add(std::string id, uint64_t issued_ms) {
  dannan::contract::Lock lock(_lock);
  if (_ids.emplace(id, issued_ms).second) _order.emplace_back(std::move(id), issued_ms);
}

void Database::Finished::forget(cluster::Record& record, uint64_t now_ms) {
  dannan::contract::Lock lock(_lock);
  // Forgotten from this record before the ledger lets them go, so a key
  // written again after the horizon does not count its own last write as a
  // drop. One the ledger let go at another key's write still can: past the
  // horizon no try of it runs, so the bar it sets refuses none.
  if (!_ids.empty()) std::erase_if(record.applied, [this](const cluster::Applied& op) DANNAN_NO_THREAD_SAFETY_ANALYSIS { return _ids.contains(op.id); });
  while (!_order.empty() && _order.front().second + cluster::applied_horizon_ms < now_ms) {
    _ids.erase(_order.front().first);
    _order.pop_front();
  }
}

bool Database::note(cluster::Record& record, cluster::Applied applied, cluster::Drops drops) const {
  _finished->forget(record, applied.issued_ms);
  return cluster::note_applied(record, std::move(applied), drops, _max_applied);
}

void Database::begin(Proposal& proposal) const {
  if (proposal.ledger && !proposal.operation.empty()) proposal.ledger->add(proposal.operation, proposal.issued_ms);
  proposal.ledger = _finished;
  proposal.operation = _settings.agreements->operation_id();
  proposal.issued_ms = _wall.unix_ms();
  proposal.tried = false;
  proposal.unsure = false;
  proposal.lowest_drops.clear();
}

bool Database::in_time(const Proposal& proposal) const {
  const uint64_t now = _wall.unix_ms();
  return now <= proposal.issued_ms + proposal_window_ms && proposal.issued_ms <= now + proposal_ahead_ms &&
         _time.now() - proposal.begun <= std::chrono::milliseconds(proposal_window_ms);
}

std::string Database::undecided(const Proposal& proposal, const std::string& why) {
  const std::string_view reason = proposal.unsure ? outcome_unknown : why.empty() ? std::string_view("the write could not be agreed") : std::string_view(why);
  return "-CLUSTERDOWN " + one_line(std::string(reason)) + "\r\n";
}

std::optional<std::string> Database::settled(Proposal& proposal, std::span<const cluster::Record> bases) const {
  // Applied already, by an earlier try: its result again. A change of several
  // keys is noted in all of them or in none, so one that holds it is enough.
  for (const auto& base : bases)
    if (const auto* applied = base.find(proposal.operation)) return applied->reply;
  // Dropped, as far as the records can tell: each has dropped something since
  // this operation's first try, and something as new as it. One that has not
  // would hold it still, had it been applied.
  auto& lowest = proposal.lowest_drops;
  bool dropped = !lowest.empty() && !bases.empty();
  for (size_t i = 0; i < lowest.size() && i < bases.size(); ++i) {
    if (bases[i].drops <= lowest[i] || proposal.issued_ms > bases[i].bar_ms) dropped = false;
    lowest[i] = std::min(lowest[i], bases[i].drops);
  }
  if (lowest.empty())
    for (const auto& base : bases) lowest.push_back(base.drops);
  if (!dropped && in_time(proposal) && _settings.agreements->clock_in_bounds()) return std::nullopt;
  return encode_result("-CLUSTERDOWN " + std::string(outcome_unknown) + "\r\n", {});
}

void Database::propose(std::shared_ptr<Proposal> proposal) {
  // Nothing has been sent on a first try: refused here, nothing was written.
  if (!proposal->tried && !_settings.agreements->clock_in_bounds()) {
    if (!proposal->names.empty()) {
      Agreements::KeysOutcome refused;
      refused.why = clock_refusal;
      return decided_keys(proposal, std::move(refused));
    }
    Agreements::Outcome refused;
    refused.why = clock_refusal;
    return decided(proposal, std::move(refused));
  }
  if (proposal->batched) return enqueue(std::move(proposal));
  // Read here, not in begin(), which runs inside the span LATENCY HISTOGRAM
  // times.
  if (!proposal->tried) proposal->begun = _time.now();
  proposal->tried = true;
  if (!proposal->names.empty()) {
    _settings.agreements->change_keys(
        proposal->names,
        [this, proposal](const std::vector<cluster::Record>& bases) {
          if (auto answer = settled(*proposal, bases)) return Agreements::ChangedKeys{bases, std::move(*answer)};
          return speculate_keys(*proposal, bases);
        },
        [this, proposal](Agreements::KeysOutcome outcome) { decided_keys(proposal, std::move(outcome)); });
    return;
  }
  _settings.agreements->change(
      proposal->db, proposal->key,
      [this, proposal](const cluster::Record& base) {
        if (auto answer = settled(*proposal, {&base, 1})) return Agreements::Changed{base, std::move(*answer)};
        if (proposal->expiry) return speculate_expiry(*proposal, base);
        if (proposal->remove_if) return speculate_removal(*proposal, base);
        if (proposal->acl) return speculate_acl(*proposal, base);
        if (proposal->functions) return speculate_functions(*proposal, base);
        if (proposal->config) return speculate_config(*proposal, base);
        if (proposal->script) return speculate_script(*proposal, base);
        return speculate(*proposal, base);
      },
      [this, proposal](Agreements::Outcome outcome) { decided(proposal, std::move(outcome)); });
}

void Database::enqueue(std::shared_ptr<Proposal> proposal) {
  // Its time runs from now, its wait in the line included.
  proposal->begun = _time.now();
  auto batch = std::make_shared<Batch>();
  batch->db = proposal->db;
  batch->key = proposal->key;
  {
    dannan::contract::Lock lock(_mutex);
    Line& line = _lines[scoped(proposal->db, proposal->key)];
    if (line.busy || line.held) {
      line.waiting.push_back(std::move(proposal));
      return;
    }
    line.busy = true;
  }
  batch->members.push_back(std::move(proposal));
  propose_batch(std::move(batch));
}

void Database::propose_batch(std::shared_ptr<Batch> batch) {
  for (auto& member : batch->members) member->tried = true;
  _batched_changes.fetch_add(1);
  _batched_writes.fetch_add(batch->members.size());
  _settings.agreements->change(
      batch->db, batch->key, [this, batch](const cluster::Record& base) { return speculate_batch(*batch, base); },
      [this, batch](Agreements::Outcome outcome) { decided_batch(batch, std::move(outcome)); });
}

Agreements::Changed Database::speculate_batch(Batch& batch, const cluster::Record& base) {
  std::vector<std::string> results;
  const std::string unknown_result = encode_result("-CLUSTERDOWN " + std::string(outcome_unknown) + "\r\n", {});
  // Applied by an earlier try: the record holds every member (one change is
  // atomic), each with its first result.
  const auto applied = [&base](const auto& member) { return base.find(member->operation) != nullptr; };
  if (std::any_of(batch.members.begin(), batch.members.end(), applied)) {
    for (const auto& member : batch.members) {
      const auto* found = base.find(member->operation);
      results.push_back(found ? found->reply : unknown_result);
    }
    return {base, encode_results(results)};
  }
  // Not to be applied: dropped, past its time, or this node's clock out of
  // bounds. Each member is asked, for its own count of drops.
  bool stop = false;
  for (const auto& member : batch.members)
    if (settled(*member, {&base, 1})) stop = true;
  if (stop) return {base, encode_results(std::vector<std::string>(batch.members.size(), unknown_result))};
  cluster::Record record = base;
  for (const auto& member : batch.members) {
    auto changed = speculate(*member, record);
    record = std::move(changed.record);
    results.push_back(std::move(changed.result));
  }
  return {std::move(record), encode_results(results)};
}

void Database::decided_batch(const std::shared_ptr<Batch>& batch, Agreements::Outcome outcome) {
  if (!outcome.committed && outcome.unknown) {
    for (auto& member : batch->members) member->unsure = true;
    const auto timely = [this](const auto& member) { return in_time(*member); };
    if (std::all_of(batch->members.begin(), batch->members.end(), timely)) return propose_batch(batch);
  }
  std::optional<std::vector<std::string>> results;
  if (outcome.committed) {
    results = decode_results(outcome.result, batch->members.size());
    dannan::contract::Lock lock(_mutex);
    install_locked(batch->db, batch->key, outcome.version, outcome.record);
  }
  for (size_t i = 0; i < batch->members.size(); ++i) {
    Agreements::Outcome each;
    each.committed = outcome.committed;
    each.version = outcome.version;
    each.why = outcome.why;
    // Told above: not proposed again alone.
    each.unknown = false;
    if (results) each.result = (*results)[i];
    decided(batch->members[i], std::move(each), true);
  }
  // Dannan may keep the change's closures, and so this batch, until its
  // deadline: let go of the members now, so their ids are finished as they
  // end. A try run after this one applies nothing.
  batch->members.clear();
  next_batch(batch->db, batch->key);
}

void Database::next_batch(size_t db, const std::string& key) {
  auto batch = std::make_shared<Batch>();
  batch->db = db;
  batch->key = key;
  std::vector<std::pair<std::shared_ptr<Proposal>, std::string_view>> refused;
  {
    dannan::contract::Lock lock(_mutex);
    const auto found = _lines.find(scoped(db, key));
    if (found == _lines.end()) return;
    Line& line = found->second;
    // A run being handed in: its release sends what waits, the run whole.
    if (line.held) {
      line.busy = false;
      return;
    }
    const bool clock = _settings.agreements->clock_in_bounds();
    size_t bytes = 0;
    while (!line.waiting.empty() && batch->members.size() < batch_ops) {
      auto& next = line.waiting.front();
      if (!clock || !in_time(*next)) {
        refused.emplace_back(std::move(next), clock ? queued_too_long : clock_refusal);
        line.waiting.pop_front();
        continue;
      }
      size_t size = 0;
      for (const auto& arg : next->args) size += arg.size();
      if (!batch->members.empty() && bytes + size > batch_bytes) break;
      bytes += size;
      batch->members.push_back(std::move(next));
      line.waiting.pop_front();
    }
    if (batch->members.empty()) _lines.erase(found);
  }
  for (auto& [proposal, why] : refused) {
    Agreements::Outcome outcome;
    outcome.why = std::string(why);
    decided(proposal, std::move(outcome));
  }
  if (!batch->members.empty()) propose_batch(std::move(batch));
}

std::optional<BatchKey> Database::batch_key(const Session& session, const std::vector<std::string>& args) {
  if (args.empty() || session.in_multi) return std::nullopt;
  const Spec* spec = find_spec(args[0]);
  if (!spec || !has_flag(spec->flags, "write") || has_flag(spec->flags, "blocking") || unbatched(spec->name)) return std::nullopt;
  const int count = static_cast<int>(args.size());
  if ((spec->arity > 0 && count != spec->arity) || (spec->arity < 0 && count < -spec->arity)) return std::nullopt;
  if (sort_only_reads(*spec, args)) return std::nullopt;
  const auto keys = spec->find_keys ? spec->find_keys(args) : keys_of(*spec, args);
  if (keys.size() != 1) return std::nullopt;
  dannan::contract::Lock lock(_mutex);
  if (paused_locked(*spec, session)) return std::nullopt;
  return BatchKey{session.db, std::string(keys.front())};
}

void Database::hold(const BatchKey& line) {
  dannan::contract::Lock lock(_mutex);
  ++_lines[scoped(line.db, line.key)].held;
}

void Database::release(const BatchKey& line) {
  {
    dannan::contract::Lock lock(_mutex);
    const auto found = _lines.find(scoped(line.db, line.key));
    if (found == _lines.end() || found->second.held == 0) return;
    Line& held = found->second;
    if (--held.held > 0 || held.busy) return;
    if (held.waiting.empty()) {
      _lines.erase(found);
      return;
    }
    held.busy = true;
  }
  next_batch(line.db, line.key);
}

namespace {

// The database a transaction leaves its connection in: each SELECT its queue
// ran moved it, as Valkey's EXEC runs SELECT on the client itself. A SELECT
// that failed moved nothing.
size_t database_after_exec(const Session& queued_in, size_t databases) {
  size_t at = queued_in.db;
  for (const auto& queued : queued_in.queued) {
    if (queued.size() != 2 || !iequals(queued[0], "SELECT")) continue;
    if (const auto chosen = parse_integer(queued[1]); chosen && *chosen >= 0 && static_cast<size_t>(*chosen) < databases) at = static_cast<size_t>(*chosen);
  }
  return at;
}

}  // namespace

void Database::decided(const std::shared_ptr<Proposal>& proposal, Agreements::Outcome outcome, bool installed) {
  // Whether it took effect is not known: proposed again, it finds its own
  // operation if it did, and is applied once.
  if (!outcome.committed && outcome.unknown) proposal->unsure = true;
  if (!outcome.committed && outcome.unknown && in_time(*proposal)) return propose(proposal);
  Woken woken;
  Wake wake;
  std::string bytes;
  if (proposal->expiry || proposal->remove_if) {
    {
      dannan::contract::Lock lock(_mutex);
      // Committed: what the record now is becomes the view (a later EXPIRE
      // elsewhere puts the key back). Refused: the record keeps the key
      // until a later write or expiry finds it.
      if (proposal->expiry) _expiring.erase(scoped(proposal->db, proposal->key));
      if (outcome.committed) {
        Session* const previous = _current;
        _current = nullptr;
        _touched.clear();
        const auto result = decode_result(outcome.result);
        if (install_locked(proposal->db, proposal->key, outcome.version, outcome.record) && result && result->wrote)
          touch_key_locked(proposal->db, proposal->key, nullptr);
        // A removal's "del" is announced by the committing node.
        if (result && proposal->remove_if)
          for (const auto& [db, event, key] : result->raised) _events.push_back(Event{db, event, key});
        if (!_waiters.empty()) serve_ready(woken);
        publish_events();
        flush_tracking_locked(nullptr);
        _current = previous;
      }
    }
    for (auto& [wake_one, reply] : woken) wake_one(std::move(reply));
    if (proposal->finished) proposal->finished();
    start_pending();
    return;
  }
  // The proposer's own connection, when its change of the users closes it:
  // after its reply.
  std::function<void()> close_own;
  {
    dannan::contract::Lock lock(_mutex);
    const auto found = _waiters.find(proposal->wait);
    Session* session = found != _waiters.end() ? found->second.session : nullptr;
    const auto result = outcome.committed ? decode_result(outcome.result) : std::nullopt;
    // Not stored, or not known to be: shared again when it is next run.
    if (proposal->script && (!result || result->reply.starts_with('-'))) _shared_scripts.erase(sha1_hex(proposal->args[2]));
    if (result && result->blocked && found != _waiters.end() && found->second.blocked && !found->second.timed_out) {
      // A blocking pop that found nothing waits for its key again; if the key
      // was written meanwhile, its turn comes round at once.
      found->second.in_flight = false;
      _touched.clear();
      if (versions_of_locked(*proposal) != proposal->seen && _dbs[proposal->db]->contains(proposal->key))
        _touched.push_back(scoped(proposal->db, proposal->key));
      serve_ready(woken);
    } else if (result && result->blocked) {
      // Its time ran out while it was proposed: the timeout's reply.
      bytes = result->reply;
    } else if (result) {
      // A newer commit's notice may have come first: the view keeps it.
      if (proposal->acl) {
        std::vector<Session*> closing;
        install_acl_locked(outcome.version, outcome.record, session, closing);
        if (session && !closing.empty() && session->kill) close_own = session->kill;
      } else if (proposal->functions) {
        install_functions_locked(outcome.version, outcome.record);
      } else if (proposal->config) {
        install_config_locked(outcome.version, outcome.record);
        // The same CONFIG SET's per-node settings, checked in its run, are
        // this node's own once it has committed.
        if (!result->reply.empty() && result->reply[0] == '+')
          for (size_t i = 2; i + 1 < proposal->args.size(); i += 2) {
            const std::string name = lower(proposal->args[i]);
            if (!cluster_setting(name)) _config[name] = name == "latency-tracking" ? lower(proposal->args[i + 1]) : proposal->args[i + 1];
          }
      } else if (proposal->script) {
        // Its body was cached here when it ran.
      } else if (!installed) {
        install_locked(proposal->db, proposal->key, outcome.version, outcome.record);
      }
      for (const auto& [db, event, key] : result->raised) _events.push_back(Event{db, event, key});
      Session* const previous = _current;
      _current = session;
      _own_invalidations.clear();
      _touched.clear();
      // A transaction's reads are its caller's to track (they ran in its
      // speculation, which tracks nothing), before its own writes are told.
      if (session && proposal->spec && proposal->spec->name == "exec") {
        for (const auto& queued : proposal->session.queued)
          if (const Spec* each = find_spec(queued[0])) track_reads_locked(*session, *each, queued);
        session->db = database_after_exec(proposal->session, _dbs.size());
      }
      if (result->wrote && proposal->db != system_db) {
        // A flush breaks its databases' watches and tells every tracking
        // connection once, as a flush here does.
        if (proposal->spec && (proposal->spec->name == "flushall" || proposal->spec->name == "flushdb"))
          touch(*proposal->spec, proposal->args, proposal->db, session);
        touch_key_locked(proposal->db, proposal->key, session);
      }
      bytes = result->reply;
      // This connection is answered: its wait ends before others are served.
      if (found != _waiters.end() && !result->blocked) {
        wake = std::move(found->second.wake);
        forget_waiter(proposal->wait, &bytes, true);
      }
      if (!_waiters.empty()) serve_ready(woken);
      publish_events();
      flush_tracking_locked(session ? &bytes : nullptr);
      _current = previous;
    } else if (outcome.committed) {
      bytes = "-ERR the write committed, but its reply cannot be read\r\n";
    } else {
      bytes = undecided(*proposal, outcome.why);
    }
    const bool waits_on = result && result->blocked && found != _waiters.end() && found->second.blocked && !found->second.timed_out;
    if (!wake && _waiters.count(proposal->wait) && !waits_on) {
      wake = std::move(_waiters.at(proposal->wait).wake);
      forget_waiter(proposal->wait, &bytes);
    }
  }
  for (auto& [wake_one, reply] : woken) wake_one(std::move(reply));
  if (wake) wake(std::move(bytes));
  if (close_own) close_own();
  start_pending();
}

Agreements::Changed Database::speculate_acl(const Proposal& proposal, const cluster::Record& base) {
  dannan::contract::Lock lock(_mutex);
  if (proposal.session.users_serial && *proposal.session.users_serial != base.serial) return {base, encode_result(std::string(users_changed), {})};
  // The users as agreed; before the first change, those every node is
  // seeded with by its settings (ruling 27's genesis).
  Acl users;
  if (base.payload) {
    const auto lines = decode_lines(*base.payload);
    if (!lines || users.replace_users(*lines)) return {base, encode_result("-ERR the users' stored record cannot be read\r\n", {})};
  } else {
    for (const std::string& line : _settings.users)
      if (users.load_line(line)) return {base, encode_result("-ERR this node's configured users cannot be read\r\n", {})};
  }
  Session session = proposal.session;
  resp::Reply reply(session.protocol);
  const size_t db = std::min(session.db, _dbs.size() - 1);
  Call call{session, *this, *_dbs[db], reply, proposal.args};
  call.db = db;
  _scratch_acl = &users;
  const auto started = _time.now();
  try {
    proposal.spec->handler(call);
  } catch (const CommandError& e) {
    reply = resp::Reply(session.protocol);
    reply.error(e.what());
  }
  add_run_locked(proposal.wait, std::chrono::duration_cast<std::chrono::nanoseconds>(_time.now() - started));
  _scratch_acl = nullptr;
  const std::string& bytes = reply.bytes();
  const bool wrote = !bytes.empty() && bytes[0] != '-';
  cluster::Record out = cluster::successor(base, wrote);
  out.payload = wrote ? std::optional<std::string>(encode_lines(users.lines())) : base.payload;
  std::string result = encode_result(bytes, {}, wrote);
  if (!note(out, {proposal.operation, proposal.issued_ms, result})) return {base, encode_result(crowded("changes to the users are", _max_applied), {})};
  return {std::move(out), std::move(result)};
}

bool Database::install_acl_locked(const std::string& version, const cluster::Record& record, Session* own, std::vector<Session*>& closing) {
  // No record yet: every node keeps the users its settings seeded.
  if (!record.payload) return false;
  auto& known = _versions[scoped(system_db, acl_key)];
  if (!known.empty() && version <= known) return false;
  const auto lines = decode_lines(*record.payload);
  if (!lines) return false;
  const auto before = _acl.users();
  if (_acl.replace_users(*lines)) return false;
  known = version;
  _users_serial = record.serial;
  // A user gone: its connections close. A user whose channels narrowed:
  // those of its subscribers the new permissions refuse close.
  std::set<Session*> refused;
  for (const auto& [id, session] : _sessions)
    if (!_acl.find(session->user)) refused.insert(session);
  for (const auto& [name, user] : before)
    if (const Acl::User* now = _acl.find(name))
      for (Session* session : acl::refused_subscribers(*this, _sessions, user, *now)) refused.insert(session);
  for (Session* session : refused) {
    if (session == own)
      closing.push_back(session);
    else if (session->kill)
      session->kill();
  }
  return true;
}

namespace {
// Whether the user can sign in and change users.
bool administers(const Acl::User& user) {
  return user.enabled && (user.nopass || !user.passwords.empty()) && Acl::check(user, {"ACL", "SETUSER", user.name}).denial == Denial::none;
}
}  // namespace

UsersInfo Database::users() {
  dannan::contract::Lock lock(_mutex);
  UsersInfo out;
  out.serial = _users_serial;
  for (const auto& [name, user] : _acl.users())
    out.users.push_back({name, user.enabled, user.nopass, user.skip_sanitize, user.passwords.size(), Acl::describe_rules(user), administers(user)});
  return out;
}

std::vector<Acl::LogEntry> Database::refusals() {
  dannan::contract::Lock lock(_mutex);
  const auto& entries = _acl.log_entries();
  return {entries.begin(), entries.end()};
}

Agreements::Changed Database::speculate_functions(const Proposal& proposal, const cluster::Record& base) {
  dannan::contract::Lock lock(_mutex);
  // The libraries as agreed: none before the first change.
  Scripting libraries(_scripting.names());
  if (base.payload) {
    auto read = keyspace::rdb::restore_functions(*base.payload);
    const auto* codes = std::get_if<std::vector<std::string>>(&read);
    if (!codes || libraries.replace_libraries(*codes)) return {base, encode_result("-ERR the libraries' stored record cannot be read\r\n", {})};
  }
  Session session = proposal.session;
  resp::Reply reply(session.protocol);
  const size_t db = std::min(session.db, _dbs.size() - 1);
  Call call{session, *this, *_dbs[db], reply, proposal.args};
  call.db = db;
  _scratch_scripting = &libraries;
  const auto started = _time.now();
  try {
    proposal.spec->handler(call);
  } catch (const CommandError& e) {
    reply = resp::Reply(session.protocol);
    reply.error(e.what());
  }
  add_run_locked(proposal.wait, std::chrono::duration_cast<std::chrono::nanoseconds>(_time.now() - started));
  _scratch_scripting = nullptr;
  const std::string& bytes = reply.bytes();
  const bool wrote = !bytes.empty() && bytes[0] != '-';
  cluster::Record out = cluster::successor(base, wrote);
  out.payload = wrote ? std::optional<std::string>(keyspace::rdb::dump_functions(libraries.library_codes())) : base.payload;
  std::string result = encode_result(bytes, {}, wrote);
  if (!note(out, {proposal.operation, proposal.issued_ms, result})) return {base, encode_result(crowded("changes to the libraries are", _max_applied), {})};
  return {std::move(out), std::move(result)};
}

Agreements::Changed Database::speculate_script(const Proposal& proposal, const cluster::Record& base) {
  dannan::contract::Lock lock(_mutex);
  Session session = proposal.session;
  resp::Reply reply(session.protocol);
  const size_t db = std::min(session.db, _dbs.size() - 1);
  Call call{session, *this, *_dbs[db], reply, proposal.args};
  call.db = db;
  const auto started = _time.now();
  try {
    proposal.spec->handler(call);
  } catch (const CommandError& e) {
    reply = resp::Reply(session.protocol);
    reply.error(e.what());
  }
  add_run_locked(proposal.wait, std::chrono::duration_cast<std::chrono::nanoseconds>(_time.now() - started));
  const std::string& bytes = reply.bytes();
  const bool wrote = !bytes.empty() && bytes[0] != '-';
  cluster::Record out = cluster::successor(base, wrote);
  out.payload = wrote ? std::optional<std::string>(proposal.args[2]) : base.payload;
  std::string result = encode_result(bytes, {}, wrote);
  // A node of 0.2.1 reads the newest issue time here as when the script was
  // last loaded, and loaded twice it is the same body.
  if (!note(out, {proposal.operation, proposal.issued_ms, result}, cluster::Drops::unremembered))
    return {base, encode_result(crowded("loads of this script are", _max_applied), {})};
  return {std::move(out), std::move(result)};
}

void Database::share_script_locked(const std::string& body) {
  const std::string sha = sha1_hex(body);
  if (!_shared_scripts.insert(sha).second) return;
  auto proposal = std::make_shared<Proposal>();
  proposal->script = true;
  proposal->spec = find_spec("script");
  proposal->args = {"SCRIPT", "LOAD", body};
  proposal->db = system_db;
  proposal->key = "script:" + sha;
  begin(*proposal);
  _pending.push_back(std::move(proposal));
}

void Database::find_script(uint64_t wait, std::string sha) {
  _settings.agreements->read(system_db, "script:" + sha, [this, wait, sha](Agreements::Outcome outcome) {
    Wake wake;
    {
      dannan::contract::Lock lock(_mutex);
      const auto found = _waiters.find(wait);
      if (found == _waiters.end()) return;
      if (outcome.committed && outcome.record.payload && sha1_hex(*outcome.record.payload) == sha) {
        // Not one this node flushed since it was last loaded anywhere.
        uint64_t newest = 0;
        for (const auto& applied : outcome.record.applied) newest = std::max(newest, applied.issued_ms);
        if (_scripts_flushed_ms == 0 || newest > _scripts_flushed_ms) _scripting.load(*outcome.record.payload);
      }
      found->second.session->script_looked_up = sha;
      wake = std::move(found->second.wake);
      forget_waiter(wait, nullptr);
    }
    // No bytes: the connection runs the command again.
    if (wake) wake(std::string());
  });
}

void Database::subscribe_routed(uint64_t wait) {
  Wake wake;
  {
    dannan::contract::Lock lock(_mutex);
    const auto found = _waiters.find(wait);
    if (found == _waiters.end()) return;
    found->second.session->subscribe_routed = true;
    wake = std::move(found->second.wake);
    forget_waiter(wait, nullptr);
  }
  // No bytes: the connection runs the SUBSCRIBE again.
  if (wake) wake(std::string());
}

bool Database::install_functions_locked(const std::string& version, const cluster::Record& record) {
  if (!record.payload) return false;
  auto& known = _versions[scoped(system_db, functions_key)];
  if (!known.empty() && version <= known) return false;
  auto read = keyspace::rdb::restore_functions(*record.payload);
  const auto* codes = std::get_if<std::vector<std::string>>(&read);
  if (!codes || _scripting.replace_libraries(*codes)) return false;
  known = version;
  return true;
}

namespace {

// The settings' record: each cluster-wide setting's name then its value, in
// the users' record's codec. None for bytes that are not one.
std::optional<std::vector<std::pair<std::string, std::string>>> decode_settings(std::string_view bytes) {
  const auto lines = decode_lines(bytes);
  if (!lines || lines->size() % 2 != 0) return std::nullopt;
  std::vector<std::pair<std::string, std::string>> out;
  for (size_t i = 0; i < lines->size(); i += 2) out.emplace_back((*lines)[i], (*lines)[i + 1]);
  return out;
}

}  // namespace

Agreements::Changed Database::speculate_config(const Proposal& proposal, const cluster::Record& base) {
  dannan::contract::Lock lock(_mutex);
  // The settings as agreed; before the first change, this node's own.
  std::map<std::string, std::string> settings = _config;
  settings["notify-keyspace-events"] = notify_flags_kept(_notify_flags);
  if (base.payload) {
    const auto agreed = decode_settings(*base.payload);
    if (!agreed) return {base, encode_result("-ERR the settings' stored record cannot be read\r\n", {})};
    for (const auto& [name, value] : *agreed)
      if (cluster_setting(name)) settings[name] = value;
  }
  Session session = proposal.session;
  resp::Reply reply(session.protocol);
  const size_t db = std::min(session.db, _dbs.size() - 1);
  Call call{session, *this, *_dbs[db], reply, proposal.args};
  call.db = db;
  _scratch_config = &settings;
  const auto started = _time.now();
  try {
    proposal.spec->handler(call);
  } catch (const CommandError& e) {
    reply = resp::Reply(session.protocol);
    reply.error(e.what());
  }
  add_run_locked(proposal.wait, std::chrono::duration_cast<std::chrono::nanoseconds>(_time.now() - started));
  _scratch_config = nullptr;
  const std::string& bytes = reply.bytes();
  const bool wrote = !bytes.empty() && bytes[0] != '-';
  std::vector<std::string> lines;
  for (const std::string_view name : cluster_settings) {
    lines.emplace_back(name);
    lines.push_back(settings[std::string(name)]);
  }
  cluster::Record out = cluster::successor(base, wrote);
  out.payload = wrote ? std::optional<std::string>(encode_lines(lines)) : base.payload;
  std::string result = encode_result(bytes, {}, wrote);
  if (!note(out, {proposal.operation, proposal.issued_ms, result})) return {base, encode_result(crowded("changes to the settings are", _max_applied), {})};
  return {std::move(out), std::move(result)};
}

bool Database::install_config_locked(const std::string& version, const cluster::Record& record) {
  // No record yet: every node keeps the settings it started with.
  if (!record.payload) return false;
  auto& known = _versions[scoped(system_db, config_key)];
  if (!known.empty() && version <= known) return false;
  const auto agreed = decode_settings(*record.payload);
  if (!agreed) return false;
  for (const auto& [name, value] : *agreed) {
    if (!cluster_setting(name)) continue;
    if (name == "notify-keyspace-events")
      set_notify_flags_locked(value);
    else
      _config[name] = value;
    if (name == "mimir-max-applied") _max_applied = std::stoull(value);
  }
  known = version;
  return true;
}

void Database::decided_keys(const std::shared_ptr<Proposal>& proposal, Agreements::KeysOutcome outcome) {
  // Whether it took effect is not known: proposed again, it finds its own
  // operation if it did, and is applied once.
  if (!outcome.committed && outcome.unknown) proposal->unsure = true;
  if (!outcome.committed && outcome.unknown && in_time(*proposal)) return propose(proposal);
  Woken woken;
  Wake wake;
  std::string bytes;
  {
    dannan::contract::Lock lock(_mutex);
    const auto found = _waiters.find(proposal->wait);
    Session* session = found != _waiters.end() ? found->second.session : nullptr;
    const auto result = outcome.committed ? decode_result(outcome.result) : std::nullopt;
    const bool waiting = found != _waiters.end() && found->second.blocked && !found->second.timed_out;
    if (result && result->blocked && waiting) {
      // A blocking pop that found nothing waits for its keys again; if one
      // was written meanwhile, its turn comes round at once.
      found->second.in_flight = false;
      _touched.clear();
      if (versions_of_locked(*proposal) != proposal->seen)
        for (const auto& [db, key] : proposal->names)
          if (_dbs[db]->contains(key)) _touched.push_back(scoped(db, key));
      serve_ready(woken);
    } else if (result && result->blocked) {
      bytes = result->reply;
    } else if (result) {
      for (size_t i = 0; i < proposal->names.size() && i < outcome.records.size() && i < outcome.versions.size(); ++i)
        install_locked(proposal->names[i].db, proposal->names[i].key, outcome.versions[i], outcome.records[i]);
      for (const auto& [db, event, key] : result->raised) _events.push_back(Event{db, event, key});
      Session* const previous = _current;
      _current = session;
      _own_invalidations.clear();
      _touched.clear();
      // A transaction's reads are its caller's to track (they ran in its
      // speculation, which tracks nothing), before its own writes are told.
      if (session && proposal->spec->name == "exec") {
        for (const auto& queued : proposal->session.queued)
          if (const Spec* each = find_spec(queued[0])) track_reads_locked(*session, *each, queued);
        session->db = database_after_exec(proposal->session, _dbs.size());
      }
      if (result->wrote) {
        const std::string_view command = proposal->spec->name;
        // A flush breaks its databases' watches and tells every tracking
        // connection once, as a flush here does.
        if (command == "flushall" || command == "flushdb") touch(*proposal->spec, proposal->args, proposal->db, session);
        for (const auto& [db, key] : proposal->names) touch_key_locked(db, key, session);
      }
      bytes = result->reply;
      // This connection is answered: its wait ends before others are served.
      if (found != _waiters.end()) {
        wake = std::move(found->second.wake);
        forget_waiter(proposal->wait, &bytes, true);
      }
      if (!_waiters.empty()) serve_ready(woken);
      publish_events();
      flush_tracking_locked(session ? &bytes : nullptr);
      _current = previous;
    } else if (outcome.committed) {
      bytes = "-ERR the write committed, but its reply cannot be read\r\n";
    } else {
      bytes = undecided(*proposal, outcome.why);
    }
    if (!wake && _waiters.count(proposal->wait) && !(result && result->blocked && waiting)) {
      wake = std::move(_waiters.at(proposal->wait).wake);
      forget_waiter(proposal->wait, &bytes);
    }
  }
  for (auto& [wake_one, reply] : woken) wake_one(std::move(reply));
  if (wake) wake(std::move(bytes));
  start_pending();
}

Agreements::Changed Database::speculate_removal(const Proposal& proposal, const cluster::Record& base) {
  // Written since it was moved: the target has the value it had, and the
  // key stays here.
  if (!base.payload || *base.payload != *proposal.remove_if) return {base, encode_result("", {}, false)};
  cluster::Record out = cluster::successor(base, true);
  std::string result = encode_result("", {{proposal.db, "del", proposal.key}}, true);
  if (!note(out, {proposal.operation, proposal.issued_ms, result})) return {base, encode_result("", {}, false)};
  return {std::move(out), std::move(result)};
}

std::vector<Agreements::Name> Database::names_locked(const Spec& spec, const std::vector<std::string>& args, const Session& session, size_t db) {
  std::vector<Agreements::Name> out;
  std::set<std::pair<size_t, std::string>> seen;
  // Called here, under the lock this function holds.
  const auto add = [&](size_t in, std::string key) DANNAN_NO_THREAD_SAFETY_ANALYSIS {
    if (in < _dbs.size() && seen.emplace(in, key).second) out.push_back({in, std::move(key)});
  };
  const auto every_key = [&](size_t in) DANNAN_NO_THREAD_SAFETY_ANALYSIS {
    if (in < _dbs.size())
      for (auto& key : _dbs[in]->keys()) add(in, std::move(key));
  };
  const std::string_view name = spec.name;
  if (name == "flushall") {
    for (size_t i = 0; i < _dbs.size(); ++i) every_key(i);
    return out;
  }
  if (name == "flushdb") {
    every_key(db);
    return out;
  }
  if (name == "swapdb") {
    const auto a = args.size() > 1 ? parse_integer(args[1]) : std::nullopt;
    const auto b = args.size() > 2 ? parse_integer(args[2]) : std::nullopt;
    if (!a || !b || *a < 0 || *b < 0) return out;
    // Every key of either, in both: each database's keys become the other's.
    std::set<std::string> keys;
    for (const size_t in : {static_cast<size_t>(*a), static_cast<size_t>(*b)})
      if (in < _dbs.size())
        for (auto& key : _dbs[in]->keys()) keys.insert(std::move(key));
    for (const auto& key : keys) {
      add(static_cast<size_t>(*a), key);
      add(static_cast<size_t>(*b), key);
    }
    return out;
  }
  if (name == "exec") {
    // Every key its queue names, in the database each runs in, and those it
    // watches.
    size_t at = db;
    for (const auto& queued : session.queued) {
      const Spec* each = find_spec(queued[0]);
      if (!each) continue;
      if (each->name == "select" && queued.size() > 1) {
        // One out of range fails, and moves nothing.
        if (const auto chosen = parse_integer(queued[1]); chosen && *chosen >= 0 && static_cast<size_t>(*chosen) < _dbs.size())
          at = static_cast<size_t>(*chosen);
        continue;
      }
      if (!has_flag(each->flags, "write") && each->name != "eval" && each->name != "evalsha" && each->name != "fcall" && !reads_its_keys(*each)) continue;
      for (auto& named : names_locked(*each, queued, session, at)) add(named.db, std::move(named.key));
    }
    for (const auto& [watched, existed] : session.watched) {
      const auto [in, key] = unscoped(watched);
      add(in, std::string(key));
    }
    return out;
  }
  // SORT ... STORE writes its destination, and its BY and GET patterns read
  // other keys: each pattern with each of the source's elements, as this
  // node's view holds them (an element added elsewhere meanwhile is not
  // named, and reads as missing).
  if (name == "sort" && args.size() > 1) {
    add(db, args[1]);
    std::vector<std::string> patterns;
    for (size_t i = 2; i + 1 < args.size(); ++i) {
      if (iequals(args[i], "STORE")) add(db, args[i + 1]);
      if (iequals(args[i], "BY") && args[i + 1].find('*') != std::string::npos) patterns.push_back(args[i + 1]);
      if (iequals(args[i], "GET") && args[i + 1] != "#") patterns.push_back(args[i + 1]);
    }
    if (!patterns.empty() && db < _dbs.size()) {
      // The source's elements, unsorted.
      Session reader;
      resp::Reply reply(resp::Protocol::resp2);
      const std::vector<std::string> elements_args{"SORT", args[1], "BY", "nosort"};
      Call call{reader, *this, *_dbs[db], reply, elements_args};
      call.db = db;
      try {
        spec.handler(call);
      } catch (const CommandError&) {
      }
      const std::string bytes = reply.take();
      std::vector<std::string> elements;
      for (size_t at = 0; (at = bytes.find('$', at)) != std::string::npos;) {
        const size_t end = bytes.find("\r\n", at);
        if (end == std::string::npos) break;
        const auto length = parse_integer(std::string_view(bytes).substr(at + 1, end - at - 1));
        if (!length || *length < 0) {
          at = end;
          continue;
        }
        elements.push_back(bytes.substr(end + 2, static_cast<size_t>(*length)));
        at = end + 2 + static_cast<size_t>(*length);
      }
      for (const auto& pattern : patterns) {
        const std::string key_part = pattern.substr(0, pattern.find("->"));
        const size_t star = key_part.find('*');
        if (star == std::string::npos) {
          add(db, key_part);
          continue;
        }
        for (const auto& element : elements) add(db, key_part.substr(0, star) + element + key_part.substr(star + 1));
      }
    }
    return out;
  }
  // COPY ... DB writes its destination in another database.
  if (name == "copy" && args.size() > 2) {
    size_t target = db;
    for (size_t i = 3; i + 1 < args.size(); ++i)
      if (iequals(args[i], "DB"))
        if (const auto chosen = parse_integer(args[i + 1]); chosen && *chosen >= 0) target = static_cast<size_t>(*chosen);
    add(db, args[1]);
    add(target, args[2]);
    return out;
  }
  for (const auto key : spec.find_keys ? spec.find_keys(args) : keys_of(spec, args)) add(db, std::string(key));
  // MOVE names its key in the target database too.
  if (name == "move" && args.size() > 2)
    if (const auto target = parse_integer(args[2]); target && *target >= 0) add(static_cast<size_t>(*target), args[1]);
  return out;
}

void Database::install_committed(size_t db, const std::string& key, const std::string& version, const cluster::Record& record) {
  Woken woken;
  {
    dannan::contract::Lock lock(_mutex);
    if (db == system_db) {
      std::vector<Session*> closing;
      if (key == acl_key) install_acl_locked(version, record, nullptr, closing);
      if (key == functions_key) install_functions_locked(version, record);
      if (key == config_key) install_config_locked(version, record);
      return;
    }
    if (db >= _dbs.size()) return;
    if (!install_locked(db, key, version, record)) return;
    Session* const previous = _current;
    _current = nullptr;
    _touched.clear();
    touch_key_locked(db, key, nullptr);
    if (!_waiters.empty()) serve_ready(woken);
    flush_tracking_locked(nullptr);
    _current = previous;
  }
  for (auto& [wake_one, reply] : woken) wake_one(std::move(reply));
  start_pending();
}

void Database::touch_key_locked(size_t db, const std::string& key, const Session* modifier) {
  invalidate_locked(key, modifier);
  std::string named = scoped(db, key);
  if (const auto found = _watchers.find(named); found != _watchers.end())
    for (Session* s : found->second) s->watch_touched = true;
  if (!_waiting_on.empty()) _touched.push_back(std::move(named));
}

std::vector<std::string> Database::versions_of_locked(const Proposal& proposal) {
  std::vector<std::string> out;
  // Called here, under the lock this function holds.
  const auto version = [this](size_t db, const std::string& key) DANNAN_NO_THREAD_SAFETY_ANALYSIS {
    const auto found = _versions.find(scoped(db, key));
    return found == _versions.end() ? std::string() : found->second;
  };
  if (proposal.names.empty()) {
    out.push_back(version(proposal.db, proposal.key));
  } else {
    for (const auto& [db, key] : proposal.names) out.push_back(version(db, key));
  }
  return out;
}

Database::ExecKey Database::exec_key_locked(const Session& session) {
  ExecKey out;
  std::set<std::string> named;
  for (const auto& queued : session.queued) {
    const Spec* spec = find_spec(queued[0]);
    if (!spec) continue;
    // A script that declares keys may write them (ruling 36).
    const bool script = spec->name == "eval" || spec->name == "evalsha" || spec->name == "fcall";
    if (has_flag(spec->flags, "write") || (script && !(spec->find_keys ? spec->find_keys(queued) : keys_of(*spec, queued)).empty())) out.writes = true;
    // These name keys in two databases, or every key there is.
    if (spec->name == "flushall" || spec->name == "flushdb" || spec->name == "swapdb" || spec->name == "move" || spec->name == "copy" || spec->name == "select")
      out.several = true;
    for (const auto key : spec->find_keys ? spec->find_keys(queued) : keys_of(*spec, queued)) named.emplace(key);
  }
  if (!out.writes) return out;
  for (const auto& [scoped_key, existed] : session.watched) named.emplace(unscoped(scoped_key).second);
  if (named.size() > 1) out.several = true;
  if (named.size() == 1) out.key = *named.begin();
  // A transaction that writes no key it names (keyless writes) runs here.
  if (named.empty()) out.writes = false;
  return out;
}

bool Database::view_whole_locked() const { return !_settings.agreements || (_settings.agreements->voting() && _settings.agreements->view_whole()); }

std::string Database::loading_refusal_locked() const {
  const auto failed = _settings.agreements ? _settings.agreements->store_health().repair_failed : std::vector<uint32_t>{};
  if (failed.empty()) return std::string(loading_refusal);
  std::string shards;
  for (const auto shard : failed) shards += (shards.empty() ? "" : ",") + std::to_string(shard);
  return "LOADING this node holds stored records it could not repair (shards " + shards +
         ") and cannot confirm this read with a majority; ask another node, and see this node's log";
}

bool Database::key_settled_locked(std::string_view key) const {
  return !_settings.agreements || (_settings.agreements->voting() && _settings.agreements->key_settled(std::string(key)));
}

bool Database::exec_only_reads_locked(const Session& session) {
  if (exec_key_locked(session).writes) return false;
  for (const auto& queued : session.queued) {
    const Spec* spec = find_spec(queued[0]);
    if (!spec) continue;
    if (reads_unnamed_keys(*spec, queued)) return true;
    if (!reads_its_keys(*spec) && !sort_only_reads(*spec, queued) && !read_only_script(*spec)) continue;
    if (!(spec->find_keys ? spec->find_keys(queued) : keys_of(*spec, queued)).empty()) return true;
  }
  return false;
}

void Database::read_strictly(uint64_t wait, size_t db, std::vector<Agreements::Name> keys, std::vector<std::string> args) {
  // Each answer counts down `left` under the lock; the last one in owns the
  // rest of what was gathered.
  struct Gathered {
    dannan::contract::Mutex mutex;
    size_t left DANNAN_GUARDED_BY(mutex) = 0;
    std::vector<std::pair<Agreements::Name, Agreements::Outcome>> read;
    std::string failure;
  };
  auto gathered = std::make_shared<Gathered>();
  gathered->left = keys.size();
  for (const auto& key : keys) {
    _settings.agreements->read(key.db, key.key, [this, wait, db, key, args, gathered](Agreements::Outcome outcome) {
      {
        dannan::contract::Lock guard(gathered->mutex);
        if (outcome.committed)
          gathered->read.emplace_back(key, std::move(outcome));
        else if (gathered->failure.empty())
          gathered->failure = outcome.why.empty() ? "the key could not be read from a majority" : outcome.why;
        if (--gathered->left > 0) return;
      }
      Woken woken;
      Wake wake;
      std::string bytes;
      bool parked = false;
      {
        dannan::contract::Lock lock(_mutex);
        const auto found = _waiters.find(wait);
        if (found == _waiters.end()) return;
        Session& session = *found->second.session;
        const Spec* spec = find_spec(args[0]);
        const bool exec = spec->name == "exec";
        if (!gathered->failure.empty()) {
          bytes = "-CLUSTERDOWN " + one_line(gathered->failure) + "\r\n";
          if (exec) {
            // The transaction ends unanswered, as one refused while catching up.
            session.in_multi = false;
            session.queued.clear();
            unwatch_locked(session);
          }
        } else {
          // An EXEC's watched keys: each must hold, on the majority, the write
          // the WATCH read, and this node's view must not have applied a later
          // one. Otherwise something wrote it since, and the EXEC answers nil.
          bool broken = false;
          if (exec)
            for (const auto& [named, read] : gathered->read) {
              const std::string scoped_name = scoped(named.db, named.key);
              const auto watched = session.watched_serials.find(scoped_name);
              const auto known = _versions.find(scoped_name);
              if (watched != session.watched_serials.end() && read.record.serial != watched->second) broken = true;
              if (known != _versions.end() && known->second > read.version) broken = true;
            }
          // What a majority holds is this node's view now, then the read runs
          // on it: for an EXEC, the very writes the WATCH saw, which change
          // nothing it watched.
          const bool touched = session.watch_touched;
          _touched.clear();
          std::set<std::string> installed;
          for (const auto& [named, read] : gathered->read)
            if (install_locked(named.db, named.key, read.version, read.record)) {
              touch_key_locked(named.db, named.key, nullptr);
              installed.insert(scoped(named.db, named.key));
            }
          if (exec) {
            session.watch_touched = touched || broken;
            // Whether each held a value as the WATCH saw it, expired or not: one
            // that has expired since still breaks the watch.
            for (const auto& [named, read] : gathered->read) {
              const std::string scoped_name = scoped(named.db, named.key);
              if (!installed.contains(scoped_name)) continue;
              for (auto& [watched, existed] : session.watched)
                if (watched == scoped_name) existed = read.record.payload.has_value();
            }
          }
          resp::Reply reply(session.protocol);
          Call call{session, *this, *_dbs[db], reply, args};
          call.db = db;
          look_up_keys(*spec, args, db);
          feed_monitors(session, *spec, args, db);
          // What a read-only script may read here while this node catches up,
          // its reads tracked as its caller's.
          for (const auto& [named, read] : gathered->read) _confirmed.insert(scoped(named.db, named.key));
          Session* const previous = _current;
          _current = &session;
          const LookUps look_ups = looked_up_by(*spec, args, call.keys);
          const auto started = _time.now();
          try {
            spec->handler(call);
          } catch (const CommandError& e) {
            call.blocked = false;
            reply = resp::Reply(session.protocol);
            reply.error(e.what());
          }
          add_run_locked(wait, std::chrono::duration_cast<std::chrono::nanoseconds>(_time.now() - started));
          _current = previous;
          _confirmed.clear();
          count_look_ups_locked(look_ups, reply.bytes());
          Waiter& waiter = found->second;
          waiter.called.error_counted = call.error_counted;
          if (call.blocked && !waiter.timed_out) {
            // Nothing to read yet: it waits on its keys from here, under the
            // lock that installed them, so no write falls between.
            for (const auto& named : call.block_keys) waiter.keys.push_back(scoped(db, named));
            for (const auto& waited : waiter.keys) _waiting_on[waited].push_back(wait);
            if (call.block_args) waiter.args = *call.block_args;
            waiter.null_bulk = call.block_null_bulk;
            waiter.proposal = false;
            waiter.in_flight = false;
            parked = true;
          } else {
            bytes = call.blocked ? timeout_reply(session.protocol, call.block_null_bulk) : reply.take();
            track_reads_locked(session, *spec, args);
          }
          if (!_waiters.empty()) serve_ready(woken);
          publish_events();
        }
        if (!parked) {
          wake = std::move(found->second.wake);
          forget_waiter(wait, &bytes, true);
        }
      }
      for (auto& [wake_one, reply] : woken) wake_one(std::move(reply));
      if (wake) wake(std::move(bytes));
      start_pending();
    });
  }
}

void Database::watch_strictly(uint64_t wait, size_t db, std::vector<std::string> keys) {
  // Each answer counts down `left` under the lock; the last one in owns the
  // rest of what was gathered.
  struct Gathered {
    dannan::contract::Mutex mutex;
    size_t left DANNAN_GUARDED_BY(mutex) = 0;
    std::map<std::string, uint64_t> serials;
    std::string failure;
  };
  auto gathered = std::make_shared<Gathered>();
  gathered->left = keys.size();
  for (const auto& key : keys) {
    _settings.agreements->read(db, key, [this, wait, db, keys, key, gathered](Agreements::Outcome outcome) {
      {
        dannan::contract::Lock guard(gathered->mutex);
        if (outcome.committed)
          gathered->serials[scoped(db, key)] = outcome.record.serial;
        else if (gathered->failure.empty())
          gathered->failure = outcome.why.empty() ? "the watched key could not be read" : outcome.why;
        if (--gathered->left > 0) return;
      }
      Wake wake;
      std::string bytes;
      {
        dannan::contract::Lock lock(_mutex);
        const auto found = _waiters.find(wait);
        if (found == _waiters.end()) return;
        Session& session = *found->second.session;
        if (gathered->failure.empty()) {
          for (const auto& watched : keys) watch_locked(session, watched);
          for (const auto& [named, serial] : gathered->serials) session.watched_serials[named] = serial;
          bytes = "+OK\r\n";
        } else {
          bytes = "-CLUSTERDOWN " + one_line(gathered->failure) + "\r\n";
        }
        wake = std::move(found->second.wake);
        forget_waiter(wait, &bytes);
      }
      if (wake) wake(std::move(bytes));
    });
  }
}

bool Database::install_locked(size_t db, const std::string& key, const std::string& version, const cluster::Record& record) {
  auto& known = _versions[scoped(db, key)];
  if (!known.empty() && version <= known) return false;
  known = version;
  auto& live = *_dbs.at(db);
  _installing = true;
  if (record.payload) {
    auto restored = keyspace::rdb::restore(*record.payload);
    if (auto* entry = std::get_if<keyspace::Entry>(&restored)) {
      entry->expires_at = record.expires_at;
      keep_list_encoding(*entry, record);
      // A large hash, set or sorted set keeps the scan numbers its elements
      // had here (ruling 30), so a scan begun before this write goes on.
      if (const keyspace::Entry* before = live.find(key)) {
        if (auto* set = std::get_if<keyspace::Set>(&entry->value))
          if (const auto* old = std::get_if<keyspace::Set>(&before->value)) set->adopt_numbers(*old);
        if (auto* hash = std::get_if<keyspace::Hash>(&entry->value))
          if (const auto* old = std::get_if<keyspace::Hash>(&before->value)) hash->adopt_numbers(*old);
        if (auto* zset = std::get_if<keyspace::SortedSet>(&entry->value))
          if (const auto* old = std::get_if<keyspace::SortedSet>(&before->value)) zset->adopt_numbers(*old);
      }
      live.put(key, std::move(*entry));
    }
  } else {
    live.erase(key);
  }
  _installing = false;
  return true;
}

void Database::run_locked(Session& session, const std::vector<std::string>& args, resp::Reply& out) {
  // Queued commands were found and checked when queued.
  const Spec* spec = find_spec(args[0]);
  resp::Reply reply(session.protocol);
  const size_t db = session.db;
  const auto keys = spec->find_keys ? spec->find_keys(args) : keys_of(*spec, args);
  const auto refuse = [&](const std::string& why) DANNAN_NO_THREAD_SAFETY_ANALYSIS {
    reply.error(why);
    refused_locked(args, reply.bytes());
    out.raw(reply.bytes());
  };
  if (_speculating) {
    // A script or an EXEC by agreement touches the keys it names, and
    // nothing else (ruling 36: a script declares every key it writes).
    for (const auto key : keys)
      if (!_scratch_names.count(scoped(db, key))) {
        refuse("ERR Mimir runs a script or a transaction by agreement on the keys it names, and this command names another: '" + std::string(key) + "'");
        return;
      }
    if (!_scratches.count(db) && has_flag(spec->flags, "write")) {
      refuse("ERR Mimir runs a script or a transaction by agreement in the databases it names");
      return;
    }
  } else if (has_flag(spec->flags, "write") && !keys.empty()) {
    // A script that declared no key runs here, on this node's view: it
    // reads, and a write must be made by agreement on a declared key.
    refuse("ERR a script that writes a key must declare it: Mimir commits the write by agreement on that key");
    return;
  } else if (!view_whole_locked()) {
    // Only what a majority confirmed for this run may be read here.
    bool confirmed = !reads_unnamed_keys(*spec, args);
    for (const auto key : keys) confirmed = confirmed && (key_settled_locked(key) || _confirmed.count(scoped(db, key)));
    if (!confirmed) {
      refuse(loading_refusal_locked());
      return;
    }
  }
  // An EXEC or a script by agreement runs against its own keyspaces.
  Call call{session, *this, _speculating && _scratches.count(db) ? *_scratches.at(db) : *_dbs[db], reply, args};
  call.db = db;
  look_up_keys(*spec, args, db);
  feed_monitors(session, *spec, args, db);
  const LookUps look_ups = looked_up_by(*spec, args, call.keys);
  // Timed as its own command, as Valkey times each a transaction or a script
  // calls.
  const auto started = _time.now();
  try {
    spec->handler(call);
  } catch (const CommandError& e) {
    call.blocked = false;
    reply = resp::Reply(session.protocol);
    reply.error(e.what());
  }
  const auto time = std::chrono::duration_cast<std::chrono::nanoseconds>(_time.now() - started);
  count_look_ups_locked(look_ups, reply.bytes());
  // Inside a transaction or a script MIGRATE cannot wait for its target: on
  // Mimir it would hold every other client meanwhile.
  if (call.migrate) reply.error("ERR MIGRATE cannot run inside a transaction or a script on Mimir");
  // Inside a transaction a blocking command does not wait.
  if (call.blocked) reply.raw(timeout_reply(session.protocol, call.block_null_bulk));
  // A transaction's command is logged with all its EXEC has answered so far, and
  // a script's with what its caller had been answered before the script, whose
  // own answer is still to come.
  size_t sent = session.replied + call.pushed;
  if (!session.scripted) {
    session.replied = sent;
    if (!session.silent()) sent += reply.bytes().size();
  }
  ran_locked(session, args, time, reply.bytes(), call.error_counted, {session.request_bytes, sent});
  // Each command's events go out as it ends, inside a transaction or a script
  // as outside, as Valkey sends them.
  publish_events();
  out.raw(reply.bytes());
  if (call.migrate || call.blocked) return;
  // A transaction's or a script's reads are its caller's to track, as are the
  // changes its writes make.
  if (_current) track_reads_locked(*_current, *spec, args);
  touch(*spec, args, db, _current);
}

std::string Database::scoped(size_t db, std::string_view key) {
  std::string out = std::to_string(db);
  out.push_back('\0');
  out.append(key);
  return out;
}

std::pair<size_t, std::string_view> Database::unscoped(std::string_view scoped_key) {
  const size_t nul = scoped_key.find('\0');
  size_t db = 0;
  for (char c : scoped_key.substr(0, nul)) db = db * 10 + static_cast<size_t>(c - '0');
  return {db, scoped_key.substr(nul + 1)};
}

void Database::touch(const Spec& spec, const std::vector<std::string>& args, size_t db, const Session* modifier) {
  // A speculative run's writes are told at its commit.
  if (_speculating || spec.flags.find("write") == std::string_view::npos) return;
  if (spec.name == "flushall" || spec.name == "flushdb") {
    // FLUSHDB empties one database; its watches break, others' stand.
    for (auto& [key, sessions] : _watchers) {
      if (spec.name == "flushdb" && unscoped(key).first != db) continue;
      for (Session* s : sessions) s->watch_touched = true;
    }
    invalidate_all_locked();
    return;
  }
  for (auto key : keys_of(spec, args)) {
    invalidate_locked(key, modifier);
    std::string named = scoped(db, key);
    auto found = _watchers.find(named);
    if (found != _watchers.end())
      for (Session* s : found->second) s->watch_touched = true;
    if (!_waiting_on.empty()) _touched.push_back(std::move(named));
  }
  // MOVE, COPY and SWAPDB run only by agreement: the keys they name in the
  // other database are touched at their commit, by the proposal's names.
}

void Database::swap_locked(size_t a, size_t b) {
  // SWAPDB runs only by agreement, exchanging its own keyspaces; the live
  // ones take the commit, every key of either installed in the other.
  if (!_speculating || !_scratches.count(a) || !_scratches.count(b)) throw CommandError("ERR Mimir runs SWAPDB by agreement on the databases it names");
  std::swap(_scratches.at(a), _scratches.at(b));
}

void Database::watch_locked(Session& session, const std::string& key) {
  const std::string named = scoped(session.db, key);
  for (const auto& [watched, existed] : session.watched)
    if (watched == named) return;
  session.watched.emplace_back(named, _dbs[session.db]->contains(key));
  _watchers[named].push_back(&session);
}

void Database::unwatch_locked(Session& session) {
  for (const auto& [key, existed] : session.watched) {
    auto found = _watchers.find(key);
    if (found == _watchers.end()) continue;
    auto& sessions = found->second;
    sessions.erase(std::remove(sessions.begin(), sessions.end(), &session), sessions.end());
    if (sessions.empty()) _watchers.erase(found);
  }
  session.watched.clear();
  session.watch_touched = false;
  session.watched_serials.clear();
}

bool Database::watch_broken_locked(Session& session) {
  // An EXEC by agreement: a watched key is broken when its write count, as
  // the agreement found it, is not the one read at WATCH.
  if (_speculating) {
    for (const auto& [named, serial] : session.watched_serials) {
      const auto found = _scratch_serials.find(named);
      if (found == _scratch_serials.end() || found->second != serial) return true;
    }
    return false;
  }
  if (session.watch_touched) return true;
  // A key that held a value when watched and is gone with no write naming it
  // has expired meanwhile: that too breaks the watch, as Valkey has it since
  // 6.0.9.
  for (const auto& [named, existed] : session.watched) {
    auto [db, key] = unscoped(named);
    if (existed && !_dbs[db]->contains(key)) return true;
  }
  return false;
}

void Database::forget(Session& session) {
  dannan::contract::Lock lock(_mutex);
  unwatch_locked(session);
  track_off_locked(session);
  _sessions.erase(session.id);
  _monitors.erase(session.id);
  if (_current == &session) _current = nullptr;
  // Its waits end with it; one whose agreement is in flight is left for its
  // outcome to finish, answering nobody (an element it pops is gone with the
  // connection, as Valkey's is when a client leaves with a reply unread).
  std::vector<uint64_t> gone;
  for (auto& [id, waiter] : _waiters) {
    if (waiter.session != &session) continue;
    if (waiter.blocked && waiter.in_flight) {
      waiter.session = nullptr;
      waiter.wake = nullptr;
      waiter.timed_out = true;
    } else {
      gone.push_back(id);
    }
  }
  for (const uint64_t id : gone) forget_waiter(id, nullptr);
}

void Database::forget_waiter(uint64_t id, const std::string* reply, bool stands) {
  auto found = _waiters.find(id);
  if (found == _waiters.end()) return;
  if (reply && found->second.timed && found->second.session) {
    // What its handler called ended first, as it is told first; a run that
    // did not commit called nothing that happened.
    if (stands) {
      for (const auto& [name, counted] : found->second.called.latency) _latency[name].merge(counted);
      _stats.merge(found->second.called.stats);
      _denials.merge(found->second.called.denials);
      for (size_t i = 0; i < log_types; ++i) {
        const size_t length = log_length_locked(static_cast<LogType>(i));
        for (auto& entry : found->second.called.logged[i]) _logs[i].add(std::move(entry), length);
      }
    }
    ran_locked(*found->second.session, found->second.args, found->second.ran, *reply, stands && found->second.called.error_counted,
               {found->second.request_bytes, found->second.silent ? 0 : reply->size()});
  }
  for (const auto& key : found->second.keys) {
    auto queue = _waiting_on.find(key);
    if (queue == _waiting_on.end()) continue;
    auto& ids = queue->second;
    ids.erase(std::remove(ids.begin(), ids.end(), id), ids.end());
    if (ids.empty()) _waiting_on.erase(queue);
  }
  _waiters.erase(found);
}

void Database::serve_ready(Woken& woken) {
  // Only the keys a write named can have become ready, as Valkey signals only
  // those. Serving a wait may name more (BLMOVE's destination), so rounds
  // repeat until one names nothing; each serves at least one wait to name
  // anything, so the rounds are bounded by the waits parked.
  while (!_touched.empty()) {
    std::vector<std::string> ready = std::move(_touched);
    _touched.clear();
    std::sort(ready.begin(), ready.end());
    ready.erase(std::unique(ready.begin(), ready.end()), ready.end());
    for (const std::string& named : ready) {
      auto [db, key_view] = unscoped(named);
      const std::string key(key_view);
      for (;;) {
        auto queue = _waiting_on.find(named);
        if (queue == _waiting_on.end() || queue->second.empty() || !_dbs[db]->contains(key)) break;
        const uint64_t id = queue->second.front();
        Waiter& waiter = _waiters.at(id);
        // A blocking pop by agreement is proposed again, not run here: the
        // oldest waiter's attempt, one at a time, so the order holds.
        if (waiter.blocked) {
          if (!waiter.in_flight) {
            waiter.in_flight = true;
            repropose_locked(waiter.blocked);
          }
          break;
        }
        const Spec* spec = find_spec(waiter.args[0]);
        resp::Reply reply(waiter.session->protocol);
        Call call{*waiter.session, *this, *_dbs[db], reply, waiter.args};
        call.db = db;
        call.ready_key = &key;
        const auto started = _time.now();
        try {
          spec->handler(call);
        } catch (const CommandError& e) {
          // The key was ready but the command cannot complete (a destination of
          // another type): it ends with its error, as Valkey ends it.
          call.blocked = false;
          reply = resp::Reply(waiter.session->protocol);
          reply.error(e.what());
        }
        add_run_locked(id, std::chrono::duration_cast<std::chrono::nanoseconds>(_time.now() - started));
        // Not served from this key (another type now): the next key's turn.
        if (call.blocked) break;
        const std::string bytes = reply.take();
        woken.emplace_back(std::move(waiter.wake), bytes);
        const std::vector<std::string> served_args = waiter.args;
        const Session* served = waiter.session;
        forget_waiter(id, &bytes);
        touch(*spec, served_args, db, served);
      }
    }
  }
}

void Database::finish_migrate(Session& session, const MigrateJob& job, const MigrateOutcome& outcome, std::function<void(std::string reply)> done) {
  resp::Reply reply(session.protocol);
  if (outcome.unreachable) {
    reply.error("IOERR error or timeout writing to target instance");
    {
      dannan::contract::Lock lock(_mutex);
      _stats.failed("migrate");
      _stats.error(reply.bytes());
    }
    done(reply.take());
    return;
  }
  // The reply goes once every removal is decided.
  struct Gathered {
    dannan::contract::Mutex mutex;
    size_t left DANNAN_GUARDED_BY(mutex) = 1;
    std::string reply;
    std::function<void(std::string)> done;
  };
  auto gathered = std::make_shared<Gathered>();
  gathered->done = std::move(done);
  const auto one_decided = [gathered] {
    std::function<void(std::string)> finish;
    {
      dannan::contract::Lock guard(gathered->mutex);
      if (--gathered->left > 0) return;
      finish = std::move(gathered->done);
    }
    if (finish) finish(std::move(gathered->reply));
  };
  {
    dannan::contract::Lock lock(_mutex);
    _current = &session;
    _own_invalidations.clear();
    // AUTH's and SELECT's replies first; an error there is the target's
    // answer for every key, and none is removed.
    const size_t preamble = (job.password ? 1 : 0) + 1;
    std::optional<std::string> refused;
    for (size_t i = 0; i < preamble && i < outcome.replies.size(); ++i)
      if (!outcome.replies[i].empty() && outcome.replies[i][0] == '-') refused = outcome.replies[i].substr(1);
    std::vector<std::string> changed;
    if (job.source_db < _dbs.size()) {
      keyspace::Keyspace& keys = *_dbs[job.source_db];
      for (size_t i = 0; i < job.items.size() && preamble + i < outcome.replies.size(); ++i) {
        const std::string& answer = outcome.replies[preamble + i];
        if (!answer.empty() && answer[0] == '-') {
          if (!refused) refused = answer.substr(1);
          continue;
        }
        if (refused || job.copy) continue;
        const auto& item = job.items[i];
        keyspace::Entry* entry = keys.find(item.key);
        if (!entry) continue;
        // Changed while it was moving: the target has what it was, and it
        // stays here (Valkey, which stops the world to move it, cannot see this).
        if (keyspace::rdb::dump(*entry) != item.payload) {
          changed.push_back(item.key);
          continue;
        }
        // Removed by agreement, only while it still holds what was moved.
        auto removal = std::make_shared<Proposal>();
        removal->remove_if = item.payload;
        removal->db = job.source_db;
        removal->key = item.key;
        begin(*removal);
        removal->finished = one_decided;
        {
          dannan::contract::Lock guard(gathered->mutex);
          ++gathered->left;
        }
        _pending.push_back(std::move(removal));
      }
    }
    if (outcome.read_failed && !refused) {
      reply.error("IOERR error or timeout reading to target instance");
    } else if (refused) {
      reply.error("ERR Target instance replied with error: " + *refused);
    } else if (!changed.empty()) {
      reply.error("ERR MIGRATE: key '" + changed.front() + "' changed while it was moving; the target has its earlier value and it is kept here");
    } else {
      reply.simple("OK");
    }
    std::string bytes = reply.take();
    // Its call was counted when it was accepted; that it failed is known now.
    if (bytes.front() == '-') {
      _stats.failed("migrate");
      _stats.error(bytes);
    }
    publish_events();
    flush_tracking_locked(&bytes);
    dannan::contract::Lock guard(gathered->mutex);
    gathered->reply = std::move(bytes);
  }
  start_pending();
  one_decided();
}

std::optional<std::string> Database::cancel_wait(uint64_t id) {
  dannan::contract::Lock lock(_mutex);
  auto found = _waiters.find(id);
  if (found == _waiters.end()) return std::nullopt;
  // A blocking pop being proposed may yet pop, and a blocking read being
  // confirmed may yet find: its outcome answers, the timeout's reply if it
  // found nothing.
  if (found->second.in_flight) {
    found->second.timed_out = true;
    return std::nullopt;
  }
  // A command CLIENT PAUSE held has no reply yet: no bytes, to be run again.
  const bool postponed = found->second.postponed;
  std::string bytes = postponed ? std::string() : timeout_reply(found->second.session->protocol, found->second.null_bulk);
  forget_waiter(id, postponed ? nullptr : &bytes);
  return bytes;
}

size_t Database::waiting() {
  dannan::contract::Lock lock(_mutex);
  return _waiters.size();
}

size_t Database::expire_step(size_t budget) {
  size_t removed = 0;
  {
    dannan::contract::Lock lock(_mutex);
    // While CLIENT PAUSE holds writes nothing expires, as Valkey's pause holds
    // its expiry.
    if (_pause_until_ms > _wall.unix_ms()) return 0;
    // No connection's command runs here: every invalidation is pushed.
    _current = nullptr;
    for (auto& db : _dbs) removed += db->expire_step(budget);
    publish_events();
    flush_tracking_locked(nullptr);
  }
  // In a cluster each key found is deleted by agreement.
  start_pending();
  return removed;
}

}  // namespace mimir::command
