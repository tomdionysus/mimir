//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

#pragma once

#include <compare>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "dannan/contract/hlc.h"
#include "dannan/identity/node_id.h"

// A plain string key that any replica may write without asking the others.
//
// The rule: the key is what its writes give when replayed in stamp order, each
// judged at its own stamp. So replicas that have the same writes hold the same
// key, whatever order the writes came in, and merging two copies is the union
// of their writes, replayed.
//
// - Before a write, if the expiry in force has passed at that write's stamp, the
//   key has ended: the write finds no key.
// - SET replaces the value and the expiry; with KEEPTTL, the value only.
// - EXPIRE and PERSIST change the expiry of a live key.
// - DEL removes the value its node had seen, and no newer one.
//
// What is kept: the bytes of the newest SET only, and every write from the last
// SET without KEEPTTL on, so an ordinary key keeps one write. The EXPIREs after it
// are all kept, as an earlier one may be why a later one found the key alive.
// fold() ends that, once no earlier write can come.
//
// Reads no clock: the caller gives the time. Not thread-safe: its owner
// serialises access.
namespace mimir::keyspace {

// A write's place in the one order: the hybrid clock, then the node.
struct WriteStamp {
  dannan::contract::HlcStamp at;
  dannan::identity::NodeId node;
  auto operator<=>(const WriteStamp&) const = default;
};

struct StringWrite {
  enum class Kind : uint8_t { set, set_keep_ttl, del, expire, persist };
  Kind kind = Kind::set;
  WriteStamp stamp = {};
  // set and set_keep_ttl.
  std::string value = {};
  // set (none: it never expires) and expire: Unix milliseconds.
  std::optional<uint64_t> expires_at = std::nullopt;
  // del: the newest SET its node had.
  WriteStamp seen = {};
  bool operator==(const StringWrite&) const = default;
};

// One write, as a batch carries it to another replica. Reading refuses, with
// none, anything encode() would not have written.
std::vector<uint8_t> encode(const StringWrite& write);
std::optional<StringWrite> decode_string_write(std::span<const uint8_t> bytes);

class MergedString {
 public:
  struct Live {
    // Into this object: until it next changes.
    std::string_view value;
    // The SET that wrote it: what a DEL made from this read has seen.
    WriteStamp written;
    std::optional<uint64_t> expires_at;
  };

  // The key as a client reads it at `now_ms`; none: it is not there.
  std::optional<Live> read(uint64_t now_ms) const;

  // Takes one write, in any order; one already here changes nothing. False, and
  // nothing changed: it is at or below the settled stamp, so it should have been
  // here before and only its owner can say what it is.
  [[nodiscard]] bool apply(StringWrite write);

  // Takes another copy's writes. Each copy must hold every write at or below its
  // own settled stamp, as fold() requires.
  void merge(const MergedString& other);

  // Replays the writes at or below `settled` for good. Precondition: every write
  // at or below it, from every replica, is here. An earlier stamp than the last
  // changes nothing.
  void fold(dannan::contract::HlcStamp settled);

  // Nothing is held: the record may be forgotten.
  bool empty() const noexcept { return !_base.live && _writes.empty(); }

  size_t writes_held() const noexcept { return _writes.size(); }
  size_t bytes_held() const noexcept { return _value.size(); }

  bool operator==(const MergedString&) const = default;

  // The whole copy, for a replica that has none or has missed writes. Equal
  // copies have equal bytes, and reading refuses, with none, any others.
  std::vector<uint8_t> encode() const;
  static std::optional<MergedString> decode(std::span<const uint8_t> bytes);

 private:
  // A write without its bytes.
  struct Mark {
    WriteStamp stamp;
    StringWrite::Kind kind = StringWrite::Kind::set;
    std::optional<uint64_t> expires_at;
    WriteStamp seen;
    bool operator==(const Mark&) const = default;
  };
  // The key part way through a replay.
  struct Point {
    bool live = false;
    WriteStamp written;
    std::optional<uint64_t> expires_at;
    bool operator==(const Point&) const = default;

    void end() { *this = Point{}; }
    void end_by(uint64_t ms) {
      if (live && expires_at && *expires_at <= ms) end();
    }
    void replay(const Mark& mark);
  };

  static bool sets(const Mark& mark) noexcept { return mark.kind == StringWrite::Kind::set || mark.kind == StringWrite::Kind::set_keep_ttl; }
  // The SET whose bytes `_value` is; none: no SET is held.
  std::optional<WriteStamp> newest_set() const;
  void insert(const Mark& mark);
  // Drops what cannot matter whatever comes later.
  void trim();

  // Every write at or below `_settled`, replayed.
  Point _base;
  dannan::contract::HlcStamp _settled;
  // The writes past it, in stamp order.
  std::vector<Mark> _writes;
  // The newest SET's bytes; empty once a DEL that had seen it is here.
  std::string _value;
};

}  // namespace mimir::keyspace
