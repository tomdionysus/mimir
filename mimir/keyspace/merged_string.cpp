//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

#include "mimir/keyspace/merged_string.h"

#include <algorithm>
#include <iterator>
#include <utility>

#include "dannan/net/codec.h"

namespace mimir::keyspace {

namespace {

using dannan::net::Reader;
using dannan::net::Writer;
using Kind = StringWrite::Kind;

inline constexpr uint8_t format = 1;
// Beside a write's kind, and for the replayed part of a whole copy.
inline constexpr uint8_t has_expiry = 0x80;
inline constexpr uint8_t is_live = 1;

void put(Writer& out, const WriteStamp& stamp) {
  out.u64(stamp.at.value);
  out.fixed(stamp.node.bytes);
}

WriteStamp take_stamp(Reader& in) {
  WriteStamp stamp;
  stamp.at.value = in.u64();
  stamp.node.bytes = in.fixed<16>();
  return stamp;
}

// All of a write but its bytes: a StringWrite's or a mark's.
template <class Write>
void put_write(Writer& out, const Write& write) {
  out.u8(static_cast<uint8_t>(static_cast<uint8_t>(write.kind) | (write.expires_at ? has_expiry : 0)));
  put(out, write.stamp);
  if (write.expires_at) out.u64(*write.expires_at);
  if (write.kind == Kind::del) put(out, write.seen);
}

template <class Write>
void take_write(Reader& in, Write& write) {
  const uint8_t head = in.u8();
  const uint8_t kind = head & static_cast<uint8_t>(~has_expiry);
  if (kind > static_cast<uint8_t>(Kind::persist)) throw dannan::net::DecodeError("no such write");
  write.kind = static_cast<Kind>(kind);
  write.stamp = take_stamp(in);
  if (head & has_expiry) write.expires_at = in.u64();
  // An EXPIRE always says when, a SET may, and nothing else does.
  if (write.expires_at ? write.kind != Kind::set && write.kind != Kind::expire : write.kind == Kind::expire) {
    throw dannan::net::DecodeError("an expiry where none belongs, or none where one does");
  }
  if (write.kind != Kind::del) return;
  write.seen = take_stamp(in);
  if (write.seen >= write.stamp) throw dannan::net::DecodeError("a delete of what came after it");
}

void put_text(Writer& out, const std::string& text) { out.bytes({reinterpret_cast<const uint8_t*>(text.data()), text.size()}); }

// No larger than the message that carries it: a limit of its own would be one
// Redis does not have.
std::string take_text(Reader& in) {
  const auto bytes = in.view_bytes(in.remaining());
  return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}

}  // namespace

std::vector<uint8_t> encode(const StringWrite& write) {
  Writer out;
  out.u8(format);
  put_write(out, write);
  if (write.kind == Kind::set || write.kind == Kind::set_keep_ttl) put_text(out, write.value);
  return out.take();
}

std::optional<StringWrite> decode_string_write(std::span<const uint8_t> bytes) {
  try {
    Reader in(bytes);
    if (in.u8() != format) return std::nullopt;
    StringWrite write;
    take_write(in, write);
    if (write.kind == Kind::set || write.kind == Kind::set_keep_ttl) write.value = take_text(in);
    in.finish();
    return write;
  } catch (const dannan::net::DecodeError&) {
    return std::nullopt;
  }
}

std::vector<uint8_t> MergedString::encode() const {
  Writer out;
  out.u8(format);
  out.u64(_settled.value);
  out.u8(static_cast<uint8_t>((_base.live ? is_live : 0) | (_base.expires_at ? has_expiry : 0)));
  if (_base.live) put(out, _base.written);
  if (_base.expires_at) out.u64(*_base.expires_at);
  out.u32(static_cast<uint32_t>(_writes.size()));
  for (const auto& mark : _writes) put_write(out, mark);
  put_text(out, _value);
  return out.take();
}

std::optional<MergedString> MergedString::decode(std::span<const uint8_t> bytes) {
  try {
    Reader in(bytes);
    if (in.u8() != format) return std::nullopt;
    MergedString key;
    key._settled.value = in.u64();
    const uint8_t flags = in.u8();
    if (flags & ~(is_live | has_expiry)) return std::nullopt;
    key._base.live = (flags & is_live) != 0;
    if (key._base.live) key._base.written = take_stamp(in);
    if (flags & has_expiry) key._base.expires_at = in.u64();
    if (key._base.live ? key._base.written.at > key._settled : key._base.expires_at.has_value()) return std::nullopt;
    // One the fold would have ended.
    if (key._base.expires_at && *key._base.expires_at <= key._settled.unix_ms()) return std::nullopt;
    // Not reserved: the count is only what the sender claims.
    for (uint32_t left = in.u32(); left > 0; --left) {
      Mark mark;
      take_write(in, mark);
      if (mark.stamp.at <= key._settled) return std::nullopt;
      if (!key._writes.empty() && mark.stamp <= key._writes.back().stamp) return std::nullopt;
      key._writes.push_back(mark);
    }
    key._value = take_text(in);
    in.finish();
    // Whatever trim() would drop should not have been sent.
    MergedString trimmed = key;
    trimmed.trim();
    if (trimmed != key) return std::nullopt;
    return key;
  } catch (const dannan::net::DecodeError&) {
    return std::nullopt;
  }
}

void MergedString::Point::replay(const Mark& mark) {
  end_by(mark.stamp.at.unix_ms());
  switch (mark.kind) {
    case StringWrite::Kind::set:
      *this = Point{true, mark.stamp, mark.expires_at};
      return;
    case StringWrite::Kind::set_keep_ttl:
      live = true;
      written = mark.stamp;
      return;
    case StringWrite::Kind::del:
      if (live && written <= mark.seen) end();
      return;
    case StringWrite::Kind::expire:
      if (live) expires_at = mark.expires_at;
      return;
    case StringWrite::Kind::persist:
      expires_at.reset();
      return;
  }
}

std::optional<MergedString::Live> MergedString::read(uint64_t now_ms) const {
  Point point = _base;
  for (const auto& mark : _writes) point.replay(mark);
  point.end_by(now_ms);
  if (!point.live) return std::nullopt;
  return Live{_value, point.written, point.expires_at};
}

bool MergedString::apply(StringWrite write) {
  if (write.stamp.at <= _settled) return false;
  const Mark mark{write.stamp, write.kind, write.expires_at, write.seen};
  if (sets(mark)) {
    const auto newest = newest_set();
    if (!newest || *newest < mark.stamp) _value = std::move(write.value);
  }
  insert(mark);
  trim();
  return true;
}

void MergedString::merge(const MergedString& other) {
  // The later fold has every write the earlier one has, up to its stamp.
  const bool theirs = _settled < other._settled;
  const auto settled = theirs ? other._settled : _settled;
  // Judged before anything moves: whose bytes are the newest SET's past the fold.
  const auto mine_newest = newest_set();
  const auto other_newest = other.newest_set();
  if (other_newest && (!mine_newest || *mine_newest < *other_newest)) _value = other._value;
  if (theirs) {
    _base = other._base;
    _settled = settled;
    std::erase_if(_writes, [settled](const Mark& mark) { return mark.stamp.at <= settled; });
  }
  for (const auto& mark : other._writes) {
    if (mark.stamp.at > settled) insert(mark);
  }
  trim();
}

void MergedString::fold(dannan::contract::HlcStamp settled) {
  if (settled <= _settled) return;
  const auto past = std::find_if(_writes.begin(), _writes.end(), [settled](const Mark& mark) { return mark.stamp.at > settled; });
  for (auto it = _writes.begin(); it != past; ++it) _base.replay(*it);
  _writes.erase(_writes.begin(), past);
  // Every write still to come is stamped later than this, so finds it ended.
  _base.end_by(settled.unix_ms());
  _settled = settled;
  trim();
}

std::optional<WriteStamp> MergedString::newest_set() const {
  const auto it = std::find_if(_writes.rbegin(), _writes.rend(), sets);
  if (it != _writes.rend()) return it->stamp;
  if (_base.live) return _base.written;
  return std::nullopt;
}

void MergedString::insert(const Mark& mark) {
  // Nearly always the newest, so looked for from the end.
  auto it = _writes.end();
  while (it != _writes.begin() && mark.stamp < std::prev(it)->stamp) --it;
  if (it != _writes.begin() && std::prev(it)->stamp == mark.stamp) return;
  _writes.insert(it, mark);
}

void MergedString::trim() {
  const auto whole = std::find_if(_writes.rbegin(), _writes.rend(), [](const Mark& mark) { return mark.kind == StringWrite::Kind::set; });
  if (whole != _writes.rend()) {
    _writes.erase(_writes.begin(), std::prev(whole.base()));
    _base.end();
  }
  const auto newest = newest_set();
  const bool deleted = newest && std::any_of(_writes.begin(), _writes.end(), [&newest](const Mark& mark) {
                         return mark.kind == StringWrite::Kind::del && *newest < mark.stamp && *newest <= mark.seen;
                       });
  if (!newest || deleted) std::string().swap(_value);
}

}  // namespace mimir::keyspace
