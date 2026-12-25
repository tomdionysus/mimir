//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

#include "mimir/command/command_log.h"

#include <algorithm>
#include <utility>

namespace mimir::command {

std::vector<std::string> CommandLog::kept(std::span<const std::string> args) {
  std::vector<std::string> out;
  const size_t count = std::min(args.size(), max_args);
  out.reserve(count);
  for (size_t i = 0; i < count; ++i) {
    // The last place says how many it stands for, itself included.
    if (count != args.size() && i + 1 == count) {
      out.push_back("... (" + std::to_string(args.size() - count + 1) + " more arguments)");
    } else if (args[i].size() > max_arg_bytes) {
      out.push_back(args[i].substr(0, max_arg_bytes) + "... (" + std::to_string(args[i].size() - max_arg_bytes) + " more bytes)");
    } else {
      out.push_back(args[i]);
    }
  }
  return out;
}

void CommandLog::add(uint64_t unix_seconds, uint64_t value, std::span<const std::string> args, std::string address, std::string name, size_t max_len) {
  add(Entry{0, unix_seconds, value, kept(args), std::move(address), std::move(name), args.size()}, max_len);
}

void CommandLog::add(Entry entry, size_t max_len) {
  if (max_len == 0) return;
  entry.id = _next++;
  _entries.push_front(std::move(entry));
  while (_entries.size() > max_len) _entries.pop_back();
}

void CommandLog::reset() noexcept { _entries.clear(); }

size_t CommandLog::size() const noexcept { return _entries.size(); }

std::vector<CommandLog::Entry> CommandLog::newest(size_t count) const {
  const size_t n = std::min(count, _entries.size());
  return {_entries.begin(), _entries.begin() + static_cast<std::ptrdiff_t>(n)};
}

}  // namespace mimir::command
