//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

#include "mimir/keyspace/keyspace.h"

#include <algorithm>

#include "mimir/keyspace/slot.h"

namespace mimir::keyspace {

std::string_view type_name(Type type) noexcept {
  switch (type) {
    case Type::string:
      return "string";
    case Type::list:
      return "list";
    case Type::hash:
      return "hash";
    case Type::set:
      return "set";
    case Type::zset:
      return "zset";
    case Type::stream:
      return "stream";
  }
  return "none";
}

std::optional<Type> type_named(std::string_view name) noexcept {
  for (const Type type : {Type::string, Type::list, Type::hash, Type::set, Type::zset, Type::stream}) {
    const auto known = type_name(type);
    if (std::equal(name.begin(), name.end(), known.begin(), known.end(), [](char a, char b) { return (a >= 'A' && a <= 'Z' ? a + ('a' - 'A') : a) == b; }))
      return type;
  }
  return std::nullopt;
}

uint64_t position_of(std::string_view key) noexcept {
  uint64_t hash = 0xcbf29ce484222325ull;
  for (unsigned char c : key) {
    hash ^= c;
    hash *= 0x100000001b3ull;
  }
  return (static_cast<uint64_t>(key_slot(key)) << 48) | (hash >> 16);
}

Keyspace::Keyspace(const dannan::contract::WallClock& wall) : _wall(wall) {}

void Keyspace::forget(Map::iterator it) {
  if (it->second.expires_at) --_expiring;
  --_slot_keys[it->first.first >> 48];
  _keys.erase(it);
}

void Keyspace::forget_expired(Map::iterator it) {
  if (!_listener.expired) {
    forget(it);
    return;
  }
  const std::string key = it->first.second;
  forget(it);
  _listener.expired(key);
}

Entry* Keyspace::find(std::string_view key) {
  auto it = _keys.find(std::pair<uint64_t, std::string_view>(position_of(key), key));
  if (it == _keys.end()) return nullptr;
  if (expired(it->second)) {
    forget_expired(it);
    return nullptr;
  }
  return &it->second;
}

bool Keyspace::contains(std::string_view key) const {
  auto it = _keys.find(std::pair<uint64_t, std::string_view>(position_of(key), key));
  return it != _keys.end() && !expired(it->second);
}

Entry& Keyspace::put(std::string_view key, Entry entry) {
  const uint64_t position = position_of(key);
  auto it = _keys.find(std::pair<uint64_t, std::string_view>(position, key));
  // An expired entry written over has expired first; the key is then new.
  if (it != _keys.end() && expired(it->second)) {
    forget_expired(it);
    it = _keys.end();
  }
  if (entry.expires_at) ++_expiring;
  if (it == _keys.end()) {
    if (_slot_keys.empty()) _slot_keys.resize(slot_count);
    Entry& stored = _keys.emplace(Key(position, std::string(key)), std::move(entry)).first->second;
    ++_slot_keys[position >> 48];
    if (_listener.created) _listener.created(key);
    return stored;
  }
  if (it->second.expires_at) --_expiring;
  it->second = std::move(entry);
  return it->second;
}

bool Keyspace::erase(std::string_view key) {
  auto it = _keys.find(std::pair<uint64_t, std::string_view>(position_of(key), key));
  if (it == _keys.end()) return false;
  if (expired(it->second)) {
    forget_expired(it);
    return false;
  }
  forget(it);
  return true;
}

void Keyspace::rename(std::string_view from, std::string_view to) {
  auto it = _keys.find(std::pair<uint64_t, std::string_view>(position_of(from), from));
  if (it == _keys.end()) return;
  Entry entry = std::move(it->second);
  forget(it);
  put(to, std::move(entry));
}

void Keyspace::clear() noexcept {
  _keys.clear();
  _expiring = 0;
  _slot_keys.clear();
  _slot_keys.shrink_to_fit();
  _expire_cursor = 0;
}

size_t Keyspace::slot_size(uint16_t slot) const noexcept { return slot < _slot_keys.size() ? _slot_keys[slot] : 0; }

ScanPage Keyspace::scan(uint64_t cursor, size_t count, std::optional<Type> type, std::optional<uint64_t> until) {
  ScanPage page;
  if (count == 0) count = 1;
  auto it = _keys.lower_bound(std::pair<uint64_t, std::string_view>(cursor, std::string_view()));
  // A page ends between positions, never inside one, so keys that share a
  // position (a hash collision) are returned together.
  size_t examined = 0;
  uint64_t last = 0;
  while (it != _keys.end()) {
    if (until && it->first.first >= *until) {
      page.cursor = *until;
      return page;
    }
    if (examined >= count && it->first.first != last) break;
    ++examined;
    last = it->first.first;
    auto here = it++;
    if (expired(here->second)) {
      forget_expired(here);
      continue;
    }
    if (type && here->second.type() != *type) continue;
    page.keys.push_back(here->first.second);
  }
  if (it == _keys.end()) {
    page.cursor = until ? *until : 0;
  } else {
    page.cursor = it->first.first;
    // A key at position zero is only ever the first; a later cursor of zero
    // would read as complete, so it cannot arise past the first page.
    if (page.cursor == 0) page.cursor = 1;
  }
  return page;
}

uint64_t Keyspace::walk(uint64_t cursor, size_t budget, const std::function<bool(const std::string& key, const Entry& entry)>& visit) const {
  size_t examined = 0;
  bool enough = budget == 0;
  uint64_t last = cursor;
  for (auto it = _keys.lower_bound(std::pair<uint64_t, std::string_view>(cursor, std::string_view())); it != _keys.end(); ++it) {
    const uint64_t position = it->first.first;
    // As scan(): keys that share a position go together, and zero is the end.
    if (enough && examined > 0 && position != last) return position;
    last = position;
    ++examined;
    if (!expired(it->second) && !visit(it->first.second, it->second)) enough = true;
    if (examined >= budget) enough = true;
  }
  return 0;
}

const Entry* Keyspace::peek(std::string_view key) const {
  const auto it = _keys.find(std::pair<uint64_t, std::string_view>(position_of(key), key));
  return it == _keys.end() || expired(it->second) ? nullptr : &it->second;
}

std::vector<std::string> Keyspace::keys() {
  std::vector<std::string> out;
  out.reserve(_keys.size());
  for (auto it = _keys.begin(); it != _keys.end();) {
    auto here = it++;
    if (expired(here->second)) {
      forget_expired(here);
      continue;
    }
    out.push_back(here->first.second);
  }
  return out;
}

std::optional<std::string> Keyspace::random_key(uint64_t seed) {
  // A random position, then the first live key at or after it, wrapping. Each
  // key passed has expired and is removed, so the search ends.
  auto it = _keys.lower_bound(std::pair<uint64_t, std::string_view>(seed, std::string_view()));
  while (!_keys.empty()) {
    if (it == _keys.end()) it = _keys.begin();
    if (!expired(it->second)) return it->first.second;
    auto here = it++;
    forget_expired(here);
  }
  return std::nullopt;
}

size_t Keyspace::expire_step(size_t budget) {
  size_t removed = 0;
  size_t examined = 0;
  auto it = _keys.lower_bound(std::pair<uint64_t, std::string_view>(_expire_cursor, std::string_view()));
  size_t visited = 0;
  // Once round at most, by the size there was: removing keys shrinks it.
  const size_t round = _keys.size();
  while (examined < budget && _expiring > 0 && visited < round) {
    if (it == _keys.end()) it = _keys.begin();
    ++visited;
    auto here = it++;
    if (!here->second.expires_at) continue;
    ++examined;
    if (expired(here->second)) {
      forget_expired(here);
      ++removed;
    }
  }
  _expire_cursor = it == _keys.end() ? 0 : it->first.first;
  return removed;
}

}  // namespace mimir::keyspace
