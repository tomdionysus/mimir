//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "mimir/keyspace/keyspace.h"
#include "mimir/resp/reply.h"

// The command table: every command Mimir answers, with what Valkey declares of
// it (arity, flags, where its keys are) and what Mimir adds, its class in the
// cluster (design, "The two classes of command"). The class decides, from the
// cluster stage on, whether a command commits by agreement on a majority of
// its key's replicas or merges; on one node every class runs alike.
namespace mimir::command {

enum class Class : uint8_t {
  // Reads a key's value and changes nothing.
  read,
  // Its effect commutes or has a deterministic winner: both sides of a split
  // accept it (ruling 2).
  merge,
  // Its reply or effect depends on the value before it in a way that cannot
  // merge: committed by agreement (ruling 1).
  agreement,
  // A read-modify-write that the operator sets to agreement (the default) or
  // merge (ruling 3).
  configurable,
  // The connection's own state; touches no key.
  connection,
  // The node or the whole keyspace.
  admin,
};

std::string_view class_name(Class) noexcept;

class Database;

// A connection's state, owned by its strand.
struct Session {
  int64_t id = 0;
  // The database SELECT chose.
  size_t db = 0;
  resp::Protocol protocol = resp::Protocol::resp2;
  std::string name;
  std::string lib_name;
  std::string lib_version;
  std::string address;
  uint64_t created_ms = 0;
  // Set by QUIT: the connection closes once this command's reply is sent.
  bool closing = false;
  // Who it is (ACL): its user's name, and whether it has authenticated (or
  // needed not: the default user had no password when it first spoke). Read
  // and written under the database's lock; `welcomed` once they are set.
  std::string user = "default";
  bool authenticated = false;
  bool welcomed = false;
  // No connection's: the node's own, for the admin API. It is in no list of
  // clients, the ACL refuses it nothing and CLIENT PAUSE does not hold it;
  // whoever makes one has decided that its command may run.
  bool internal = false;
  // Its change to the users is refused (users_changed) unless this many have
  // committed.
  std::optional<uint64_t> users_serial;
  // Its CONFIG SET is refused (setting_changed) unless the setting it names,
  // the only one, still has this value, as CONFIG GET answers it.
  std::optional<std::string> setting_was;
  // It came over TLS: AUTH on a plaintext connection is refused unless the
  // settings allow it (ruling 28).
  bool tls = false;
  // The key exchange group its handshake agreed on, as TLS names it; empty on a
  // plaintext connection. Set before the database is told of the session.
  std::string tls_group;
  // CLIENT REPLY: OFF suppresses every reply; SKIP the next command's.
  bool reply_off = false;
  bool reply_skip = false;
  bool reply_skip_next = false;
  bool silent() const noexcept { return reply_off || reply_skip; }
  // MONITOR: every command the node runs is pushed to it.
  bool monitoring = false;
  // Client-side caching (CLIENT TRACKING): its mode, where its invalidations
  // go (zero: to itself), whether that connection has gone, and BCAST's
  // prefixes. `caching` is CLIENT CACHING's, for the next command only, and
  // only this connection's strand touches it; the rest is read by others
  // under the database's lock.
  struct Tracking {
    bool on = false;
    bool bcast = false;
    bool optin = false;
    bool optout = false;
    bool noloop = false;
    bool caching = false;
    bool broken = false;
    int64_t redirect = 0;
    std::set<std::string> prefixes;
  };
  Tracking tracking;
  // A script's or a function's own session: what it runs must be
  // deterministic (SORT orders a set it would otherwise leave unordered).
  bool scripted = false;
  // How a message published to this connection reaches it, from any thread,
  // waiting on nothing; none: it cannot subscribe.
  std::function<void(std::string)> push;
  // Its channel and pattern subscriptions, and its shard channel ones: while
  // either is above zero a RESP2 connection is in subscribed mode.
  size_t subscriptions = 0;
  size_t shard_subscriptions = 0;

  // What CLIENT LIST shows of it: when it last ran a command and what.
  uint64_t last_ms = 0;
  std::string last_command;
  uint64_t commands = 0;
  // The size of the request being run, as its bytes came (RequestParser), and
  // what the client has been answered of it before the command now running: in
  // an EXEC or a script, for COMMANDLOG's large-request and large-reply.
  size_t request_bytes = 0;
  size_t replied = 0;
  // Closes the connection from any thread (CLIENT KILL); none in tests.
  std::function<void()> kill;

  // A transaction: between MULTI and EXEC commands are queued; an error while
  // queueing aborts the EXEC. The keys WATCHed, each with whether it held a
  // value then; `watch_touched` is set, under the database's lock, by any
  // write to one of them.
  bool in_multi = false;
  bool multi_failed = false;
  std::vector<std::vector<std::string>> queued;
  std::vector<std::pair<std::string, bool>> watched;
  bool watch_touched = false;
  // In a cluster (stage 3): each watched key's write count as a majority held
  // it at WATCH, which the EXEC's agreement checks.
  std::map<std::string, uint64_t> watched_serials;
  // CLIENT STRICT ON (ruling 37): every read on this connection is confirmed
  // with a majority of its key's replicas before it is answered.
  bool strict = false;
  // In a cluster, the SHA an EVALSHA just looked for in the cluster's script
  // registers (ruling 39): run again, it does not look a second time.
  std::string script_looked_up;
  // In a cluster, a SUBSCRIBE just held until the other nodes route its names
  // here: run again, it is not held a second time.
  bool subscribe_routed = false;
};

// MIGRATE's work off the database's lock (ruling 31): the target, the keys
// read under the lock with their DUMP payloads and remaining lives, and how
// they go. The connection talks to the target; the database then finishes
// the command (Database::finish_migrate).
struct MigrateJob {
  struct Item {
    std::string key;
    std::string payload;
    // Remaining life in ms; zero: none.
    int64_t ttl_ms = 0;
  };
  std::string host;
  std::string port;
  int64_t target_db = 0;
  int64_t timeout_ms = 1000;
  bool copy = false;
  bool replace = false;
  std::optional<std::string> username;
  std::optional<std::string> password;
  // The database the keys were read from.
  size_t source_db = 0;
  std::vector<Item> items;
};

// One command's call: its arguments (its name first), the connection's
// session, the database it runs against, and the reply it writes.
struct Call {
  Call(Session& session_, Database& database_, keyspace::Keyspace& keys_, resp::Reply& reply_, const std::vector<std::string>& args_)
      : session(session_), database(database_), keys(keys_), reply(reply_), args(args_) {}

  Session& session;
  Database& database;
  keyspace::Keyspace& keys;
  resp::Reply& reply;
  const std::vector<std::string>& args;
  // The number of the database `keys` is.
  size_t db = 0;

  // A keyspace notification for `key` in this call's database (Database::
  // notify_locked). Called after the change it announces.
  void notify(char cls, std::string_view event, std::string_view key);
  // For INFO's counters: a name read beside those the command names (SORT's
  // patterns), and a key deleted for an expiry given in the past.
  void looked_up(bool found);
  void expired();

  // A blocking command (BLPOP and its kin). Serving a waiter that a write woke
  // here (XREAD; a blocking write is proposed again instead), `ready_key` is
  // the key that became ready: the command is served only if it holds the
  // type it waits for, and then runs over every key it names, as Valkey
  // reruns it. A blocking command that finds nothing to take writes no reply
  // and sets `blocked`, the keys it waits on and its timeout in seconds (zero:
  // for ever); the database then parks it, or answers its timeout reply at
  // once where it may not wait.
  const std::string* ready_key = nullptr;
  bool blocked = false;
  std::vector<std::string> block_keys;
  double block_seconds = 0;
  // Its timeout reply is a null bulk string (BLMOVE, BRPOPLPUSH), not a null array.
  bool block_null_bulk = false;
  // The arguments the parked command is run with when woken, when they differ
  // from those it came with (XREAD's "$" made the id it stood for).
  std::optional<std::vector<std::string>> block_args;
  // MIGRATE with keys to move writes no reply: its job goes to the
  // connection.
  std::optional<MigrateJob> migrate;
  // The error it answers was counted already, by the command inside a script
  // that made it (CommandStats).
  bool error_counted = false;
  // The bytes it pushed to its own connection (a subscription's confirmation,
  // a message published to itself): part of its reply's size.
  size_t pushed = 0;
};

using Handler = void (*)(Call&);
// The class of a command whose class depends on its arguments (SET NX).
using Classifier = Class (*)(const std::vector<std::string>&);
// The keys of a command whose keys the positions cannot give (numkeys).
using KeyFinder = std::vector<std::string_view> (*)(const std::vector<std::string>&);
// Whether argument `i` of a call is a secret, which MONITOR and the command
// logs show as "(redacted)".
using SecretMark = bool (*)(const std::vector<std::string>& args, size_t i);

struct Spec {
  // Lower case, as Valkey names it in errors and COMMAND.
  std::string_view name;
  // Valkey's convention: N exactly N arguments with the name; -N at least N.
  int arity;
  // COMMAND's flags, space-separated: "write denyoom", "readonly fast".
  std::string_view flags;
  // The first and last key's argument index (last -1: the final argument) and
  // the step between keys; 0, 0, 0 for none.
  int first_key;
  int last_key;
  int step;
  Class cls;
  Handler handler;
  Classifier classify = nullptr;
  KeyFinder find_keys = nullptr;
  // Set for every command that can carry a secret.
  SecretMark secret = nullptr;
};

// The command named `name`, in any case, or null.
const Spec* find_spec(std::string_view name) noexcept;
std::span<const Spec> all_specs() noexcept;
// The class of this call of `spec`.
Class class_of(const Spec& spec, const std::vector<std::string>& args);
// The key arguments of this call of `spec`, by its first, last and step.
std::vector<std::string_view> keys_of(const Spec& spec, const std::vector<std::string>& args);

}  // namespace mimir::command
