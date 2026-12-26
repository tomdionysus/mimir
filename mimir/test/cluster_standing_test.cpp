//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

#include "mimir/cluster/cluster_standing.h"

#include <gtest/gtest.h>

#include <boost/asio/io_context.hpp>
#include <memory>
#include <vector>

#include "mimir/test/fixtures/set_catalogue.h"
#include "mimir/test/fixtures/set_cluster.h"

// This node's standing as it is read from Dannan's cluster contract.
namespace mimir::test {
namespace {

const dc::Space space{"mimir", "keys"};

dc::NodeStates states(std::initializer_list<dc::NodeState> held) {
  dc::NodeStates out;
  for (const auto state : held) out.bits |= static_cast<uint16_t>(state);
  return out;
}

dc::Event event(dc::EventKind kind, uint32_t slot = 0) {
  dc::Event out;
  out.kind = kind;
  out.system = "mimir";
  out.space = space;
  out.slot = slot;
  return out;
}

// A member of three, level on each of four shards.
struct ClusterBed {
  ClusterBed() {
    cluster.now_founding.id = "one";
    cluster.now_states = states({dc::NodeState::member});
    cluster.other_sets.arrived = cluster.other_sets.not_behind = true;
    cluster.other_sets.holders_reached = 2;
    catalogue.entry.state = dagda::v10::DomainState::decided;
  }
  void start() {
    standing = std::make_unique<cluster::ClusterStanding>(cluster, catalogue, "mimir", cluster::ClusterStanding::Shards{"mimir", space, 4}, io.get_executor());
    standing->on_reformed([this](uint32_t shard) { reformed.push_back(shard); });
  }
  void tell(dc::Event told) {
    cluster.tell(std::move(told));
    settle();
  }
  void settle() {
    io.restart();
    io.run();
  }
  boost::asio::io_context io;
  SetCluster cluster;
  SetCatalogue catalogue;
  std::unique_ptr<cluster::ClusterStanding> standing;
  std::vector<uint32_t> reformed;
};

TEST(ClusterStanding, ANodeIsFoundedFromTheEventThatSaysSo) {
  ClusterBed on;
  on.cluster.now_states = states({dc::NodeState::not_founded});
  on.start();
  EXPECT_FALSE(on.standing->founded());
  on.cluster.now_states = states({dc::NodeState::member});
  on.tell(event(dc::EventKind::node_state));
  EXPECT_TRUE(on.standing->founded());
}

// It keeps the stores of an older version and serves merged data from them.
TEST(ClusterStanding, AnUnfoundedNodeWithStoresIsNotRefused) {
  ClusterBed on;
  on.cluster.now_states = states({dc::NodeState::unfounded});
  on.start();
  EXPECT_TRUE(on.standing->founded());
}

TEST(ClusterStanding, AShardIsBehindUntilItIsLevel) {
  ClusterBed on;
  on.cluster.sets[2] = {};
  on.start();
  EXPECT_FALSE(on.standing->caught_up(2));
  EXPECT_TRUE(on.standing->caught_up(1));
  EXPECT_FALSE(on.standing->all_caught_up());
  on.cluster.sets.erase(2);
  on.tell(event(dc::EventKind::set_state, 2));
  EXPECT_TRUE(on.standing->caught_up(2));
  EXPECT_TRUE(on.standing->all_caught_up());
}

// Level with all it reaches, though that is no majority: not behind.
TEST(ClusterStanding, ANodeCutOffIsNotBehindForWantOfAMajority) {
  ClusterBed on;
  on.cluster.other_sets.caught_up = false;
  on.start();
  EXPECT_TRUE(on.standing->all_caught_up());
}

// The event carries what held when it was made; the cluster says what holds.
TEST(ClusterStanding, AnOldEventDoesNotUndoANewerReading) {
  ClusterBed on;
  on.start();
  auto old = event(dc::EventKind::set_state, 1);
  old.set.not_behind = false;
  on.tell(old);
  EXPECT_TRUE(on.standing->caught_up(1));
}

TEST(ClusterStanding, WhatHappensAsItStartsIsNotMissed) {
  ClusterBed on;
  on.cluster.subscribing = [&on] { on.cluster.sets[3] = {}; };
  on.start();
  EXPECT_FALSE(on.standing->caught_up(3));
  EXPECT_TRUE(on.standing->caught_up(1));
}

TEST(ClusterStanding, ItsDataArrivesWhenTheCatalogueSaysSo) {
  ClusterBed on;
  on.catalogue.entry.state = dagda::v10::DomainState::no_entry;
  on.start();
  EXPECT_FALSE(on.standing->arrived());
  on.catalogue.entry.state = dagda::v10::DomainState::decided;
  on.catalogue.tell();
  on.settle();
  EXPECT_TRUE(on.standing->arrived());
  EXPECT_EQ(on.catalogue.asked, "mimir");
}

TEST(ClusterStanding, WhatArrivesAsItStartsIsNotMissed) {
  ClusterBed on;
  on.catalogue.entry.state = dagda::v10::DomainState::no_entry;
  on.catalogue.watching = [&on] { on.catalogue.entry.state = dagda::v10::DomainState::decided; };
  on.start();
  EXPECT_TRUE(on.standing->arrived());
}

TEST(ClusterStanding, AnotherSpacesEventsAreNotIts) {
  ClusterBed on;
  on.start();
  auto other = event(dc::EventKind::set_reformed, 1);
  other.space.name = "users";
  on.tell(other);
  other = event(dc::EventKind::set_reformed, 1);
  other.system = "lir";
  on.tell(other);
  on.tell(event(dc::EventKind::set_reformed, 4));
  EXPECT_TRUE(on.reformed.empty());
}

TEST(ClusterStanding, ASetFormedAgainIsToldForItsShard) {
  ClusterBed on;
  on.start();
  on.tell(event(dc::EventKind::set_reformed, 2));
  EXPECT_EQ(on.reformed, std::vector<uint32_t>{2});
}

TEST(ClusterStanding, AFoundingMadeOverIsToldForEveryShard) {
  ClusterBed on;
  on.start();
  EXPECT_TRUE(on.reformed.empty());
  on.cluster.now_founding.id = "two";
  on.tell(event(dc::EventKind::founded_over));
  EXPECT_EQ(on.reformed, (std::vector<uint32_t>{0, 1, 2, 3}));
}

TEST(ClusterStanding, AMissedEventIsFoundByTheLossItLeft) {
  ClusterBed on;
  on.start();
  on.cluster.sets[1] = on.cluster.other_sets;
  on.cluster.sets[1].loss.generation = 1;
  on.cluster.sets[1].loss.formation = 7;
  on.cluster.sets[3] = {};
  on.tell(event(dc::EventKind::some_may_be_missed));
  EXPECT_EQ(on.reformed, std::vector<uint32_t>{1});
  EXPECT_FALSE(on.standing->caught_up(3));
  // Nothing new since: nothing told.
  on.tell(event(dc::EventKind::some_may_be_missed));
  EXPECT_EQ(on.reformed.size(), 1u);
}

TEST(ClusterStanding, StoresLostWithAHolderInReachAreNotRefused) {
  ClusterBed on;
  on.cluster.now_states = states({dc::NodeState::member, dc::NodeState::stores_lost});
  on.cluster.other_sets = {};
  on.cluster.other_sets.holders_reached = 1;
  on.start();
  EXPECT_FALSE(on.standing->stores_lost());
  // The last holder goes out of reach, and comes back.
  on.cluster.other_sets.holders_reached = 0;
  on.tell(event(dc::EventKind::peer_out_of_reach));
  EXPECT_TRUE(on.standing->stores_lost());
  on.cluster.other_sets.holders_reached = 1;
  on.tell(event(dc::EventKind::peer_in_reach));
  EXPECT_FALSE(on.standing->stores_lost());
}

TEST(ClusterStanding, ANodeAloneWithItsStoresIsNotRefused) {
  ClusterBed on;
  on.cluster.now_states = states({dc::NodeState::member, dc::NodeState::cut_off});
  on.cluster.other_sets.holders_reached = 0;
  on.start();
  EXPECT_FALSE(on.standing->stores_lost());
}

TEST(ClusterStanding, ClosedItTellsNothingMore) {
  ClusterBed on;
  on.start();
  on.cluster.tell(event(dc::EventKind::set_reformed, 1));
  on.standing->close();
  on.standing->close();
  on.settle();
  EXPECT_TRUE(on.reformed.empty());
  EXPECT_EQ(on.cluster.cancelled, 1u);
  EXPECT_EQ(on.catalogue.unwatched, 1u);
}

}  // namespace
}  // namespace mimir::test
