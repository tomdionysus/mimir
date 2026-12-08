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

#include "dannan/agree/caspaxos.h"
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

// The highest ballot accepted for any name in `held`: zero for none. A restore
// takes, per shard, the checkpoint whose highest accepted ballot is greatest.
dannan::agree::Ballot highest_accepted(const dannan::agree::Held& held);

}  // namespace mimir::cluster
