//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

#include <gtest/gtest.h>

#include "mimir/cluster/checkpoint.h"

namespace mimir::cluster {
namespace {

namespace agree = dannan::agree;

dannan::identity::NodeId id_of(uint8_t seed) {
  dannan::identity::NodeId id;
  for (size_t i = 0; i < id.bytes.size(); ++i) id.bytes[i] = static_cast<uint8_t>(seed + i);
  return id;
}

agree::Ballot ballot(uint64_t counter, uint8_t node) { return agree::Ballot{counter, id_of(node), id_of(static_cast<uint8_t>(node + 100))}; }

// Dannan's Held has no equality of its own.
void expect_same(const Checkpoint& got, const Checkpoint& want) {
  EXPECT_EQ(got.shard, want.shard);
  EXPECT_EQ(got.held.slot, want.held.slot);
  EXPECT_EQ(got.held.floor, want.held.floor);
  EXPECT_EQ(got.held.names, want.held.names);
  EXPECT_EQ(got.held.states, want.held.states);
}

// Every field a checkpoint keeps, set to something other than its default.
Checkpoint full() {
  Checkpoint checkpoint;
  checkpoint.shard = 17;
  checkpoint.held.slot.served = agree::ReplicaSet::of({id_of(1), id_of(2), id_of(3)}, 4);
  checkpoint.held.slot.pending_from = agree::ReplicaSet::of({id_of(1)}, 3);
  checkpoint.held.slot.promised = ballot(9, 2);
  checkpoint.held.floor = ballot(5, 3);
  agree::AcceptorState held;
  held.promised = ballot(12, 1);
  held.accepted = ballot(11, 1);
  held.changed_at = ballot(10, 2);
  held.value = Bytes{0, 1, 2, 255};
  held.has_value = true;
  held.ancestry = {ballot(10, 2), ballot(8, 3)};
  agree::AcceptorState removed;
  removed.promised = ballot(7, 3);
  removed.accepted = ballot(7, 3);
  checkpoint.held.names = {name_of(0, std::string("a\0b", 3)), name_of(2, "k")};
  checkpoint.held.states = {held, removed};
  return checkpoint;
}

TEST(ClusterCheckpoint, EveryFieldRoundTrips) {
  const auto checkpoint = full();
  const auto back = decode_checkpoint(encode(checkpoint));
  ASSERT_TRUE(back);
  expect_same(*back, checkpoint);
}

TEST(ClusterCheckpoint, AnEmptyShardRoundTrips) {
  Checkpoint checkpoint;
  checkpoint.shard = 255;
  const auto back = decode_checkpoint(encode(checkpoint));
  ASSERT_TRUE(back);
  expect_same(*back, checkpoint);
}

TEST(ClusterCheckpoint, TheSummaryIsNotKept) {
  auto checkpoint = full();
  checkpoint.held.states[0].summary = Bytes{9, 9};
  const auto back = decode_checkpoint(encode(checkpoint));
  ASSERT_TRUE(back);
  EXPECT_TRUE(back->held.states[0].summary.empty());
  EXPECT_EQ(back->held.states[0].value, checkpoint.held.states[0].value);
}

TEST(ClusterCheckpoint, EveryTruncationIsRefused) {
  const auto bytes = encode(full());
  for (size_t size = 0; size < bytes.size(); ++size) EXPECT_FALSE(decode_checkpoint(std::span(bytes).first(size))) << size;
}

TEST(ClusterCheckpoint, TrailingBytesAreRefused) {
  auto bytes = encode(full());
  bytes.push_back(0);
  EXPECT_FALSE(decode_checkpoint(bytes));
}

TEST(ClusterCheckpoint, AShardPastDannansTableIsRefused) {
  auto checkpoint = full();
  checkpoint.shard = agree::max_slots;
  EXPECT_FALSE(decode_checkpoint(encode(checkpoint)));
}

TEST(ClusterCheckpoint, AnUnknownFormatIsRefused) {
  auto bytes = encode(full());
  bytes[0] ^= 0xff;
  EXPECT_FALSE(decode_checkpoint(bytes));
}

TEST(ClusterCheckpoint, AHugeNameCountIsRefusedBeforeAllocating) {
  // The format, the shard, an unserved slot, two zero ballots, then a count
  // no remaining bytes could hold.
  auto bytes = encode(Checkpoint{});
  bytes.resize(bytes.size() - 4);
  for (int i = 0; i < 4; ++i) bytes.push_back(0xff);
  EXPECT_FALSE(decode_checkpoint(bytes));
}

TEST(ClusterCheckpoint, AnAncestryPastDannansBoundIsRefused) {
  auto checkpoint = full();
  checkpoint.held.states[0].ancestry.assign(agree::max_ancestry + 1, ballot(1, 1));
  EXPECT_FALSE(decode_checkpoint(encode(checkpoint)));
}

TEST(ClusterCheckpoint, TheHighestAcceptedBallotIsFound) {
  EXPECT_TRUE(highest_accepted(agree::Held{}).zero());
  const auto checkpoint = full();
  EXPECT_EQ(highest_accepted(checkpoint.held), ballot(11, 1));
}

}  // namespace
}  // namespace mimir::cluster
