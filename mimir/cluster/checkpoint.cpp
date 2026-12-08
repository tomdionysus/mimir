//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

#include "mimir/cluster/checkpoint.h"

#include <algorithm>

#include "dannan/net/codec.h"

namespace mimir::cluster {

namespace {

namespace agree = dannan::agree;

inline constexpr uint8_t format = 1;
inline constexpr uint8_t has_value = 1;
inline constexpr uint8_t carries_value = 2;
inline constexpr size_t ballot_size = 8 + 16 + 16;
// The least a name's entry takes: a name's length, three ballots, its flags and
// its ancestry's count.
inline constexpr size_t least_entry = 4 + 3 * ballot_size + 1 + 4;
// A name is a database and a key (Valkey's proto-max-bulk-len); a value is a
// record, a little more than the largest value.
inline constexpr size_t max_name = 2 + 512ull * 1024 * 1024;
inline constexpr size_t max_value = 512ull * 1024 * 1024 + 64 * 1024 * 1024;

void write_ballot(dannan::net::Writer& out, const agree::Ballot& ballot) {
  out.u64(ballot.counter);
  out.raw(ballot.node.bytes);
  out.raw(ballot.epoch.bytes);
}

agree::Ballot read_ballot(dannan::net::Reader& in) {
  agree::Ballot ballot;
  ballot.counter = in.u64();
  ballot.node.bytes = in.fixed<16>();
  ballot.epoch.bytes = in.fixed<16>();
  return ballot;
}

void write_set(dannan::net::Writer& out, const std::optional<agree::ReplicaSet>& set) {
  out.u8(set ? 1 : 0);
  if (!set) return;
  out.u64(set->version);
  out.u32(static_cast<uint32_t>(set->nodes.size()));
  for (const auto& node : set->nodes) out.raw(node.bytes);
}

std::optional<agree::ReplicaSet> read_set(dannan::net::Reader& in) {
  const uint8_t present = in.u8();
  if (present > 1) throw dannan::net::DecodeError("a replica set's flag");
  if (!present) return std::nullopt;
  agree::ReplicaSet set;
  set.version = in.u64();
  const uint32_t count = in.u32();
  if (count == 0 || count > in.remaining() / 16) throw dannan::net::DecodeError("a replica set's count");
  set.nodes.reserve(count);
  for (uint32_t i = 0; i < count; ++i) set.nodes.push_back(dannan::identity::NodeId{in.fixed<16>()});
  // Sorted and unique, as ReplicaSet::of makes every set.
  if (std::adjacent_find(set.nodes.begin(), set.nodes.end(), std::greater_equal<>()) != set.nodes.end())
    throw dannan::net::DecodeError("a replica set's order");
  return set;
}

}  // namespace

Bytes encode(const Checkpoint& checkpoint) {
  const auto& held = checkpoint.held;
  dannan::net::Writer out;
  out.u8(format);
  out.u32(checkpoint.shard);
  write_set(out, held.slot.served);
  write_set(out, held.slot.pending_from);
  write_ballot(out, held.slot.promised);
  write_ballot(out, held.floor);
  const size_t count = std::min(held.names.size(), held.states.size());
  out.u32(static_cast<uint32_t>(count));
  for (size_t i = 0; i < count; ++i) {
    const auto& state = held.states[i];
    out.bytes(held.names[i]);
    write_ballot(out, state.promised);
    write_ballot(out, state.accepted);
    write_ballot(out, state.changed_at);
    out.u8(static_cast<uint8_t>((state.has_value ? has_value : 0) | (state.value ? carries_value : 0)));
    if (state.value) out.bytes(*state.value);
    out.u32(static_cast<uint32_t>(state.ancestry.size()));
    for (const auto& ballot : state.ancestry) write_ballot(out, ballot);
  }
  return out.take();
}

std::optional<Checkpoint> decode_checkpoint(std::span<const uint8_t> bytes) {
  try {
    dannan::net::Reader in(bytes);
    if (in.u8() != format) return std::nullopt;
    Checkpoint checkpoint;
    checkpoint.shard = in.u32();
    if (checkpoint.shard >= agree::max_slots) return std::nullopt;
    auto& held = checkpoint.held;
    held.slot.served = read_set(in);
    held.slot.pending_from = read_set(in);
    held.slot.promised = read_ballot(in);
    held.floor = read_ballot(in);
    const uint32_t count = in.u32();
    if (count > in.remaining() / least_entry) return std::nullopt;
    held.names.reserve(count);
    held.states.reserve(count);
    for (uint32_t i = 0; i < count; ++i) {
      held.names.push_back(in.bytes(max_name));
      agree::AcceptorState state;
      state.promised = read_ballot(in);
      state.accepted = read_ballot(in);
      state.changed_at = read_ballot(in);
      const uint8_t flags = in.u8();
      if (flags & ~(has_value | carries_value)) return std::nullopt;
      state.has_value = (flags & has_value) != 0;
      if (flags & carries_value) state.value = in.bytes(max_value);
      const uint32_t ancestry = in.u32();
      if (ancestry > agree::max_ancestry) return std::nullopt;
      state.ancestry.reserve(ancestry);
      for (uint32_t j = 0; j < ancestry; ++j) state.ancestry.push_back(read_ballot(in));
      held.states.push_back(std::move(state));
    }
    in.finish();
    return checkpoint;
  } catch (const dannan::net::DecodeError&) {
    return std::nullopt;
  }
}

agree::Ballot highest_accepted(const agree::Held& held) {
  agree::Ballot highest;
  for (const auto& state : held.states) highest = std::max(highest, state.accepted);
  return highest;
}

Bytes encode(const CheckpointHead& head) {
  dannan::net::Writer out;
  out.u8(format);
  write_ballot(out, head.highest);
  out.u64(head.names);
  out.u64(head.written_ms);
  return out.take();
}

std::optional<CheckpointHead> decode_checkpoint_head(std::span<const uint8_t> bytes) {
  try {
    dannan::net::Reader in(bytes);
    if (in.u8() != format) return std::nullopt;
    CheckpointHead head;
    head.highest = read_ballot(in);
    head.names = in.u64();
    head.written_ms = in.u64();
    in.finish();
    return head;
  } catch (const dannan::net::DecodeError&) {
    return std::nullopt;
  }
}

std::string checkpoint_key(const dannan::identity::NodeId& node, agree::Slot shard) { return dannan::identity::to_string(node) + "/" + std::to_string(shard); }

std::optional<std::pair<dannan::identity::NodeId, agree::Slot>> parse_checkpoint_key(const std::string& key) {
  const auto slash = key.find('/');
  if (slash != 32) return std::nullopt;
  const auto node = dannan::identity::NodeId::parse(key.substr(0, slash));
  if (!node) return std::nullopt;
  const auto digits = key.substr(slash + 1);
  // Decimal, no sign, no leading zero but zero's own, short enough not to overflow.
  if (digits.empty() || digits.size() > 9 || (digits.size() > 1 && digits[0] == '0')) return std::nullopt;
  uint64_t shard = 0;
  for (const char c : digits) {
    if (c < '0' || c > '9') return std::nullopt;
    shard = shard * 10 + static_cast<uint64_t>(c - '0');
  }
  if (shard >= agree::max_slots) return std::nullopt;
  // The canonical form only: lowercase hex, as checkpoint_key writes it.
  if (dannan::identity::to_string(*node) != key.substr(0, slash)) return std::nullopt;
  return std::make_pair(*node, static_cast<agree::Slot>(shard));
}

}  // namespace mimir::cluster
