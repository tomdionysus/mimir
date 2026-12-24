//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

// Three of Mimir's nodes on Dannan's simulated network, for tests of the
// cluster as a whole. Each node's acceptors keep their state in memory, so a
// restart loses it, or in Dagda's DurableStore on a simulated disk of the
// node's own that outlives its restarts, as mimir-node's does from 0.3.0.

#pragma once

#include <algorithm>
#include <array>
#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "dagda/agree/durable_store.h"
#include "dannan/agree/memory_store.h"
#include "dannan/agree/registers.h"
#include "dannan/crypto/openssl/standard.h"
#include "dannan/test/fixtures/crypto_fakes.h"
#include "dannan/test/fixtures/recording_sink.h"
#include "dannan/test/fixtures/sim/disk.h"
#include "dannan/test/fixtures/sim/nodes.h"
#include "mimir/cluster/agreements.h"
#include "mimir/cluster/register.h"
#include "mimir/cluster/space.h"
#include "mimir/command/database.h"

namespace mimir::test::simulated {

namespace agree = dannan::agree;
namespace sim = dannan::test::sim;
using namespace std::chrono_literals;

inline constexpr size_t size = 3;
inline constexpr uint32_t shards = 8;

inline std::string bulk(const std::string& value) { return "$" + std::to_string(value.size()) + "\r\n" + value + "\r\n"; }

// Where a node's acceptors keep their state.
enum class Acceptors { memory, durable };

struct Host {
  // `fresh`: the node never started before, so it has nothing to recover.
  Host(sim::World& world, dannan::Node& node, std::shared_ptr<agree::AcceptorStore> acceptors, bool fresh)
      : clock(world, 0, 0),
        store(std::move(acceptors)),
        space(node.context(), store),
        registers(node.context().agreement(), std::string(cluster::space), &clock, agree::TxnClock{}, cluster::slot_of_name) {
    agreements = std::make_shared<cluster::Agreements>(space, registers);
    command::DatabaseSettings settings;
    settings.agreements = agreements;
    settings.time = &clock;
    settings.entropy = &entropy;
    settings.latency_tracking = false;
    database = std::make_unique<command::Database>(clock, settings);
    if (!fresh) agreements->recover([] {});
  }
  sim::NodeClock clock;
  dannan::test::SeededEntropy entropy{1};
  std::shared_ptr<agree::AcceptorStore> store;
  cluster::Space space;
  agree::Registers registers;
  std::shared_ptr<cluster::Agreements> agreements;
  std::unique_ptr<command::Database> database;
};

class Cluster {
 public:
  // `max_delay_ms`: the most a message waits on a link.
  explicit Cluster(uint64_t seed, uint64_t max_delay_ms = 10, Acceptors acceptors = Acceptors::memory)
      : world(seed), nodes(world, size, faults(max_delay_ms), 0, 0, false), hosts(size), _acceptors(acceptors), _started(size, false) {
    for (size_t i = 0; i < size; ++i) _disks.push_back(std::make_unique<sim::Disk>(world.random));
    nodes.configure = [this](size_t, dannan::NodeConfig& config) {
      config.agreement_genesis = nodes.ids();
      config.agreement_slots = shards;
    };
    nodes.host = [this](size_t i, dannan::Node& node, bool) {
      const bool fresh = !_started[i];
      hosts[i] = std::make_unique<Host>(world, node, acceptors_for(i, node, fresh), fresh);
      _started[i] = true;
    };
  }
  // Every node down, then what their stores left queued on the disks run
  // while the disks are still there.
  ~Cluster() {
    for (size_t i = 0; i < size; ++i) down(i);
    drain();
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
    drain();
    hosts[i].reset();
    nodes.stop(i);
  }
  void restart(size_t i) {
    down(i);
    nodes.start(i);
  }
  // Every node down at once, then every node up again.
  void restart_all() {
    for (size_t i = 0; i < size; ++i) down(i);
    for (size_t i = 0; i < size; ++i) nodes.start(i);
  }

  // A connection to node `at`, welcomed, kept as long as the cluster.
  command::Session& connect(size_t at, bool strict = false) {
    auto session = std::make_shared<command::Session>();
    _sessions.push_back(session);
    auto& database = *hosts[at]->database;
    session->id = database.next_client_id();
    database.welcome(*session);
    if (strict) {
      std::string out;
      database.execute(*session, {"CLIENT", "STRICT", "ON"}, out);
    }
    return *session;
  }

  // `args` run on node `at`, and the reply.
  std::string run(size_t at, const std::vector<std::string>& args, bool strict = false) {
    auto& session = connect(at, strict);
    std::string out;
    auto got = std::make_shared<std::optional<std::string>>();
    const auto executed = hosts[at]->database->execute(session, args, out, [got](std::string bytes) { *got = std::move(bytes); });
    if (!executed.wait) return out;
    return until([&] { return got->has_value(); }) ? **got : "never answered";
  }

  // What node `i`'s acceptor holds of `key`, a promise alone included.
  // Memory's alone.
  std::optional<agree::AcceptorState> held(size_t i, const std::string& key) {
    const auto memory = std::dynamic_pointer_cast<agree::MemoryStore>(hosts[i]->store);
    if (!memory) return std::nullopt;
    return memory->state(cluster::shard_of(key, shards), cluster::name_of(0, key));
  }
  bool holds_value(size_t i, const std::string& key) {
    const auto state = held(i, key);
    return state && state->has_value;
  }

  sim::World world;
  sim::SimNodes nodes;
  std::vector<std::unique_ptr<Host>> hosts;

 private:
  // The tests' composition root for a node's acceptors. A durable store
  // works on the world's one thread, as everything simulated does, so the
  // run stays its seed's.
  std::shared_ptr<agree::AcceptorStore> acceptors_for(size_t i, dannan::Node& node, bool fresh) {
    if (_acceptors == Acceptors::memory) return std::make_shared<agree::MemoryStore>(node.context().time().executor(), fresh);
    dagda::agree::DurableStoreOptions options;
    options.fresh = fresh;
    return std::make_shared<dagda::agree::DurableStore>(
        dagda::agree::DurableStore::Parts{*_disks[i], "/acceptors", _key, dagda::domain::domain_v1, std::string(cluster::space), world.io.get_executor(),
                                          node.context().time().executor(), dannan::status::ScopedLogger(_sink, "agree"), _crypto.suite()},
        dagda::agree::DurableStore::Codec{}, options);
  }
  void drain() {
    world.io.restart();
    while (world.io.poll_one() > 0) {
    }
  }
  static sim::NetworkFaults faults(uint64_t max_delay_ms) {
    sim::NetworkFaults out;
    out.max_delay_ms = max_delay_ms;
    return out;
  }
  Acceptors _acceptors;
  // Each node's disk, kept across its restarts; destroyed before the world,
  // so ~Cluster drains what the stores queued first.
  std::vector<std::unique_ptr<sim::Disk>> _disks;
  dannan::crypto::openssl::StandardSuite _crypto;
  std::shared_ptr<dannan::test::RecordingSink> _sink = std::make_shared<dannan::test::RecordingSink>();
  std::shared_ptr<const dagda::domain::StorageKey> _key =
      std::make_shared<const dagda::domain::StorageKey>(dannan::identity::Secret(std::array<uint8_t, 32>{7}));
  std::vector<bool> _started;
  // A session outlives the wait it parks.
  std::vector<std::shared_ptr<command::Session>> _sessions;
};

}  // namespace mimir::test::simulated
