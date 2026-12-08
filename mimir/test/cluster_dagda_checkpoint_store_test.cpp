//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

// The Dagda adapter on Dagda's simulated nodes (TODO/2026-12-08-checkpoints.md):
// a write leaves each checkpoint as an object any node reads, named under the
// writer and the shard in `mimir.checkpoints`; a write whose objects cannot
// be kept names nothing.

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "dagda/context.h"
#include "dagda/test/fixtures/sim_nodes.h"
#include "mimir/cluster/checkpoint.h"
#include "mimir/cluster/dagda_checkpoint_store.h"
#include "mimir/cluster/store_domain.h"

namespace mimir::cluster {
namespace {

namespace agree = dannan::agree;
using dannan::test::sim::NetworkFaults;
using dannan::test::sim::SimNodes;
using dannan::test::sim::World;

constexpr std::chrono::milliseconds deadline{10000};

template <class T, class Call>
std::optional<T> call(World& world, Call&& start) {
  auto result = std::make_shared<std::optional<T>>();
  start(world.io.get_executor(), [result](T value) { *result = std::move(value); });
  if (!dagda::test::run_paced(world, [&] { return result->has_value(); })) return std::nullopt;
  return *result;
}

bool everyone_knows_everyone(SimNodes& nodes) {
  for (size_t i = 0; i < nodes.size(); ++i) {
    if (!nodes.up(i)) return false;
    const auto roster = nodes.node(i).context().nodes().active();
    for (size_t j = 0; j < nodes.size(); ++j)
      if (i != j && std::none_of(roster.begin(), roster.end(), [&](const auto& record) { return record.id == nodes.id(j); })) return false;
  }
  return true;
}

agree::Ballot ballot(uint64_t counter, const dannan::identity::NodeId& node) { return agree::Ballot{counter, node, node}; }

// Shard `shard` holding `key` = `value`, as the Checkpointer would write it.
CheckpointWrite checkpoint(agree::Slot shard, const std::string& key, const std::string& value, const agree::Ballot& at) {
  Checkpoint whole;
  whole.shard = shard;
  whole.held.names = {name_of(0, key)};
  agree::AcceptorState state;
  state.promised = at;
  state.accepted = at;
  state.value = Bytes(value.begin(), value.end());
  state.has_value = true;
  whole.held.states = {state};
  CheckpointWrite out;
  out.shard = shard;
  out.bytes = encode(whole);
  out.highest = at;
  out.names = 1;
  return out;
}

TEST(ClusterDagdaCheckpointStore, AWriteIsNamedAndReadOnAnotherNode) {
  World world(31);
  NetworkFaults faults;
  faults.max_delay_ms = 10;
  SimNodes nodes(world, 3, faults, 0, 0, false);
  dagda::test::SimStoreOptions options;
  options.keeps_backend = true;
  dagda::test::SimStore stores(nodes, options);
  nodes.start_all();
  ASSERT_TRUE(dagda::test::run_paced(world, [&] { return everyone_knows_everyone(nodes); }));

  DagdaCheckpointStore store(stores.api(0), nodes.id(0), nodes.node(0).context().time());
  const auto at = ballot(7, nodes.id(0));
  const auto wall = nodes.node(0).context().time().unix_ms();
  const auto written = call<CheckpointsWritten>(
      world, [&](auto executor, auto done) { store.write({checkpoint(3, "a", "one", at), checkpoint(9, "b", "two", at)}, deadline, executor, done); });
  ASSERT_TRUE(written) << "never answered";
  ASSERT_TRUE(written->written) << written->why;

  // Node 1 reads both names and the objects they name.
  const auto opened = call<dagda::SpaceOpened>(world, [&](auto executor, auto done) {
    stores.api(1).registers().open(checkpoint_space, dagda::Context::Registers::defaults(), deadline, executor, done);
  });
  ASSERT_TRUE(opened && opened->opened) << (opened ? opened->why : "never answered");
  for (const auto& [shard, value] : std::vector<std::pair<agree::Slot, std::string>>{{3, "one"}, {9, "two"}}) {
    std::optional<dagda::heads::Register> named;
    for (int attempt = 0; attempt < 200 && !named; ++attempt) {
      (void)call<dagda::HeadReadEvidence>(
          world, [&](auto executor, auto done) { stores.api(1).heads().read(opened->space, dagda::HeadRead::converged, deadline, executor, done); });
      const auto got = call<dagda::RegisterRead>(
          world, [&](auto executor, auto done) { stores.api(1).registers().get(opened->space, checkpoint_key(nodes.id(0), shard), deadline, executor, done); });
      if (got && got->finished && got->value) named = got->value;
    }
    ASSERT_TRUE(named) << "shard " << shard << " was never named on node 1";
    const auto head = decode_checkpoint_head(named->value);
    ASSERT_TRUE(head);
    EXPECT_EQ(head->highest, at);
    EXPECT_EQ(head->names, 1u);
    EXPECT_GE(head->written_ms, wall);
    ASSERT_EQ(named->refs.size(), 1u);

    const auto read = call<dagda::store::ReadResult>(
        world, [&](auto executor, auto done) { stores.api(1).objects().read(named->refs[0], dagda::store::ReadOptions{}, deadline, executor, done); });
    ASSERT_TRUE(read && read->end == dagda::store::ReadEnd::served) << "shard " << shard;
    const auto back = decode_checkpoint(read->object->bytes);
    ASSERT_TRUE(back);
    EXPECT_EQ(back->shard, shard);
    EXPECT_EQ(back->held.states[0].value, Bytes(value.begin(), value.end()));
  }
}

// No node keeps a DATA backend, so no object can be kept: nothing is named.
TEST(ClusterDagdaCheckpointStore, AWriteWhoseObjectsAreNotKeptNamesNothing) {
  World world(32);
  NetworkFaults faults;
  faults.max_delay_ms = 10;
  SimNodes nodes(world, 3, faults, 0, 0, false);
  dagda::test::SimStore stores(nodes);
  nodes.start_all();
  ASSERT_TRUE(dagda::test::run_paced(world, [&] { return everyone_knows_everyone(nodes); }));

  DagdaCheckpointStore store(stores.api(0), nodes.id(0), nodes.node(0).context().time());
  const auto written = call<CheckpointsWritten>(
      world, [&](auto executor, auto done) { store.write({checkpoint(3, "a", "one", ballot(7, nodes.id(0)))}, deadline, executor, done); });
  ASSERT_TRUE(written) << "never answered";
  EXPECT_FALSE(written->written);
  EXPECT_FALSE(written->why.empty());

  // Read on node 1: node 0 holds the space open already, and a space opens once per node.
  const auto opened = call<dagda::SpaceOpened>(world, [&](auto executor, auto done) {
    stores.api(1).registers().open(checkpoint_space, dagda::Context::Registers::defaults(), deadline, executor, done);
  });
  ASSERT_TRUE(opened && opened->opened) << (opened ? opened->why : "never answered");
  (void)call<dagda::HeadReadEvidence>(
      world, [&](auto executor, auto done) { stores.api(1).heads().read(opened->space, dagda::HeadRead::converged, deadline, executor, done); });
  const auto got = call<dagda::RegisterRead>(
      world, [&](auto executor, auto done) { stores.api(1).registers().get(opened->space, checkpoint_key(nodes.id(0), 3), deadline, executor, done); });
  // Unfinished, for a space with no head yet, or finished and empty.
  ASSERT_TRUE(got);
  EXPECT_FALSE(got->finished && got->value);
}

// Every node of a cluster derives the one key from the cluster key, no other
// cluster can, and it is never Macha's domain v1 key.
TEST(ClusterDagdaCheckpointStore, TheStoreKeyComesFromTheClusterKeyAlone) {
  std::array<uint8_t, 32> one{};
  std::array<uint8_t, 32> two{};
  two[0] = 1;
  const auto a = dannan::identity::ClusterKey::from_master(one);
  const auto b = dannan::identity::ClusterKey::from_master(one);
  const auto c = dannan::identity::ClusterKey::from_master(two);
  const auto same = [](const dagda::domain::StorageKey& x, const dagda::domain::StorageKey& y) { return std::ranges::equal(x.bytes(), y.bytes()); };
  EXPECT_TRUE(same(*store_key(a), *store_key(b)));
  EXPECT_FALSE(same(*store_key(a), *store_key(c)));
  EXPECT_FALSE(same(*store_key(a), dagda::domain::StorageKey::derive_v1(a)));
  EXPECT_EQ(store_domain().name, "mimir");
  EXPECT_NE(store_domain().id.bytes, dagda::domain::domain_v1_descriptor().id.bytes);
}

}  // namespace
}  // namespace mimir::cluster
