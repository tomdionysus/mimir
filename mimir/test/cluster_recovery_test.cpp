//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

// The restart rule (the design's step 6): a node that lost its acceptors votes
// again only once no vote it forgot can matter. Three of Mimir's nodes on
// Dannan's simulated network; a restart loses a node's memory, as
// mimir-node's does.

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "dannan/test/fixtures/sim/nodes.h"
#include "mimir/cluster/agreements.h"
#include "mimir/cluster/register.h"
#include "mimir/cluster/space.h"
#include "mimir/command/database.h"

namespace mimir::test {
namespace {

namespace agree = dannan::agree;
namespace sim = dannan::test::sim;
using namespace std::chrono_literals;

constexpr size_t size = 3;
constexpr uint32_t shards = 8;

std::string bulk(const std::string& value) { return "$" + std::to_string(value.size()) + "\r\n" + value + "\r\n"; }

struct Host {
  Host(sim::World& world, dannan::Node& node, bool fresh) : clock(world, 0, 0), space(node.context(), fresh) {
    agreements = std::make_shared<cluster::Agreements>(space);
    command::DatabaseSettings settings;
    settings.agreements = agreements;
    settings.time = &clock;
    settings.latency_tracking = false;
    database = std::make_unique<command::Database>(clock, settings);
    if (!space.store().ready()) agreements->recover([] {});
  }
  sim::NodeClock clock;
  cluster::Space space;
  std::shared_ptr<cluster::Agreements> agreements;
  std::unique_ptr<command::Database> database;
};

class Cluster {
 public:
  explicit Cluster(uint64_t seed) : world(seed), nodes(world, size, faults(), 0, 0, false), hosts(size), _started(size, false) {
    nodes.configure = [this](size_t, dannan::NodeConfig& config) {
      config.agreement_genesis = nodes.ids();
      config.agreement_slots = shards;
    };
    nodes.host = [this](size_t i, dannan::Node& node, bool) {
      hosts[i] = std::make_unique<Host>(world, node, !_started[i]);
      _started[i] = true;
    };
  }
  ~Cluster() {
    for (size_t i = 0; i < size; ++i) down(i);
  }
  Cluster(const Cluster&) = delete;
  Cluster& operator=(const Cluster&) = delete;

  bool until(const std::function<bool()>& done, std::chrono::milliseconds bound = 60s) {
    const auto end = world.now_ms() + static_cast<uint64_t>(bound.count());
    (void)world.run_until([&] { return done() || world.now_ms() >= end; }, 8'000'000);
    return done();
  }
  // Every node up, seeing every node serve the space.
  bool joined() {
    return until([this] {
      for (size_t i = 0; i < size; ++i) {
        if (!nodes.up(i)) return false;
        const auto roster = nodes.node(i).context().nodes().active();
        if (std::count_if(roster.begin(), roster.end(), [](const auto& record) { return record.adverts.contains("mimir"); }) < static_cast<long>(size))
          return false;
      }
      return true;
    });
  }
  // Started for the first time, with every shard founded.
  bool found() {
    nodes.start_all();
    if (!joined()) return false;
    auto founded = std::make_shared<std::optional<bool>>();
    hosts[0]->space.found(10s, [founded](agree::Outcome outcome) { *founded = outcome.committed; });
    return until([&] { return founded->has_value(); }) && **founded;
  }
  bool ready(size_t i) { return hosts[i] && hosts[i]->space.store().ready(); }

  // A node goes as mimir-node's does: stopped, what it posted drained, then
  // Mimir's parts, then the node.
  void down(size_t i) {
    if (!nodes.up(i)) return;
    nodes.node(i).stop();
    world.io.restart();
    while (world.io.poll_one() > 0) {
    }
    hosts[i].reset();
    nodes.stop(i);
  }
  void restart(size_t i) {
    down(i);
    nodes.start(i);
  }

  // `args` run on node `at`, and the reply.
  std::string run(size_t at, const std::vector<std::string>& args, bool strict = false) {
    auto session = std::make_shared<command::Session>();
    _sessions.push_back(session);
    auto& database = *hosts[at]->database;
    session->id = database.next_client_id();
    database.welcome(*session);
    std::string out;
    if (strict) {
      database.execute(*session, {"CLIENT", "STRICT", "ON"}, out);
      out.clear();
    }
    auto got = std::make_shared<std::optional<std::string>>();
    const auto executed = database.execute(*session, args, out, [got](std::string bytes) { *got = std::move(bytes); });
    if (!executed.wait) return out;
    return until([&] { return got->has_value(); }) ? **got : "never answered";
  }

  // What node `i`'s acceptor holds of `key`, a promise alone included.
  std::optional<agree::AcceptorState> held(size_t i, const std::string& key) {
    return hosts[i]->space.store().state(cluster::shard_of(key, shards), cluster::name_of(0, key));
  }
  bool holds_value(size_t i, const std::string& key) {
    const auto state = held(i, key);
    return state && state->has_value;
  }

  sim::World world;
  sim::SimNodes nodes;
  std::vector<std::unique_ptr<Host>> hosts;

 private:
  static sim::NetworkFaults faults() {
    sim::NetworkFaults out;
    out.max_delay_ms = 10;
    return out;
  }
  std::vector<bool> _started;
  // A session outlives the wait it parks.
  std::vector<std::shared_ptr<command::Session>> _sessions;
};

// A commit needs two nodes of three, so it may stand on the node that then
// loses its memory and one other. The two keys are each missed by a different
// peer, so whichever peer the restarted node asks for names, one of them is a
// name that peer never saw. It must hold both before it votes: with the only
// other holder cut off, its vote would otherwise say a kept write never was.
TEST(ClusterRecovery, AWriteAPeerMissedIsStillHeldAfterTheNodeThatTookItRestarts) {
  Cluster cluster(51);
  ASSERT_TRUE(cluster.found());
  for (const size_t missing : {0, 1}) {
    const auto key = "missed:" + std::to_string(missing);
    cluster.nodes.network().partition({{missing}, {1 - missing, 2}});
    ASSERT_EQ(cluster.run(2, {"SET", key, "kept", "NX"}), "+OK\r\n");
    cluster.nodes.network().heal();
    ASSERT_TRUE(cluster.joined());
    ASSERT_FALSE(cluster.holds_value(missing, key)) << "the scene is not set: node " << missing << " holds " << key;
    ASSERT_TRUE(cluster.holds_value(1 - missing, key)) << "the scene is not set";
  }
  cluster.restart(2);
  ASSERT_TRUE(cluster.joined());
  ASSERT_TRUE(cluster.until([&] { return cluster.ready(2); })) << "node 2 never caught up";
  for (const size_t missing : {0, 1}) {
    const auto key = "missed:" + std::to_string(missing);
    EXPECT_TRUE(cluster.holds_value(2, key)) << key;
    cluster.nodes.network().partition({{1 - missing}, {missing, 2}});
    EXPECT_EQ(cluster.run(2, {"SET", key, "taken twice", "NX"}), "$-1\r\n") << key;
    EXPECT_EQ(cluster.run(2, {"GET", key}, true), bulk("kept")) << key;
    cluster.nodes.network().heal();
    ASSERT_TRUE(cluster.joined());
  }
}

// A name a peer has only promised may still take the accept it promised, late,
// and count with the one the restarted node forgot. So it is caught up like
// any other: read above that promise, which then refuses the accept.
TEST(ClusterRecovery, ANameAPeerHasOnlyPromisedIsCaughtUp) {
  Cluster cluster(52);
  ASSERT_TRUE(cluster.found());
  const std::string key = "promised";
  // Node 0 hears no answer: its prepares are promised and nothing is accepted.
  cluster.nodes.network().block(1, 0);
  cluster.nodes.network().block(2, 0);
  ASSERT_EQ(cluster.run(0, {"SET", key, "v"}).substr(0, 1), "-");
  cluster.nodes.network().heal();
  ASSERT_TRUE(cluster.joined());
  const auto promised = cluster.held(1, key);
  ASSERT_TRUE(promised && promised->promised > agree::Ballot{} && !promised->has_value) << "the scene is not set";
  cluster.restart(2);
  ASSERT_TRUE(cluster.joined());
  ASSERT_TRUE(cluster.until([&] { return cluster.ready(2); })) << "node 2 never caught up";
  const auto caught = cluster.held(2, key);
  ASSERT_TRUE(caught) << "node 2 knows nothing of the name";
  EXPECT_TRUE(caught->promised > promised->promised);
  EXPECT_TRUE(cluster.held(1, key)->promised > promised->promised) << "node 1 would still take the late accept";
}

// A proposer still preparing when a node restarts may count a promise that
// node forgot. It does not vote until every such proposer's deadline has
// passed: ten seconds, a catch-up's own read.
TEST(ClusterRecovery, ANodeDoesNotVoteUntilEveryEarlierProposerHasGivenUp) {
  Cluster cluster(53);
  ASSERT_TRUE(cluster.found());
  ASSERT_EQ(cluster.run(0, {"SET", "k", "v"}), "+OK\r\n");
  cluster.restart(2);
  const auto started = cluster.world.now_ms();
  ASSERT_TRUE(cluster.until([&] { return cluster.ready(2); })) << "node 2 never caught up";
  EXPECT_GT(cluster.world.now_ms() - started, 10'000u);
  EXPECT_EQ(cluster.run(2, {"GET", "k"}, true), bulk("v"));
}

}  // namespace
}  // namespace mimir::test
