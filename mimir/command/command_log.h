//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <span>
#include <string>
#include <vector>

namespace mimir::command {

// Valkey's command logs, as COMMANDLOG names them; the slow one is SLOWLOG by
// its older name.
enum class LogType : uint8_t { slow, large_request, large_reply };
inline constexpr size_t log_types = 3;

// One of those logs. It keeps the newest commands whose measure met the log's
// threshold, each under a number that only ever rises. A plain value, per node
// and in memory: whoever holds it guards it, decides what is logged and tells it the time.
class CommandLog {
 public:
  struct Entry {
    uint64_t id = 0;
    uint64_t unix_seconds = 0;
    // Microseconds the command ran for, or the bytes of its request or reply.
    uint64_t value = 0;
    std::vector<std::string> args;
    // The client's address and its CLIENT SETNAME name.
    std::string address;
    std::string name;
    // How many arguments the command had, its name included; `args` may hold
    // fewer.
    size_t given = 0;
  };

  // Valkey's bounds on what an entry holds of a command.
  static constexpr size_t max_args = 32;
  static constexpr size_t max_arg_bytes = 128;

  // A command's arguments as an entry keeps them: at most `max_args`, the
  // last then saying how many more there were; each at most `max_arg_bytes`,
  // then saying how many more it had.
  static std::vector<std::string> kept(std::span<const std::string> args);

  // Adds a command as the newest and forgets the oldest past `max_len`. With
  // `max_len` zero nothing is kept and no number is used.
  void add(uint64_t unix_seconds, uint64_t value, std::span<const std::string> args, std::string address, std::string name, size_t max_len);
  // The same for an entry made earlier, its arguments already as `kept` gives
  // them: it takes the next number, whatever its own.
  void add(Entry entry, size_t max_len);
  // Empties the log; its numbering goes on.
  void reset() noexcept;
  size_t size() const noexcept;
  // The newest first, `count` of them at most.
  std::vector<Entry> newest(size_t count) const;

 private:
  // Newest at the front.
  std::deque<Entry> _entries;
  uint64_t _next = 0;
};

}  // namespace mimir::command
