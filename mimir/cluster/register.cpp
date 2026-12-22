//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

#include "mimir/cluster/register.h"

#include <algorithm>
#include <limits>

#include "dannan/identity/crypto.h"
#include "dannan/net/codec.h"
#include "mimir/keyspace/slot.h"

namespace mimir::cluster {

namespace {

inline constexpr uint8_t format = 1;
inline constexpr uint8_t has_payload = 1;
inline constexpr uint8_t has_expiry = 2;
// A list held as a quicklist (DUMP's bytes cannot tell one node of a
// quicklist from a listpack). Records written before it was added lack it.
inline constexpr uint8_t is_quicklist = 4;
// Valkey's proto-max-bulk-len: no value or reply is larger.
inline constexpr size_t max_bulk = 512ull * 1024 * 1024;
// The entry that holds a record's bar and its count of drops, as two 64-bit
// numbers in its reply. No operation has its id (theirs are 40 bytes), and its
// issue time is the greatest that 0.2.1's test of age does not wrap.
inline constexpr std::string_view drops_id = "mimir/drops";
inline constexpr uint64_t drops_issued_ms = std::numeric_limits<uint64_t>::max() - applied_horizon_ms;

std::span<const uint8_t> bytes_of(std::string_view text) { return {reinterpret_cast<const uint8_t*>(text.data()), text.size()}; }

std::string text_of(std::span<const uint8_t> bytes) { return {reinterpret_cast<const char*>(bytes.data()), bytes.size()}; }

}  // namespace

Bytes name_of(uint16_t database, std::string_view key) {
  // Sized once: GCC 14 at -O3 misreads growing a vector just made.
  Bytes name(2 + key.size());
  name[0] = static_cast<uint8_t>(database >> 8);
  name[1] = static_cast<uint8_t>(database);
  std::copy(key.begin(), key.end(), name.begin() + 2);
  return name;
}

std::optional<std::pair<uint16_t, std::string>> parse_name(std::span<const uint8_t> name) {
  if (name.size() < 2) return std::nullopt;
  const auto database = static_cast<uint16_t>((name[0] << 8) | name[1]);
  return std::pair{database, text_of(name.subspan(2))};
}

dannan::agree::Slot shard_of_slot(uint16_t slot, uint32_t shards) { return static_cast<dannan::agree::Slot>((uint64_t{slot} * shards) / keyspace::slot_count); }

dannan::agree::Slot shard_of(std::string_view key, uint32_t shards) { return shard_of_slot(keyspace::key_slot(key), shards); }

dannan::agree::Slot slot_of_name(std::span<const uint8_t> name, uint32_t shards) {
  if (name.size() < 2) return dannan::agree::slot_of(name, shards);
  const auto key = name.subspan(2);
  return shard_of(std::string_view(reinterpret_cast<const char*>(key.data()), key.size()), shards);
}

const Applied* Record::find(std::string_view id) const noexcept {
  const auto found = std::find_if(applied.begin(), applied.end(), [id](const Applied& op) { return op.id == id; });
  return found == applied.end() ? nullptr : &*found;
}

std::optional<Bytes> encode(const Record& record) {
  if (record.empty()) return std::nullopt;
  dannan::net::Writer out;
  out.u8(format);
  out.u8(static_cast<uint8_t>((record.payload ? has_payload : 0) | (record.expires_at ? has_expiry : 0) | (record.quicklist ? is_quicklist : 0)));
  out.u64(record.serial);
  if (record.expires_at) out.u64(*record.expires_at);
  if (record.payload) out.bytes(bytes_of(*record.payload));
  out.u32(static_cast<uint32_t>(record.applied.size() + (record.drops ? 1 : 0)));
  if (record.drops) {
    dannan::net::Writer held;
    held.u64(record.bar_ms);
    held.u64(record.drops);
    out.bytes(bytes_of(drops_id));
    out.u64(drops_issued_ms);
    out.bytes(held.take());
  }
  for (const auto& op : record.applied) {
    out.bytes(bytes_of(op.id));
    out.u64(op.issued_ms);
    out.bytes(bytes_of(op.reply));
  }
  return out.take();
}

std::optional<Record> decode(std::span<const uint8_t> bytes) {
  try {
    dannan::net::Reader in(bytes);
    if (in.u8() != format) return std::nullopt;
    const uint8_t flags = in.u8();
    if (flags & ~(has_payload | has_expiry | is_quicklist)) return std::nullopt;
    Record record;
    record.quicklist = (flags & is_quicklist) != 0;
    record.serial = in.u64();
    if (flags & has_expiry) record.expires_at = in.u64();
    if (flags & has_payload) record.payload = text_of(in.view_bytes(max_bulk));
    const uint32_t count = in.u32();
    if (count > max_applied_ceiling) return std::nullopt;
    record.applied.reserve(count);
    for (uint32_t i = 0; i < count; ++i) {
      Applied op;
      op.id = text_of(in.view_bytes(max_operation_id));
      op.issued_ms = in.u64();
      op.reply = text_of(in.view_bytes(max_bulk));
      if (op.id == drops_id) {
        // Once at most, and only where something was dropped.
        dannan::net::Reader held(bytes_of(op.reply));
        const uint64_t bar = held.u64();
        const uint64_t drops = held.u64();
        held.finish();
        if (record.drops || !drops || op.issued_ms != drops_issued_ms) return std::nullopt;
        record.bar_ms = bar;
        record.drops = drops;
        continue;
      }
      record.applied.push_back(std::move(op));
    }
    in.finish();
    // An empty record is never a value: encode() gives none for it.
    if (record.empty()) return std::nullopt;
    return record;
  } catch (const dannan::net::DecodeError&) {
    return std::nullopt;
  }
}

std::optional<Record> decode_value(const std::optional<Bytes>& value) {
  if (!value) return Record{};
  return decode(*value);
}

Record successor(const Record& base, bool wrote) {
  Record out;
  out.applied = base.applied;
  out.drops = base.drops;
  out.bar_ms = base.bar_ms;
  out.serial = base.serial + (wrote ? 1 : 0);
  return out;
}

bool note_applied(Record& record, Applied applied, Drops drops, size_t limit) {
  const auto aged = [&applied](const Applied& op) { return op.issued_ms + applied_horizon_ms < applied.issued_ms; };
  size_t dropped = 0;
  uint64_t newest = 0;
  for (const auto& op : record.applied) {
    if (!aged(op)) continue;
    ++dropped;
    newest = std::max(newest, op.issued_ms);
  }
  const bool remembers = record.drops > 0 || (dropped > 0 && drops == Drops::remembered);
  if (record.applied.size() - dropped + 1 + (remembers ? 1 : 0) > limit) return false;
  if (dropped > 0 && remembers) {
    record.bar_ms = std::max(record.bar_ms, newest);
    ++record.drops;
  }
  std::erase_if(record.applied, aged);
  record.applied.push_back(std::move(applied));
  return true;
}

Bytes summary_of(std::span<const uint8_t> value) {
  const auto digest = dannan::identity::sha256(value);
  return Bytes(digest.bytes.begin(), digest.bytes.end());
}

}  // namespace mimir::cluster
