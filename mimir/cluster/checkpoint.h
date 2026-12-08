//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <utility>

#include "dannan/agree/caspaxos.h"
#include "dannan/identity/node_id.h"
#include "mimir/cluster/register.h"

// One shard's acceptor state on one node, as a checkpoint kept in Dagda
// (TODO/2026-12-08-checkpoints.md): the slot's record, its floor, and every
// name with its ballots, ancestry and value. The ballots are kept as they
// were, so a restored state orders against any other acceptor's as the lost
// one would have. A state's summary is not kept: the store makes it again
// from the value when the state is restored.
namespace mimir::cluster {

struct Checkpoint {
  dannan::agree::Slot shard = 0;
  dannan::agree::Held held;
};

// The checkpoint's bytes. Every state is kept with its value, if it holds one.
Bytes encode(const Checkpoint& checkpoint);
// The checkpoint `bytes` hold; none for bytes that are not one. Untrusted: every
// count and length is checked against what remains before anything is
// allocated, and anything left unread refuses the whole.
std::optional<Checkpoint> decode_checkpoint(std::span<const uint8_t> bytes);

// The highest ballot accepted for any name in `held`: zero for none. Recorded
// beside each checkpoint, for INFO and the operator.
dannan::agree::Ballot highest_accepted(const dannan::agree::Held& held);

// What the register naming a node's newest checkpoint of a shard holds, beside
// the object it names in its refs.
struct CheckpointHead {
  dannan::agree::Ballot highest;
  uint64_t names = 0;
  // The writing node's wall time, Unix milliseconds.
  uint64_t written_ms = 0;
  bool operator==(const CheckpointHead&) const = default;
};

Bytes encode(const CheckpointHead& head);
// Untrusted as decode_checkpoint is: none for bytes that are not one.
std::optional<CheckpointHead> decode_checkpoint_head(std::span<const uint8_t> bytes);

// The register's key: the node's id in hex, a slash, the shard in decimal.
std::string checkpoint_key(const dannan::identity::NodeId& node, dannan::agree::Slot shard);
// The node and shard a key names; none for a key not of that form, or a shard
// past Dannan's table.
std::optional<std::pair<dannan::identity::NodeId, dannan::agree::Slot>> parse_checkpoint_key(const std::string& key);

}  // namespace mimir::cluster
