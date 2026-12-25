//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace mimir::command {

class Database;
struct Session;

// What INFO answers, as values: sections of named figures. The command renders
// it as Valkey's text; whoever wants the figures reads them here and parses no
// text.
struct Info {
  // A measure told to a fixed number of decimal places.
  struct Decimal {
    double value = 0;
    int places = 0;
    bool operator==(const Decimal&) const = default;
  };
  using Scalar = std::variant<uint64_t, Decimal, std::string>;
  // Several figures under one name ("calls=1,usec=3").
  using Fields = std::vector<std::pair<std::string, Scalar>>;
  using Numbers = std::vector<uint64_t>;
  using Value = std::variant<uint64_t, Decimal, std::string, Fields, Numbers>;
  struct Section {
    std::string title;
    std::vector<std::pair<std::string, Value>> figures;
  };
  std::vector<Section> sections;
};

// The sections `asked` names, in any case, as INFO's arguments choose them:
// "all" or "everything" is every section Mimir keeps; none, or "default",
// leaves out each command's counters and latencies, as Valkey does. Called
// under the database's lock.
Info info_of(Database& database, const std::vector<std::string>& asked, uint64_t now_ms);
std::string info_text(const Info& info);

// What CLIENT LIST tells of one connection, as values: the fields Mimir keeps.
struct ClientInfo {
  int64_t id = 0;
  std::string address;
  std::string name;
  uint64_t age_seconds = 0;
  uint64_t idle_seconds = 0;
  uint64_t db = 0;
  uint64_t subscriptions = 0;
  uint64_t shard_subscriptions = 0;
  // The commands queued since MULTI; none outside a transaction.
  std::optional<uint64_t> queued;
  uint64_t watched = 0;
  std::string last_command;
  std::string user;
  int protocol = 2;
  std::string lib_name;
  std::string lib_version;
  uint64_t commands = 0;
  bool strict = false;
};

// One database that holds keys, as this node's view has it.
struct KeyspaceInfo {
  uint64_t db = 0;
  uint64_t keys = 0;
  uint64_t expires = 0;
};

// One setting as CONFIG GET has it.
struct SettingInfo {
  std::string name;
  std::string value;
  // Changed on every node, by agreement; otherwise on this node only.
  bool cluster_wide = false;
};

// One ACL user, without its passwords or their hashes: only how many it has.
struct UserInfo {
  std::string name;
  bool enabled = false;
  bool nopass = false;
  bool skip_sanitize = false;
  uint64_t passwords = 0;
  // What ACL LIST shows after the flags and the hashes.
  std::string rules;
  // It can sign in and run ACL SETUSER.
  bool administers = false;
};
struct UsersInfo {
  // How many changes to the users have committed, the same on every node; 0
  // while they are those the settings seed.
  uint64_t serial = 0;
  std::vector<UserInfo> users;
};

ClientInfo client_info_of(const Session& session, uint64_t now_ms);
// Its line of CLIENT LIST, in Valkey's field order.
std::string client_text(const ClientInfo& client);

}  // namespace mimir::command
