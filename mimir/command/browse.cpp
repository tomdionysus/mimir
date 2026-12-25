//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

#include "mimir/command/browse.h"

#include <type_traits>

#include "mimir/command/args.h"
#include "mimir/command/database.h"
#include "mimir/keyspace/glob.h"

namespace mimir::command {

namespace {

// What is left to give of one value.
class Allowance {
 public:
  // Whether another element may be given; once not, the view is cut short.
  bool another() {
    if (_items == 0 || _bytes == 0) _cut = true;
    if (_cut) return false;
    --_items;
    return true;
  }
  std::string take(std::string_view piece) {
    const auto given = head_of(piece, _bytes);
    if (given.size() < piece.size()) {
      _cut = true;
      _bytes = 0;
    } else {
      _bytes -= given.size();
    }
    return std::string(given);
  }
  bool cut() const noexcept { return _cut; }

 private:
  size_t _items = view_items;
  size_t _bytes = view_bytes;
  bool _cut = false;
};

struct Head {
  Allowance& allowed;

  decltype(KeyView::value) operator()(const std::string& s) const { return allowed.take(s); }
  decltype(KeyView::value) operator()(const keyspace::List& list) const { return items(list); }
  // One member past the allowance, so that a cut is seen.
  decltype(KeyView::value) operator()(const keyspace::Set& set) const { return items(set.first(view_items + 1)); }
  decltype(KeyView::value) operator()(const keyspace::Hash& hash) const {
    KeyView::Fields out;
    for (const auto& [field, value] : hash) {
      if (!allowed.another()) break;
      out.fields.push_back(pair(field, value));
    }
    return out;
  }
  decltype(KeyView::value) operator()(const keyspace::SortedSet& set) const {
    KeyView::Scored out;
    for (size_t rank = 0; rank < set.size() && allowed.another(); ++rank) {
      const auto& item = set.at(rank);
      out.members.push_back({item.score, allowed.take(item.member)});
    }
    return out;
  }
  // Each field counts as an element, for an entry may hold any number.
  decltype(KeyView::value) operator()(const keyspace::Stream& stream) const {
    KeyView::Entries out;
    for (const auto& [id, fields] : stream.entries) {
      if (!allowed.another()) break;
      auto& given = out.entries.emplace_back(id, KeyView::Pairs{}).second;
      for (size_t i = 0; i + 1 < fields.size() && allowed.another(); i += 2) given.push_back(pair(fields[i], fields[i + 1]));
    }
    return out;
  }

 private:
  template <class Elements>
  KeyView::Items items(const Elements& elements) const {
    KeyView::Items out;
    for (const auto& element : elements) {
      if (!allowed.another()) break;
      out.items.push_back(allowed.take(element));
    }
    return out;
  }
  std::pair<std::string, std::string> pair(std::string_view field, std::string_view value) const {
    auto first = allowed.take(field);
    return {std::move(first), allowed.take(value)};
  }
};

}  // namespace

// The encoding Valkey would report for a value of this shape.
std::string_view encoding_of(const keyspace::Entry& entry) {
  switch (entry.type()) {
    case keyspace::Type::string: {
      const auto& s = std::get<std::string>(entry.value);
      if (s.size() <= 20 && parse_integer(s)) return "int";
      return s.size() <= 44 ? "embstr" : "raw";
    }
    case keyspace::Type::list:
      // As its encoding is, which converts both ways as Valkey's does.
      return std::get<keyspace::List>(entry.value).quicklist() ? "quicklist" : "listpack";
    case keyspace::Type::hash:
      // As its encoding is: a listpack until a write made it a hash table.
      return std::get<keyspace::Hash>(entry.value).table() ? "hashtable" : "listpack";
    case keyspace::Type::set:
      switch (std::get<keyspace::Set>(entry.value).shape()) {
        case keyspace::Set::Shape::integers:
          return "intset";
        case keyspace::Set::Shape::small:
          return "listpack";
        case keyspace::Set::Shape::large:
          return "hashtable";
      }
      break;
    case keyspace::Type::zset:
      // As its encoding is: a listpack until a new member made it a skiplist.
      return std::get<keyspace::SortedSet>(entry.value).skiplist() ? "skiplist" : "listpack";
    case keyspace::Type::stream:
      return "stream";
  }
  return "raw";
}

std::string_view head_of(std::string_view text, size_t most) noexcept {
  if (text.size() <= most) return text;
  size_t end = most;
  // Back over continuation bytes to the character's first, at most three: more
  // is no UTF-8, and is cut where asked.
  while (end > 0 && most - end < 3 && (static_cast<uint8_t>(text[end]) & 0xc0) == 0x80) --end;
  if ((static_cast<uint8_t>(text[end]) & 0xc0) == 0x80) end = most;
  return text.substr(0, end);
}

KeyInfo key_info_of(const std::string& key, const keyspace::Entry& entry) {
  KeyInfo info{key, entry.type(), entry.expires_at, 0};
  info.length = std::visit(
      [](const auto& value) -> uint64_t {
        if constexpr (std::is_same_v<std::decay_t<decltype(value)>, keyspace::Stream>)
          return value.entries.size();
        else
          return value.size();
      },
      entry.value);
  return info;
}

KeyView key_view_of(const std::string& key, const keyspace::Entry& entry) {
  Allowance allowed;
  KeyView view;
  view.about = key_info_of(key, entry);
  view.encoding = encoding_of(entry);
  view.value = std::visit(Head{allowed}, entry.value);
  view.truncated = allowed.cut();
  return view;
}

KeyPage Database::search_keys(const KeySearch& search) {
  dannan::contract::Lock lock(_mutex);
  KeyPage page;
  page.next = db_locked(search.db).walk(search.cursor, search_budget, [&](const std::string& key, const keyspace::Entry& entry) {
    if ((!search.type || entry.type() == *search.type) && (!search.match || keyspace::glob_match(*search.match, key)))
      page.keys.push_back(key_info_of(key, entry));
    return page.keys.size() < search.limit;
  });
  return page;
}

std::optional<KeyView> Database::view_key(size_t db, const std::string& key) {
  dannan::contract::Lock lock(_mutex);
  const auto* entry = db_locked(db).peek(key);
  if (!entry) return std::nullopt;
  return key_view_of(key, *entry);
}

}  // namespace mimir::command
