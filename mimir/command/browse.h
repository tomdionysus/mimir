//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "mimir/keyspace/keyspace.h"

// Looking through the keys as values, for whoever parses no reply (the admin
// API's key browser). It changes nothing: no look-up is counted and an expired
// key is passed over, not removed.
namespace mimir::command {

// The encoding Valkey would report for a value of this shape.
std::string_view encoding_of(const keyspace::Entry& entry);

struct KeyInfo {
  std::string key;
  keyspace::Type type = keyspace::Type::string;
  // Unix milliseconds; none: the key never expires.
  std::optional<uint64_t> expires_at;
  // A string's bytes, or how many elements the value holds.
  uint64_t length = 0;
};

// Which keys to look for. `cursor` is zero, or a page's `next`.
struct KeySearch {
  size_t db = 0;
  uint64_t cursor = 0;
  size_t limit = 100;
  // A glob, as SCAN's MATCH.
  std::optional<std::string> match;
  std::optional<keyspace::Type> type;
};

// SCAN's promise: a key present for the whole of a search is found. A page may
// be short, or empty, and still not the last.
struct KeyPage {
  std::vector<KeyInfo> keys;
  // Where the next page starts; zero: the search is complete.
  uint64_t next = 0;
};

// Keys examined for one page at most: every command waits while a page looks, so
// a pattern few keys match must not make it look for long.
inline constexpr size_t search_budget = 1'000;

// One key and the first part of its value.
struct KeyView {
  using Pairs = std::vector<std::pair<std::string, std::string>>;
  struct Items {
    std::vector<std::string> items;
  };
  struct Fields {
    Pairs fields;
  };
  struct Scored {
    std::vector<keyspace::SortedSet::Item> members;
  };
  struct Entries {
    std::vector<std::pair<keyspace::StreamId, Pairs>> entries;
  };
  KeyInfo about;
  std::string_view encoding;
  // A string; a list's elements or a set's members; a hash's fields; a sorted
  // set's members, lowest first; a stream's entries, oldest first.
  std::variant<std::string, Items, Fields, Scored, Entries> value;
  // Not all of it: the last piece given may be cut short too.
  bool truncated = false;
};

// The most of a value a view gives: elements, and bytes in all.
inline constexpr size_t view_items = 100;
inline constexpr size_t view_bytes = 64 * 1024;

KeyInfo key_info_of(const std::string& key, const keyspace::Entry& entry);
KeyView key_view_of(const std::string& key, const keyspace::Entry& entry);

// The first `most` bytes of `text`, less any part of a UTF-8 character that
// they would end in.
std::string_view head_of(std::string_view text, size_t most) noexcept;

}  // namespace mimir::command
