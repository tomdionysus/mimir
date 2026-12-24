//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

#pragma once

#include <algorithm>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>

namespace mimir::command {

// What INFO's commandstats, errorstats and keyspace counters count: each
// command's runs, the error replies by name, and the keys reads looked up. A value: whoever holds it guards it.
class CommandStats {
 public:
  struct Line {
    uint64_t calls = 0;
    uint64_t usec = 0;
    // Refused before it ran, which is no call.
    uint64_t rejected = 0;
    // Calls that ended with an error.
    uint64_t failed = 0;
  };
  // A script may answer errors of any name: past this many the rest are
  // counted under one, as Valkey counts them.
  static constexpr size_t max_error_names = 128;
  static constexpr const char* overflow = "ERRORSTATS_OVERFLOW";

  void ran(const std::string& command, uint64_t usec) {
    Line& line = _commands[command];
    ++line.calls;
    line.usec += usec;
    ++_calls;
  }
  void failed(const std::string& command) { ++_commands[command].failed; }
  void rejected(const std::string& command) { ++_commands[command].rejected; }

  // Names a read looked up, and what it found; keys whose time had passed.
  void looked_up(uint64_t hits, uint64_t misses) {
    _hits += hits;
    _misses += misses;
  }
  void expired(uint64_t keys) { _expired_keys += keys; }

  // One error reply as sent ("-ERR no such key\r\n").
  void error(std::string_view reply) { count(error_name(reply), 1); }

  void merge(const CommandStats& other) {
    for (const auto& [name, more] : other._commands) {
      Line& line = _commands[name];
      line.calls += more.calls;
      line.usec += more.usec;
      line.rejected += more.rejected;
      line.failed += more.failed;
    }
    _calls += other._calls;
    _hits += other._hits;
    _misses += other._misses;
    _expired_keys += other._expired_keys;
    for (const auto& [name, times] : other._errors) count(name, times);
  }

  const std::map<std::string, Line>& commands() const noexcept { return _commands; }
  const std::map<std::string, uint64_t>& errors() const noexcept { return _errors; }
  uint64_t calls() const noexcept { return _calls; }
  uint64_t error_replies() const noexcept { return _error_replies; }
  uint64_t hits() const noexcept { return _hits; }
  uint64_t misses() const noexcept { return _misses; }
  uint64_t expired_keys() const noexcept { return _expired_keys; }

 private:
  // The reply's first word, made safe for a line of INFO; ERR when it is all
  // one word, which names no error.
  static std::string error_name(std::string_view reply) {
    if (!reply.empty() && reply.front() == '-') reply.remove_prefix(1);
    const size_t space = reply.find(' ');
    if (space == std::string_view::npos || space == 0) return "ERR";
    std::string name(reply.substr(0, space));
    std::replace_if(name.begin(), name.end(), [](char c) { return c == ':' || c == '#' || c == '\r' || c == '\n'; }, '_');
    return name;
  }

  void count(const std::string& name, uint64_t times) {
    _error_replies += times;
    const bool kept = _errors.contains(name) || _errors.size() - _errors.count(overflow) < max_error_names;
    _errors[kept ? name : overflow] += times;
  }

  std::map<std::string, Line> _commands;
  std::map<std::string, uint64_t> _errors;
  uint64_t _calls = 0;
  uint64_t _error_replies = 0;
  uint64_t _hits = 0;
  uint64_t _misses = 0;
  uint64_t _expired_keys = 0;
};

// What ACL refused, by why: INFO's acl_access_denied lines. Kept from the
// node's start, as Valkey's: CONFIG RESETSTAT leaves them.
struct AclDenials {
  uint64_t auth = 0;
  uint64_t command = 0;
  uint64_t key = 0;
  uint64_t channel = 0;

  void merge(const AclDenials& other) {
    auth += other.auth;
    command += other.command;
    key += other.key;
    channel += other.channel;
  }
};

}  // namespace mimir::command
