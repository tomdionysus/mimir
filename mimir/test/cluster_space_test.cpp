//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <boost/asio/executor_work_guard.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/post.hpp>
#include <chrono>
#include <functional>
#include <future>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <thread>
#include <vector>

#include "dannan/agree/memory_store.h"
#include "dannan/agree/registers.h"
#include "dannan/agree/transaction.h"
#include "dannan/agree/wire.h"
#include "dannan/crypto/openssl/standard.h"
#include "dannan/identity/cluster_key.h"
#include "dannan/identity/node_identity.h"
#include "dannan/net/codec.h"
#include "dannan/net/message.h"
#include "dannan/node.h"
#include "dannan/ports.h"
#include "dannan/test/fixtures/cluster_key.h"
#include "dannan/test/fixtures/crypto_fakes.h"
#include "dannan/test/fixtures/root_ports.h"
#include "dannan/test/fixtures/stepped_time.h"
#include "dannan/test/fixtures/temp_dir.h"
#include "mimir/cluster/agreements.h"
#include "mimir/cluster/fanout.h"
#include "mimir/cluster/register.h"
#include "mimir/cluster/space.h"
#include "mimir/command/database.h"
#include "mimir/test/fixtures/local_agreements.h"

namespace mimir::cluster {
namespace {

namespace agree = dannan::agree;
using namespace std::chrono_literals;

constexpr uint32_t shards = 8;

// The machine's wall clock, set off by as much as a test says.
class OffsetWall final : public dannan::contract::WallClock {
 public:
  uint64_t unix_ms() const noexcept override { return unix_us() / 1000; }
  uint64_t unix_us() const noexcept override { return _system.unix_us() + static_cast<uint64_t>(_offset_us.load()); }
  void set(std::chrono::microseconds offset) noexcept { _offset_us.store(offset.count()); }

 private:
  const dannan::contract::SystemWallClock _system;
  std::atomic<int64_t> _offset_us{0};
};

// The acceptor store a test hands a Space: Dannan's in-memory store, with
// every call through the abstract store counted (0.3.0's design, section 6).
class RecordingStore final : public agree::AcceptorStore {
 public:
  explicit RecordingStore(std::shared_ptr<agree::MemoryStore> held) : _held(std::move(held)) {}
  void load(agree::Slot slot, std::span<const agree::Name> names, bool every, bool values, std::function<void(agree::Held)> done) override {
    ++loads;
    std::map<std::string, Damage> damaged;
    std::optional<std::pair<agree::Name, agree::Bytes>> planted;
    {
      std::lock_guard lock(_damage_mutex);
      damaged = _damaged;
      if (_planted && _planted->first == slot && every) planted = _planted->second;
    }
    if (!values || (damaged.empty() && !planted)) return _held->load(slot, names, every, values, std::move(done));
    // A damaged name's value, wherever it is read with values, is the bytes
    // it was damaged with; a planted name is one more held in its slot.
    _held->load(slot, names, every, values, [damaged = std::move(damaged), planted = std::move(planted), done = std::move(done)](agree::Held held) {
      for (size_t i = 0; i < held.names.size() && i < held.states.size(); ++i) {
        const auto at = damaged.find(key_of(held.names[i]));
        if (at != damaged.end() && held.states[i].value) held.states[i].value = at->second.bytes;
      }
      if (planted) {
        agree::AcceptorState state;
        state.value = planted->second;
        state.has_value = true;
        held.names.push_back(planted->first);
        held.states.push_back(std::move(state));
      }
      done(std::move(held));
    });
  }
  void keep(agree::Slot slot, const agree::Held& held, std::function<void(Kept)> done) override {
    ++keeps;
    for (size_t most = most_kept; held.names.size() > most && !most_kept.compare_exchange_weak(most, held.names.size());) {
    }
    {
      // A record written whole over a damaged one replaces it, unless the
      // store fails to write it: the next `missed` writes over it do not
      // take, every one of them while `missed` is negative.
      std::lock_guard lock(_damage_mutex);
      for (const auto& name : held.names) {
        const auto at = _damaged.find(key_of(name));
        if (at == _damaged.end()) continue;
        if (at->second.missed == 0)
          _damaged.erase(at);
        else if (at->second.missed > 0)
          --at->second.missed;
      }
    }
    _held->keep(slot, held, std::move(done));
  }
  static constexpr int every_write = -1;
  void damage(agree::Name name, int writes_missed, agree::Bytes bytes = {0xff, 0xff, 0xff}) {
    std::lock_guard lock(_damage_mutex);
    _damaged[key_of(name)] = Damage{writes_missed, std::move(bytes)};
  }
  void plant(agree::Slot slot, agree::Name name, agree::Bytes value) {
    std::lock_guard lock(_damage_mutex);
    _planted = {slot, {std::move(name), std::move(value)}};
  }
  void unstick() {
    std::lock_guard lock(_damage_mutex);
    for (auto& [name, damage] : _damaged) damage.missed = 0;
  }
  bool damage_left() {
    std::lock_guard lock(_damage_mutex);
    return !_damaged.empty();
  }
  bool ready() const override { return _held->ready(); }
  void records(std::function<void(std::vector<std::pair<agree::Slot, agree::SlotState>>)> done) override { _held->records(std::move(done)); }
  void caught_up() override {
    ++caught_ups;
    _held->caught_up();
  }
  std::atomic<int> loads{0};
  std::atomic<int> keeps{0};
  std::atomic<int> caught_ups{0};
  // The most names one keep has carried.
  std::atomic<size_t> most_kept{0};

 private:
  std::shared_ptr<agree::MemoryStore> _held;
  struct Damage {
    int missed = 0;
    agree::Bytes bytes;
  };
  // A name as a map's key.
  static std::string key_of(const agree::Name& name) { return {name.begin(), name.end()}; }
  std::mutex _damage_mutex;
  // Set (damage(), plant()) before the walk they change is asked for.
  std::map<std::string, Damage> _damaged;
  std::optional<std::pair<agree::Slot, std::pair<agree::Name, agree::Bytes>>> _planted;
};

// Real Dannan nodes on loopback, each with Mimir's space, on one io context
// run by two threads.
class Cluster {
 public:
  // How long a store repair keeps a node abstaining before it is reported,
  // and how often it is tried again (a minute in production).
  static constexpr std::chrono::milliseconds repair_wait = 2s;
  // `page`: how many names a node gives a catching-up peer at a time.
  explicit Cluster(size_t size, size_t page = shard_names_page) : _page(page), _work(boost::asio::make_work_guard(_io)) {
    for (int i = 0; i < 2; ++i) _threads.emplace_back([this] { _io.run(); });
    std::vector<dannan::identity::NodeId> genesis;
    for (size_t i = 0; i < size; ++i) {
      _dirs.push_back(std::make_unique<dannan::test::TempDir>());
      genesis.push_back(dannan::identity::load_or_create_node_id(_dirs.back()->path(), _root.files(), _suite.suite().entropy));
    }
    ids = genesis;
    for (size_t i = 0; i < size; ++i) walls.push_back(std::make_unique<OffsetWall>());
    nodes.resize(size);
    stores.resize(size);
    spaces.resize(size);
    registers.resize(size);
    agreements.resize(size);
    databases.resize(size);
    fanouts.resize(size);
    sessions.resize(size);
    for (size_t i = 0; i < size; ++i) start(i, true);
  }

  // Node `i` from its state directory: a new process, its acceptors voting at
  // once if `ready`, else not until caught up.
  void start(size_t i, bool ready) {
    dannan::NodeConfig config;
    config.state_path = _dirs[i]->path();
    config.key = _key;
    config.listen_host = "127.0.0.1";
    config.advertise_host = "127.0.0.1";
    config.port = 0;
    for (size_t j = 0; j < nodes.size(); ++j)
      if (j != i && nodes[j]) {
        config.bootstrap.push_back({"127.0.0.1", nodes[j]->port()});
        break;
      }
    config.heartbeat = 100ms;
    config.dead_after = 3s;
    config.telemetry_interval = 1s;
    config.agreement_slots = shards;
    config.agreement_genesis = ids;
    if (_logs.size() <= i) _logs.resize(i + 1);
    if (_ports.size() <= i) _ports.resize(i + 1);
    _logs[i] = dannan::status::console_sink(dannan::status::LogFormat::text, dannan::status::LogLevel::error, *walls[i]);
    _ports[i] = std::make_unique<dannan::Ports>(_root.ports({.wall = walls[i].get(), .log = _logs[i].get()}));
    nodes[i] = std::make_unique<dannan::Node>(_io, *_ports[i], config);
    Agreements::register_types(nodes[i]->context());
    nodes[i]->start();
    stores[i] = std::make_shared<RecordingStore>(std::make_shared<agree::MemoryStore>(nodes[i]->context().time().executor(), ready));
    spaces[i] = std::make_unique<Space>(nodes[i]->context(), stores[i]);
    registers[i] = std::make_unique<agree::Registers>(nodes[i]->context().agreement(), std::string(space), &steady, agree::TxnClock{}, slot_of_name);
    agreements[i] = std::make_shared<Agreements>(*spaces[i], *registers[i], std::chrono::seconds(5), _page, 1s, repair_wait);
    command::DatabaseSettings settings;
    settings.agreements = agreements[i];
    settings.notify_keyspace_events = "KA";
    settings.time = &steady;
    settings.entropy = &_suite.suite().entropy;
    databases[i] = std::make_unique<command::Database>(*walls[i], settings);
    fanouts[i] = std::make_unique<Fanout>(nodes[i]->context(), databases[i]->pubsub(), steady);
    sessions[i] = command::Session{};
    sessions[i].id = databases[i]->next_client_id();
  }

  // Node `i` stops, losing what it held in memory, and starts again.
  void restart(size_t i) {
    fanouts[i].reset();
    nodes[i]->stop();
    std::promise<void> drained;
    boost::asio::post(_io, [&drained] { drained.set_value(); });
    drained.get_future().wait();
    databases[i].reset();
    agreements[i].reset();
    registers[i].reset();
    spaces[i].reset();
    nodes[i].reset();
    start(i, false);
  }

  ~Cluster() {
    fanouts.clear();
    for (auto& node : nodes) node->stop();
    // What the stop posted runs before the databases go.
    std::promise<void> drained;
    boost::asio::post(_io, [&drained] { drained.set_value(); });
    drained.get_future().wait();
    databases.clear();
    agreements.clear();
    registers.clear();
    spaces.clear();
    nodes.clear();
    _work.reset();
    _io.stop();
    for (auto& thread : _threads) thread.join();
  }

  // A command run on node `at`'s database, its reply once decided. A
  // postponed command woken with no bytes is run again, as a connection does.
  std::string run(size_t at, std::vector<std::string> args) {
    for (;;) {
      auto woken = std::make_shared<std::promise<std::string>>();
      auto reply = woken->get_future();
      std::string out;
      const auto executed = databases.at(at)->execute(sessions.at(at), args, out, [woken](std::string bytes) { woken->set_value(std::move(bytes)); });
      if (!executed.wait) return out;
      if (reply.wait_for(10s) != std::future_status::ready) return "<no reply>";
      auto bytes = reply.get();
      if (executed.postponed && bytes.empty()) continue;
      return bytes;
    }
  }

  // Whether node `at` answers `args` with `expected` within five seconds:
  // another node's commit reaches it by its notice.
  bool eventually(size_t at, std::vector<std::string> args, const std::string& expected) {
    const auto until = std::chrono::steady_clock::now() + 5s;
    while (std::chrono::steady_clock::now() < until) {
      if (run(at, args) == expected) return true;
      std::this_thread::sleep_for(20ms);
    }
    return false;
  }

  // Whether every node sees every other advertising `mimir` within ten seconds.
  bool converged() {
    const auto until = std::chrono::steady_clock::now() + 10s;
    while (std::chrono::steady_clock::now() < until) {
      bool all = true;
      for (auto& node : nodes) {
        size_t serving = 0;
        for (const auto& record : node->context().nodes().active())
          if (record.adverts.contains(std::string(space))) ++serving;
        if (serving < nodes.size()) all = false;
      }
      if (all) return true;
      std::this_thread::sleep_for(50ms);
    }
    return false;
  }

  agree::Outcome found(size_t at) {
    auto done = std::make_shared<std::promise<agree::Outcome>>();
    auto got = done->get_future();
    spaces.at(at)->found(5s, [done](agree::Outcome outcome) { done->set_value(std::move(outcome)); });
    return wait(got);
  }

  agree::Outcome change(size_t at, const std::string& key, Record record) {
    auto done = std::make_shared<std::promise<agree::Outcome>>();
    auto got = done->get_future();
    nodes.at(at)->context().agreement().change(
        std::string(space), shard_of(key, shards), {name_of(0, key)}, ids, 0,
        [bytes = encode(record)](std::span<const std::optional<agree::Bytes>>) {
          agree::Changed out;
          out.values.push_back(bytes);
          return out;
        },
        {}, 5s, _io.get_executor(), [done](agree::Outcome outcome) { done->set_value(std::move(outcome)); });
    return wait(got);
  }

  // `key`'s register holding `bytes` as they are, with no notice sent.
  agree::Outcome put_raw(size_t at, const std::string& key, agree::Bytes bytes) {
    auto done = std::make_shared<std::promise<agree::Outcome>>();
    auto got = done->get_future();
    nodes.at(at)->context().agreement().change(
        std::string(space), shard_of(key, shards), {name_of(0, key)}, ids, 0,
        [bytes = std::move(bytes)](std::span<const std::optional<agree::Bytes>>) {
          agree::Changed out;
          out.values.push_back(bytes);
          return out;
        },
        {}, 5s, _io.get_executor(), [done](agree::Outcome outcome) { done->set_value(std::move(outcome)); });
    return wait(got);
  }

  // Node `from` calling node `to` with a message of `type`, waited for.
  dannan::net::CallOutcome ask(size_t from, size_t to, dannan::net::MessageType type, dannan::net::Bytes payload) {
    for (const auto& record : nodes.at(from)->context().nodes().active())
      if (record.id == ids.at(to))
        return nodes.at(from)->context().routes().call_and_wait(record, type, std::move(payload), dannan::sched::FrameType::control, 5s);
    ADD_FAILURE() << "node " << to << " is not active at node " << from;
    return {};
  }

  agree::Outcome read(size_t at, const std::string& key) {
    auto done = std::make_shared<std::promise<agree::Outcome>>();
    auto got = done->get_future();
    nodes.at(at)->context().agreement().read(std::string(space), shard_of(key, shards), {name_of(0, key)}, ids, 0, {}, 5s, _io.get_executor(),
                                             [done](agree::Outcome outcome) { done->set_value(std::move(outcome)); });
    return wait(got);
  }

  // Whether node `at` comes to judge its clock `in_bounds` within ten seconds.
  bool judges(size_t at, bool in_bounds) {
    const auto until = std::chrono::steady_clock::now() + 10s;
    while (std::chrono::steady_clock::now() < until) {
      if (agreements.at(at)->clock_in_bounds() == in_bounds) return true;
      std::this_thread::sleep_for(20ms);
    }
    return false;
  }

  // Declared first, so they outlive every node built over them.
 private:
  dannan::crypto::openssl::StandardSuite _suite;
  dannan::test::RootPorts _root{_suite.suite()};
  dannan::test::TempDir _key_dir;
  dannan::identity::ClusterKey _key = dannan::test::write_cluster_key(_key_dir.path() / "cluster.key", "the cluster test's shared secret");
  std::vector<std::shared_ptr<dannan::status::LogSink>> _logs;
  std::vector<std::unique_ptr<dannan::Ports>> _ports;

 public:
  dannan::contract::SteadyTimeSource steady;
  std::vector<dannan::identity::NodeId> ids;
  std::vector<std::unique_ptr<OffsetWall>> walls;
  std::vector<std::unique_ptr<dannan::Node>> nodes;
  std::vector<std::shared_ptr<RecordingStore>> stores;
  std::vector<std::unique_ptr<Space>> spaces;
  std::vector<std::unique_ptr<agree::Registers>> registers;
  std::vector<std::shared_ptr<Agreements>> agreements;
  std::vector<std::unique_ptr<command::Database>> databases;
  std::vector<std::unique_ptr<Fanout>> fanouts;
  std::vector<command::Session> sessions;

 private:
  static agree::Outcome wait(std::future<agree::Outcome>& got) {
    if (got.wait_for(10s) != std::future_status::ready) {
      ADD_FAILURE() << "no outcome";
      return {};
    }
    return got.get();
  }

  const size_t _page;
  boost::asio::io_context _io;
  boost::asio::executor_work_guard<boost::asio::io_context::executor_type> _work;
  std::vector<std::thread> _threads;
  std::vector<std::unique_ptr<dannan::test::TempDir>> _dirs;
};

Record holding(std::string payload) {
  Record record;
  record.payload = std::move(payload);
  return record;
}

TEST(ClusterSpace, ALoneNodeFoundsItsShardsAndAgreesAlone) {
  Cluster cluster(1);
  EXPECT_EQ(cluster.spaces[0]->shards(), shards);
  const auto founded = cluster.found(0);
  ASSERT_TRUE(founded.committed) << founded.why;
  const auto changed = cluster.change(0, "k", holding("v"));
  ASSERT_TRUE(changed.committed) << changed.why;
  const auto read = cluster.read(0, "k");
  ASSERT_TRUE(read.committed) << read.why;
  EXPECT_EQ(decode_value(read.values.at(0))->payload, "v");
  // Founding again changes nothing.
  EXPECT_TRUE(cluster.found(0).committed);
}

// The space serves the store the root hands it, and makes none of its own
// (0.3.0's design, section 1): every vote is asked of that store.
TEST(ClusterSpace, ServesTheAcceptorStoreItIsGiven) {
  Cluster cluster(3);
  ASSERT_TRUE(cluster.converged());
  ASSERT_TRUE(cluster.found(0).committed);
  int keeps_before = 0;
  for (const auto& store : cluster.stores) keeps_before += store->keeps.load();
  const auto changed = cluster.change(1, "{user}.name", holding("ada"));
  ASSERT_TRUE(changed.committed) << changed.why;
  int keeps_after = 0;
  for (const auto& store : cluster.stores) {
    keeps_after += store->keeps.load();
    EXPECT_EQ(&cluster.spaces[&store - &cluster.stores[0]]->store(), store.get());
  }
  // At least a majority kept the change.
  EXPECT_GE(keeps_after - keeps_before, 2);
}

// A shard's replica set is found, not assumed: once the shards move off the
// genesis set (an operator's move onto some nodes), a client's write on a
// node of the new set commits there (Dannan's Registers, 0.16.0).
TEST(ClusterSpace, AWriteToAShardMovedOffTheGenesisSetCommitsOnItsNewSet) {
  Cluster cluster(3);
  ASSERT_TRUE(cluster.converged());
  ASSERT_TRUE(cluster.found(0).committed);
  agree::Registers mover(cluster.nodes[0]->context().agreement(), std::string(space), &cluster.steady);
  auto done = std::make_shared<std::promise<agree::Outcome>>();
  auto moved = done->get_future();
  mover.found_on({cluster.ids[0], cluster.ids[1]}, 5s, cluster.nodes[0]->context().time().executor(),
                 [done](agree::Outcome outcome) { done->set_value(std::move(outcome)); });
  ASSERT_EQ(moved.wait_for(10s), std::future_status::ready);
  const auto outcome = moved.get();
  ASSERT_TRUE(outcome.committed) << outcome.why;
  EXPECT_EQ(cluster.run(0, {"SET", "k", "v"}), "+OK\r\n");
  EXPECT_EQ(cluster.run(0, {"GET", "k"}), "$1\r\nv\r\n");
}

TEST(ClusterSpace, ThreeNodesFoundTheirShardsAndAgreeFromAnyNode) {
  Cluster cluster(3);
  ASSERT_TRUE(cluster.converged());
  const auto founded = cluster.found(0);
  ASSERT_TRUE(founded.committed) << founded.why;
  // Every shard is recorded as served by the genesis set at a majority.
  size_t recorded = 0;
  for (auto& space : cluster.spaces) {
    std::promise<size_t> count;
    space->store().records([&count](std::vector<std::pair<agree::Slot, agree::SlotState>> records) { count.set_value(records.size()); });
    recorded += count.get_future().get() == shards ? 1 : 0;
  }
  EXPECT_GE(recorded, 2u);

  const auto changed = cluster.change(2, "{user}.name", holding("ada"));
  ASSERT_TRUE(changed.committed) << changed.why;
  const auto read = cluster.read(1, "{user}.name");
  ASSERT_TRUE(read.committed) << read.why;
  EXPECT_EQ(decode_value(read.values.at(0))->payload, "ada");
}

TEST(ClusterDatabase, AWriteOnOneNodeIsReadOnTheOthers) {
  Cluster cluster(3);
  ASSERT_TRUE(cluster.converged());
  ASSERT_TRUE(cluster.found(0).committed);
  EXPECT_EQ(cluster.run(0, {"SET", "greeting", "hello"}), "+OK\r\n");
  // The committing node reads its own write at once; the others once its
  // notice comes.
  EXPECT_EQ(cluster.run(0, {"GET", "greeting"}), "$5\r\nhello\r\n");
  EXPECT_TRUE(cluster.eventually(1, {"GET", "greeting"}, "$5\r\nhello\r\n"));
  EXPECT_TRUE(cluster.eventually(2, {"GET", "greeting"}, "$5\r\nhello\r\n"));
  EXPECT_EQ(cluster.run(2, {"DEL", "greeting"}), ":1\r\n");
  EXPECT_TRUE(cluster.eventually(0, {"EXISTS", "greeting"}, ":0\r\n"));
}

// Past Dannan's bound of 2 s against its peers, a node writes nothing; it
// still reads, the others still write, and it writes again once put right.
TEST(ClusterDatabase, ANodeWhoseClockIsOffWritesNothingUntilItIsPutRight) {
  Cluster cluster(3);
  ASSERT_TRUE(cluster.converged());
  ASSERT_TRUE(cluster.found(0).committed);
  EXPECT_EQ(cluster.run(2, {"INCR", "n"}), ":1\r\n");
  cluster.walls[2]->set(3s);
  ASSERT_TRUE(cluster.judges(2, false));
  EXPECT_EQ(cluster.run(2, {"INCR", "n"}), "-CLUSTERDOWN this node's clock does not agree with the cluster's; nothing was written\r\n");
  EXPECT_TRUE(cluster.agreements[0]->clock_in_bounds());
  EXPECT_TRUE(cluster.agreements[1]->clock_in_bounds());
  EXPECT_EQ(cluster.run(0, {"INCR", "n"}), ":2\r\n");
  EXPECT_TRUE(cluster.eventually(2, {"GET", "n"}, "$1\r\n2\r\n"));
  cluster.walls[2]->set(0s);
  ASSERT_TRUE(cluster.judges(2, true));
  EXPECT_EQ(cluster.run(2, {"INCR", "n"}), ":3\r\n");
}

TEST(ClusterDatabase, IncrementsFromEveryNodeAtOnceEachApplyOnce) {
  Cluster cluster(3);
  ASSERT_TRUE(cluster.converged());
  ASSERT_TRUE(cluster.found(0).committed);
  // Three clients, one per node, racing on one key: every INCR is applied
  // once, and each answers a different count.
  std::vector<std::future<std::vector<std::string>>> clients;
  for (size_t at = 0; at < 3; ++at)
    clients.push_back(std::async(std::launch::async, [&cluster, at] {
      std::vector<std::string> replies;
      for (int i = 0; i < 10; ++i) replies.push_back(cluster.run(at, {"INCR", "counter"}));
      return replies;
    }));
  std::set<std::string> seen;
  for (auto& client : clients)
    for (const auto& reply : client.get()) {
      EXPECT_EQ(reply.front(), ':') << reply;
      EXPECT_TRUE(seen.insert(reply).second) << "two clients were given " << reply;
    }
  EXPECT_EQ(seen.size(), 30u);
  for (size_t at = 0; at < 3; ++at) EXPECT_TRUE(cluster.eventually(at, {"GET", "counter"}, "$2\r\n30\r\n")) << at;
}

// What one subscriber on a node has been pushed, gathered from any thread.
struct Heard {
  std::mutex mutex;
  std::vector<std::string> pushes;
  bool saw(const std::string& part) {
    std::lock_guard guard(mutex);
    for (const auto& push : pushes)
      if (push.find(part) != std::string::npos) return true;
    return false;
  }
};

bool eventually_heard(Heard& heard, const std::string& part, std::chrono::milliseconds within = 5s) {
  const auto until = std::chrono::steady_clock::now() + within;
  while (std::chrono::steady_clock::now() < until) {
    if (heard.saw(part)) return true;
    std::this_thread::sleep_for(20ms);
  }
  return false;
}

TEST(ClusterSpace, EveryNodeListsWhereEveryNodeTakesClients) {
  Cluster cluster(3);
  ASSERT_TRUE(cluster.converged());
  for (size_t i = 0; i < 3; ++i)
    cluster.spaces[i]->advertise_clients("node-" + std::to_string(i), i == 2 ? "" : "10.0.0." + std::to_string(i), static_cast<uint16_t>(7000 + i),
                                         i == 1 ? 7101 : 0);
  // The adverts reach every node; each lists all three, itself first.
  const auto until = std::chrono::steady_clock::now() + 10s;
  std::vector<command::NodeAddress> listed;
  while (std::chrono::steady_clock::now() < until) {
    listed = cluster.spaces[0]->client_addresses();
    if (listed.size() == 3) break;
    std::this_thread::sleep_for(20ms);
  }
  ASSERT_EQ(listed.size(), 3u);
  EXPECT_TRUE(listed[0].self);
  EXPECT_EQ(listed[0].name, "node-0");
  EXPECT_EQ(listed[0].host, "10.0.0.0");
  EXPECT_EQ(listed[0].port, 7000);
  std::map<std::string, command::NodeAddress> by_name;
  for (const auto& node : listed) by_name[node.name] = node;
  EXPECT_EQ(by_name["node-1"].tls_port, 7101);
  EXPECT_FALSE(by_name["node-1"].self);
  // No host given: the address peers dial it at.
  EXPECT_FALSE(by_name["node-2"].host.empty());

  // MIMIR NODES answers from that list, under ACL like any command.
  dannan::test::SteppedWall wall;
  boost::asio::io_context local;
  command::DatabaseSettings settings;
  settings.agreements = std::make_shared<test::LocalAgreements>(local);
  settings.nodes = [&cluster] { return cluster.spaces[0]->client_addresses(); };
  settings.users = {"user watcher on nopass +@all -mimir|nodes"};
  dannan::contract::SteadyTimeSource steady;
  settings.time = &steady;
  dannan::test::SeededEntropy entropy{1};
  settings.entropy = &entropy;
  command::Database database(wall, settings);
  command::Session session;
  session.id = database.next_client_id();
  database.welcome(session);
  std::string out;
  database.execute(session, {"MIMIR", "NODES"}, out);
  EXPECT_EQ(out.rfind("*3\r\n*12\r\n$2\r\nid\r\n", 0), 0u) << out;
  EXPECT_NE(out.find("$6\r\nnode-1\r\n"), std::string::npos) << out;
  out.clear();
  database.execute(session, {"MIMIR", "WHAT"}, out);
  EXPECT_EQ(out, "-ERR unknown subcommand 'WHAT'. Try MIMIR HELP.\r\n");
  out.clear();
  database.execute(session, {"MIMIR", "HELP"}, out);
  EXPECT_EQ(out.rfind("*7\r\n+MIMIR <subcommand> [<arg> [value] [opt] ...]. Subcommands are:\r\n+DAMAGED\r\n", 0), 0u) << out;
  EXPECT_NE(out.find("\r\n+NODES\r\n"), std::string::npos) << out;
  out.clear();
  database.execute(session, {"MIMIR", "HELP", "x"}, out);
  EXPECT_EQ(out, "-ERR wrong number of arguments for 'mimir|help' command\r\n");
  out.clear();
  session.tls = true;
  database.execute(session, {"AUTH", "watcher", "x"}, out);
  ASSERT_EQ(out, "+OK\r\n");
  out.clear();
  database.execute(session, {"MIMIR", "NODES"}, out);
  EXPECT_EQ(out, "-NOPERM User watcher has no permissions to run the 'mimir|nodes' command\r\n");
}

TEST(ClusterFanout, ANodeWantsThePrefixesItsSubscriptionsNeed) {
  using Kind = command::PubSub::Kind;
  EXPECT_EQ(Fanout::prefix_of(Kind::channel, "news"), "c:news");
  EXPECT_EQ(Fanout::prefix_of(Kind::shard, "news"), "s:news");
  EXPECT_EQ(Fanout::prefix_of(Kind::pattern, "news.*"), "c:news.");
  EXPECT_EQ(Fanout::prefix_of(Kind::pattern, "__keyspace@0__:*"), "c:__keyspace@0__:");
  EXPECT_EQ(Fanout::prefix_of(Kind::pattern, "h?llo"), "c:h");
  EXPECT_EQ(Fanout::prefix_of(Kind::pattern, "*"), "c:");
  // A prefix another covers is left out, so a topic matches at most one.
  EXPECT_EQ(Fanout::minimal({{"c:news", 1}, {"c:news.", 2}, {"c:sport", 1}, {"s:news", 1}}), (std::vector<std::string>{"c:news", "c:sport", "s:news"}));
  EXPECT_EQ(Fanout::minimal({{"c:", 1}, {"c:news", 1}, {"s:x", 1}}), (std::vector<std::string>{"c:", "s:x"}));
}

TEST(ClusterDatabase, APublishAndANotificationReachEveryNodesSubscribers) {
  Cluster cluster(3);
  ASSERT_TRUE(cluster.converged());
  ASSERT_TRUE(cluster.found(0).committed);
  auto heard = std::make_shared<Heard>();
  size_t count = 0;
  const auto push = [heard](std::string bytes) {
    std::lock_guard guard(heard->mutex);
    heard->pushes.push_back(std::move(bytes));
  };
  cluster.databases[2]->pubsub().subscribe(command::PubSub::Kind::channel, 9001, "news", push, resp::Protocol::resp2, "subscribe", count);
  cluster.databases[2]->pubsub().subscribe(command::PubSub::Kind::pattern, 9001, "__keyspace@0__:*", push, resp::Protocol::resp2, "psubscribe", count);
  // Its interest reaches the other nodes as a push, not at once: a publish
  // made before it arrived goes nowhere (at most once), so publish until heard.
  bool reached = false;
  for (int attempt = 0; attempt < 50 && !reached; ++attempt) {
    EXPECT_EQ(cluster.run(0, {"PUBLISH", "news", "hello"}), ":0\r\n");
    reached = eventually_heard(*heard, "hello", 100ms);
  }
  EXPECT_TRUE(reached);
  // A write on another node: its notification is raised there and heard here.
  EXPECT_EQ(cluster.run(1, {"SET", "k", "v"}), "+OK\r\n");
  EXPECT_TRUE(eventually_heard(*heard, "__keyspace@0__:k"));
}

// Valkey's promise: once SUBSCRIBE is confirmed, a PUBLISH made after it
// reaches the subscriber, whichever node it is made on. The confirmation waits
// until the other nodes route the channel here (as Lir holds SUBACK).
TEST(ClusterDatabase, APublishMadeAfterSubscribeIsConfirmedReachesTheSubscriberFromAnyNode) {
  Cluster cluster(3);
  ASSERT_TRUE(cluster.converged());
  ASSERT_TRUE(cluster.found(0).committed);
  auto heard = std::make_shared<Heard>();
  cluster.sessions[2].push = [heard](std::string bytes) {
    std::lock_guard guard(heard->mutex);
    heard->pushes.push_back(std::move(bytes));
  };
  for (int i = 0; i < 5; ++i) {
    const std::string channel = "fresh:" + std::to_string(i);
    const std::string message = "message-" + std::to_string(i);
    cluster.run(2, {"SUBSCRIBE", channel});
    ASSERT_TRUE(heard->saw(channel)) << "no confirmation for " << channel;
    // Once, with no retry: the publisher's node must already route it.
    EXPECT_EQ(cluster.run(static_cast<size_t>(i % 2), {"PUBLISH", channel, message}), ":0\r\n");
    EXPECT_TRUE(eventually_heard(*heard, message)) << channel;
  }
}

// A node that loses its last subscriber stops routing the channel, and routes
// it again before a new SUBSCRIBE is confirmed.
TEST(ClusterDatabase, ASubscriberThatLeavesAndComesBackIsReachedAgain) {
  Cluster cluster(3);
  ASSERT_TRUE(cluster.converged());
  ASSERT_TRUE(cluster.found(0).committed);
  auto heard = std::make_shared<Heard>();
  cluster.sessions[2].push = [heard](std::string bytes) {
    std::lock_guard guard(heard->mutex);
    heard->pushes.push_back(std::move(bytes));
  };
  cluster.run(2, {"SUBSCRIBE", "news"});
  ASSERT_TRUE(heard->saw("subscribe"));
  // Answered in its reply or pushed, as the connection takes it.
  const std::string left = cluster.run(2, {"UNSUBSCRIBE", "news"});
  ASSERT_TRUE(left.find("unsubscribe") != std::string::npos || heard->saw("unsubscribe")) << left;
  cluster.run(2, {"SUBSCRIBE", "news"});
  EXPECT_EQ(cluster.run(0, {"PUBLISH", "news", "again"}), ":0\r\n");
  EXPECT_TRUE(eventually_heard(*heard, "again"));
}

// Dannan 0.15.0's fan-out carries a topic of at most 4096 bytes, two of them
// the kind's: a channel name over that is refused in words that name the
// bound as Dannan's and its fix, never thrown out of the fan-out or dropped
// unsaid (a defect, lifted in Dannan 0.16.0, when this test takes Valkey's
// behaviour). A keyspace event of a key that long is raised on its own node
// and the write stands.
TEST(ClusterDatabase, AChannelOverDannansFanoutBoundIsRefusedNamingIt) {
  Cluster cluster(3);
  ASSERT_TRUE(cluster.converged());
  ASSERT_TRUE(cluster.found(0).committed);
  auto heard = std::make_shared<Heard>();
  cluster.sessions[2].push = [heard](std::string bytes) {
    std::lock_guard guard(heard->mutex);
    heard->pushes.push_back(std::move(bytes));
  };
  const std::string over(4095, 'c');
  const std::string most(4094, 'm');
  const auto names_dannan = [](const std::string& reply) {
    return reply.rfind("-ERR ", 0) == 0 && reply.find("Dannan") != std::string::npos && reply.find("0.16.0") != std::string::npos;
  };
  EXPECT_TRUE(names_dannan(cluster.run(2, {"SUBSCRIBE", over})));
  EXPECT_TRUE(names_dannan(cluster.run(2, {"SSUBSCRIBE", over})));
  EXPECT_TRUE(names_dannan(cluster.run(2, {"PSUBSCRIBE", over + "*"})));
  EXPECT_TRUE(names_dannan(cluster.run(0, {"PUBLISH", over, "lost"})));
  EXPECT_TRUE(names_dannan(cluster.run(0, {"SPUBLISH", over, "lost"})));
  EXPECT_EQ(cluster.run(2, {"PUBSUB", "NUMSUB", over}), "*2\r\n$4095\r\n" + over + "\r\n:0\r\n");
  // A pattern is carried by its literal part: a long tail is no matter.
  cluster.run(2, {"PSUBSCRIBE", "p:*" + over});
  EXPECT_TRUE(heard->saw("psubscribe"));
  // At the bound, carried from any node.
  cluster.run(2, {"SUBSCRIBE", most});
  ASSERT_TRUE(heard->saw(most));
  EXPECT_EQ(cluster.run(0, {"PUBLISH", most, "carried"}), ":0\r\n");
  EXPECT_TRUE(eventually_heard(*heard, "carried"));
  // A key past it, with keyspace events on: the write stands and the node
  // answers on.
  EXPECT_EQ(cluster.run(1, {"SET", std::string(5000, 'k'), "v"}), "+OK\r\n");
  EXPECT_EQ(cluster.run(1, {"PING"}), "+PONG\r\n");
}

TEST(ClusterDatabase, ANodeRestartedWithoutItsStateCatchesUpBeforeItVotes) {
  Cluster cluster(3);
  ASSERT_TRUE(cluster.converged());
  ASSERT_TRUE(cluster.found(0).committed);
  for (int i = 0; i < 20; ++i) ASSERT_EQ(cluster.run(i % 2, {"SET", "key:" + std::to_string(i), std::to_string(i)}), "+OK\r\n");
  cluster.restart(2);
  EXPECT_FALSE(cluster.spaces[2]->store().ready());
  EXPECT_NE(cluster.run(2, {"INFO", "persistence"}).find("mimir_catching_up:1\r\n"), std::string::npos);
  ASSERT_TRUE(cluster.converged());
  auto caught = std::make_shared<std::promise<void>>();
  cluster.agreements[2]->recover([caught] { caught->set_value(); });
  ASSERT_EQ(caught->get_future().wait_for(30s), std::future_status::ready);
  EXPECT_TRUE(cluster.spaces[2]->store().ready());
  // Told through the store it was given, whichever store that is.
  EXPECT_EQ(cluster.stores[2]->caught_ups.load(), 1);
  // Its view holds every key, and it serves writes again.
  for (int i = 0; i < 20; ++i)
    EXPECT_EQ(cluster.run(2, {"GET", "key:" + std::to_string(i)}), "$" + std::to_string(std::to_string(i).size()) + "\r\n" + std::to_string(i) + "\r\n") << i;
  EXPECT_EQ(cluster.run(2, {"INCR", "key:3"}), ":4\r\n");
  EXPECT_TRUE(cluster.eventually(0, {"GET", "key:3"}, "$1\r\n4\r\n"));
}

// Whether `node`'s INFO persistence holds `line` within 30 s.
bool info_shows(Cluster& cluster, size_t node, const std::string& line) {
  const auto until = std::chrono::steady_clock::now() + 30s;
  while (std::chrono::steady_clock::now() < until) {
    if (cluster.run(node, {"INFO", "persistence"}).find(line) != std::string::npos) return true;
    std::this_thread::sleep_for(50ms);
  }
  return false;
}

// Every key of the twenty a test wrote, read on `node`.
void expect_every_key(Cluster& cluster, size_t node) {
  for (int i = 0; i < 20; ++i)
    EXPECT_EQ(cluster.run(node, {"GET", "key:" + std::to_string(i)}), "$" + std::to_string(std::to_string(i).size()) + "\r\n" + std::to_string(i) + "\r\n")
        << i;
}

// The view filled from the store is outside input (0.3.0's design, sections
// 3a and 8): a record that does not decode is left out of the view and
// repaired before the node votes, read from a majority of the others and
// written over the damaged one, with no restart. Then the whole view answers
// again, and INFO counts the damaged record and the repair. Recovery's own
// catch-up writes every name the others hold whole, so the damage here is one
// that write did not clear: a store that missed it once.
TEST(ClusterDatabase, ADamagedRecordInTheStoreIsRepairedFromAMajority) {
  Cluster cluster(3);
  ASSERT_TRUE(cluster.converged());
  ASSERT_TRUE(cluster.found(0).committed);
  for (int i = 0; i < 20; ++i) ASSERT_EQ(cluster.run(i % 2, {"SET", "key:" + std::to_string(i), std::to_string(i)}), "+OK\r\n");
  cluster.restart(2);
  ASSERT_TRUE(cluster.converged());
  cluster.stores[2]->damage(name_of(0, "key:7"), 1);
  auto caught = std::make_shared<std::promise<void>>();
  cluster.agreements[2]->recover([caught] { caught->set_value(); });
  ASSERT_EQ(caught->get_future().wait_for(30s), std::future_status::ready);
  EXPECT_TRUE(cluster.spaces[2]->store().ready());
  EXPECT_FALSE(cluster.stores[2]->damage_left());
  EXPECT_EQ(cluster.run(2, {"DBSIZE"}), ":20\r\n");
  EXPECT_TRUE(cluster.run(2, {"KEYS", "*"}).starts_with("*20\r\n"));
  EXPECT_TRUE(cluster.run(2, {"SCAN", "0", "COUNT", "1000"}).starts_with("*2\r\n$1\r\n0\r\n*20\r\n"));
  const auto info = cluster.run(2, {"INFO", "persistence"});
  EXPECT_NE(info.find("mimir_store_damaged_records:1\r\n"), std::string::npos) << info;
  EXPECT_NE(info.find("mimir_store_repairs:1\r\n"), std::string::npos) << info;
  EXPECT_NE(info.find("mimir_store_repair_failed:\r\n"), std::string::npos) << info;
  expect_every_key(cluster, 2);
  EXPECT_EQ(cluster.run(2, {"INCR", "key:3"}), ":4\r\n");
  EXPECT_TRUE(cluster.eventually(0, {"GET", "key:3"}, "$1\r\n4\r\n"));
}

// A repair that cannot finish (the store fails to take the record) keeps the
// node abstaining, never voting with the damaged state: past the bound it is
// said in INFO, tried again each bound, and meanwhile a read naming a key is
// confirmed with a majority and a read of the whole view is refused. Once the
// store takes the record the next try repairs it and the node votes.
TEST(ClusterDatabase, ARepairThatCannotFinishKeepsTheNodeAbstainingAndIsSaid) {
  Cluster cluster(3);
  ASSERT_TRUE(cluster.converged());
  ASSERT_TRUE(cluster.found(0).committed);
  for (int i = 0; i < 20; ++i) ASSERT_EQ(cluster.run(i % 2, {"SET", "key:" + std::to_string(i), std::to_string(i)}), "+OK\r\n");
  cluster.restart(2);
  ASSERT_TRUE(cluster.converged());
  cluster.stores[2]->damage(name_of(0, "key:7"), RecordingStore::every_write);
  auto caught = std::make_shared<std::promise<void>>();
  cluster.agreements[2]->recover([caught] { caught->set_value(); });
  const auto shard = std::to_string(shard_of("key:7", shards));
  ASSERT_TRUE(info_shows(cluster, 2, "mimir_store_repair_failed:" + shard + "\r\n"));
  EXPECT_FALSE(cluster.spaces[2]->store().ready());
  EXPECT_TRUE(cluster.run(2, {"DBSIZE"}).starts_with("-LOADING ")) << cluster.run(2, {"DBSIZE"});
  // The refusal says why, so an operator sees a node that cannot repair.
  EXPECT_NE(cluster.run(2, {"DBSIZE"}).find("could not repair (shards " + shard + ")"), std::string::npos) << cluster.run(2, {"DBSIZE"});
  EXPECT_TRUE(cluster.run(2, {"SCAN", "0"}).starts_with("-LOADING "));
  EXPECT_EQ(cluster.run(2, {"GET", "key:7"}), "$1\r\n7\r\n");
  expect_every_key(cluster, 2);
  EXPECT_EQ(cluster.run(2, {"INCR", "key:3"}), ":4\r\n");
  EXPECT_TRUE(cluster.eventually(0, {"GET", "key:3"}, "$1\r\n4\r\n"));
  cluster.stores[2]->unstick();
  ASSERT_EQ(caught->get_future().wait_for(30s), std::future_status::ready);
  EXPECT_TRUE(cluster.spaces[2]->store().ready());
  EXPECT_EQ(cluster.run(2, {"DBSIZE"}), ":20\r\n");
  const auto info = cluster.run(2, {"INFO", "persistence"});
  EXPECT_NE(info.find("mimir_store_repair_failed:\r\n"), std::string::npos) << info;
  EXPECT_NE(info.find("mimir_store_repairs:1\r\n"), std::string::npos) << info;
}

// A key holding a transaction's intent is no damage (the transactions
// addendum, section 6): filling the view from the store gives it the value
// the intent kept, if any, and reads the key strictly, even when this build
// cannot read the intent. A transaction's record, under Dannan's reserved
// prefix, is Dannan's and left out. None is counted, kept aside or repaired,
// and the node votes at once.
TEST(ClusterDatabase, AnIntentOrATransactionRecordInTheStoreIsNoDamage) {
  Cluster cluster(3);
  ASSERT_TRUE(cluster.converged());
  ASSERT_TRUE(cluster.found(0).committed);
  for (int i = 0; i < 20; ++i) ASSERT_EQ(cluster.run(i % 2, {"SET", "key:" + std::to_string(i), std::to_string(i)}), "+OK\r\n");
  const auto dumped = cluster.run(0, {"DUMP", "key:7"});
  const auto body = dumped.find("\r\n");
  ASSERT_NE(body, std::string::npos);
  Record before;
  before.payload = dumped.substr(body + 2, dumped.size() - body - 4);
  agree::Intent keeping;
  keeping.kept = encode(before);
  ASSERT_TRUE(keeping.kept);
  const agree::Intent creating;
  cluster.restart(2);
  ASSERT_TRUE(cluster.converged());
  cluster.stores[2]->damage(name_of(0, "key:7"), RecordingStore::every_write, agree::encode_intent(keeping));
  cluster.stores[2]->damage(name_of(0, "key:8"), RecordingStore::every_write, agree::encode_intent(creating));
  cluster.stores[2]->damage(name_of(0, "key:9"), RecordingStore::every_write, agree::Bytes{0xFF, 'D', 'N', 'T', 'I', 9});
  cluster.stores[2]->plant(0, agree::record_name(agree::TxnId{}), agree::Bytes{1, 2, 3});
  auto caught = std::make_shared<std::promise<void>>();
  cluster.agreements[2]->recover([caught] { caught->set_value(); });
  ASSERT_EQ(caught->get_future().wait_for(30s), std::future_status::ready);
  EXPECT_TRUE(cluster.spaces[2]->store().ready());
  for (const auto* key : {"key:7", "key:8", "key:9"}) EXPECT_FALSE(cluster.agreements[2]->key_settled(key)) << key;
  EXPECT_TRUE(cluster.agreements[2]->key_settled("key:3"));
  EXPECT_TRUE(cluster.run(2, {"DBSIZE"}).starts_with(":")) << cluster.run(2, {"DBSIZE"});
  const auto info = cluster.run(2, {"INFO", "persistence"});
  EXPECT_NE(info.find("mimir_store_damaged_records:0\r\n"), std::string::npos) << info;
  EXPECT_NE(info.find("mimir_store_repairs:0\r\n"), std::string::npos) << info;
  EXPECT_TRUE(cluster.agreements[2]->damaged_records().empty());
}

// What a damaged record held is kept aside for diagnosis (0.3.0's design,
// section 8): its bytes in memory, never served, shown to an admin by MIMIR
// DAMAGED. How many are kept and how much of each are settings, defaulting to
// 16 and 1 MiB, since Redis has no such bound (the capability principle).
TEST(ClusterDatabase, ADamagedRecordIsKeptAsideAndShownToAnAdmin) {
  Cluster cluster(3);
  ASSERT_TRUE(cluster.converged());
  ASSERT_TRUE(cluster.found(0).committed);
  for (int i = 0; i < 20; ++i) ASSERT_EQ(cluster.run(i % 2, {"SET", "key:" + std::to_string(i), std::to_string(i)}), "+OK\r\n");
  EXPECT_EQ(cluster.run(2, {"CONFIG", "GET", "mimir-damaged-records-kept"}), "*2\r\n$26\r\nmimir-damaged-records-kept\r\n$2\r\n16\r\n");
  EXPECT_EQ(cluster.run(2, {"CONFIG", "GET", "mimir-damaged-record-bytes"}), "*2\r\n$26\r\nmimir-damaged-record-bytes\r\n$7\r\n1048576\r\n");
  EXPECT_TRUE(cluster.run(2, {"CONFIG", "SET", "mimir-damaged-record-bytes", "x"}).starts_with("-ERR CONFIG SET failed"));
  EXPECT_EQ(cluster.run(2, {"MIMIR", "DAMAGED"}), "*0\r\n");
  // Only an admin may read what the store held.
  const auto dangerous = cluster.run(2, {"ACL", "CAT", "dangerous"});
  EXPECT_NE(dangerous.find("mimir|damaged"), std::string::npos) << dangerous;
  const auto admin = cluster.run(2, {"ACL", "CAT", "admin"});
  EXPECT_NE(admin.find("mimir|damaged"), std::string::npos) << admin;
  // Two of the three bytes are kept, and the length says three.
  cluster.restart(2);
  ASSERT_TRUE(cluster.converged());
  EXPECT_EQ(cluster.run(2, {"CONFIG", "SET", "mimir-damaged-record-bytes", "2"}), "+OK\r\n");
  cluster.stores[2]->damage(name_of(0, "key:7"), 1);
  auto caught = std::make_shared<std::promise<void>>();
  cluster.agreements[2]->recover([caught] { caught->set_value(); });
  ASSERT_EQ(caught->get_future().wait_for(30s), std::future_status::ready);
  const auto shard = shard_of("key:7", shards);
  const auto named = name_of(0, "key:7");
  const std::string name(named.begin(), named.end());
  EXPECT_EQ(cluster.run(2, {"MIMIR", "DAMAGED"}), "*1\r\n*14\r\n$5\r\nshard\r\n:" + std::to_string(shard) +
                                                      "\r\n$2\r\ndb\r\n:0\r\n$3\r\nkey\r\n$5\r\nkey:7\r\n" + "$4\r\nname\r\n$" + std::to_string(name.size()) +
                                                      "\r\n" + name + "\r\n$6\r\nlength\r\n:3\r\n" +
                                                      "$3\r\nwhy\r\n$26\r\nthe record does not decode\r\n$5\r\nbytes\r\n$2\r\n\xff\xff\r\n");
  // Kept aside, never served: the key reads as the cluster holds it.
  EXPECT_EQ(cluster.run(2, {"GET", "key:7"}), "$1\r\n7\r\n");
  const auto info = cluster.run(2, {"INFO", "persistence"});
  EXPECT_NE(info.find("mimir_store_damaged_records_not_kept:0\r\n"), std::string::npos) << info;
}

// A damaged record past the number kept is counted and logged, not kept.
TEST(ClusterDatabase, ADamagedRecordPastTheNumberKeptIsCounted) {
  Cluster cluster(3);
  ASSERT_TRUE(cluster.converged());
  ASSERT_TRUE(cluster.found(0).committed);
  for (int i = 0; i < 20; ++i) ASSERT_EQ(cluster.run(i % 2, {"SET", "key:" + std::to_string(i), std::to_string(i)}), "+OK\r\n");
  cluster.restart(2);
  ASSERT_TRUE(cluster.converged());
  EXPECT_EQ(cluster.run(2, {"CONFIG", "SET", "mimir-damaged-records-kept", "0"}), "+OK\r\n");
  cluster.stores[2]->damage(name_of(0, "key:7"), 1);
  auto caught = std::make_shared<std::promise<void>>();
  cluster.agreements[2]->recover([caught] { caught->set_value(); });
  ASSERT_EQ(caught->get_future().wait_for(30s), std::future_status::ready);
  EXPECT_EQ(cluster.run(2, {"MIMIR", "DAMAGED"}), "*0\r\n");
  const auto info = cluster.run(2, {"INFO", "persistence"});
  EXPECT_NE(info.find("mimir_store_damaged_records:1\r\n"), std::string::npos) << info;
  EXPECT_NE(info.find("mimir_store_damaged_records_not_kept:1\r\n"), std::string::npos) << info;
}

// A shard's damaged records are repaired at most fill_batch at a time, so one
// with more of them than a single change may name is repaired all the same, and
// counts as one repair.
TEST(ClusterDatabase, ARepairOfMoreNamesThanOneChangeMayHoldFinishes) {
  Cluster cluster(3);
  ASSERT_TRUE(cluster.converged());
  ASSERT_TRUE(cluster.found(0).committed);
  std::vector<std::string> keys;
  for (size_t i = 0; keys.size() < agree::max_names + 100; ++i) {
    auto key = "repair:" + std::to_string(i);
    if (shard_of(key, shards) == 0) keys.push_back(std::move(key));
  }
  ASSERT_EQ(cluster.run(0, {"SET", keys.front(), "v"}), "+OK\r\n");
  const auto dumped = cluster.run(0, {"DUMP", keys.front()});
  const auto body = dumped.find("\r\n");
  ASSERT_NE(body, std::string::npos);
  Record record;
  record.payload = dumped.substr(body + 2, dumped.size() - body - 4);
  const auto bytes = encode(record);
  ASSERT_TRUE(bytes);
  for (const auto& key : keys) ASSERT_TRUE(cluster.put_raw(0, key, *bytes).committed) << key;
  cluster.restart(2);
  ASSERT_TRUE(cluster.converged());
  for (const auto& key : keys) cluster.stores[2]->damage(name_of(0, key), 1);
  auto caught = std::make_shared<std::promise<void>>();
  cluster.agreements[2]->recover([caught] { caught->set_value(); });
  ASSERT_EQ(caught->get_future().wait_for(30s), std::future_status::ready);
  EXPECT_TRUE(cluster.spaces[2]->store().ready());
  EXPECT_FALSE(cluster.stores[2]->damage_left());
  EXPECT_LE(cluster.stores[2]->most_kept.load(), fill_batch);
  EXPECT_EQ(cluster.run(2, {"DBSIZE"}), ":" + std::to_string(keys.size()) + "\r\n");
  EXPECT_EQ(cluster.run(2, {"GET", keys.back()}), "$1\r\nv\r\n");
  const auto info = cluster.run(2, {"INFO", "persistence"});
  EXPECT_NE(info.find("mimir_store_damaged_records:" + std::to_string(keys.size()) + "\r\n"), std::string::npos) << info;
  EXPECT_NE(info.find("mimir_store_repairs:1\r\n"), std::string::npos) << info;
}

// A node's view is empty when it restarts: until it has caught up, a read that
// names its keys is answered from a majority, never from that view.
TEST(ClusterDatabase, ANodeCatchingUpReadsTheKeysNamedFromAMajority) {
  Cluster cluster(3);
  ASSERT_TRUE(cluster.converged());
  ASSERT_TRUE(cluster.found(0).committed);
  ASSERT_EQ(cluster.run(0, {"SET", "k", "v"}), "+OK\r\n");
  ASSERT_EQ(cluster.run(0, {"SET", "other", "w"}), "+OK\r\n");
  ASSERT_EQ(cluster.run(0, {"RPUSH", "list", "2", "1"}), ":2\r\n");
  cluster.restart(2);
  ASSERT_TRUE(cluster.converged());
  ASSERT_FALSE(cluster.spaces[2]->store().ready());
  // Each is the first to name its key, so none finds what another brought.
  EXPECT_EQ(cluster.run(2, {"GET", "k"}), "$1\r\nv\r\n");
  EXPECT_EQ(cluster.run(2, {"EXISTS", "other", "never"}), ":1\r\n");
  EXPECT_EQ(cluster.run(2, {"SORT", "list"}), "*2\r\n$1\r\n1\r\n$1\r\n2\r\n");
  EXPECT_EQ(cluster.run(2, {"GET", "never"}), "$-1\r\n");
  EXPECT_FALSE(cluster.spaces[2]->store().ready());
}

// The keys a read-only script or a transaction names are confirmed as a lone
// read's are.
TEST(ClusterDatabase, ANodeCatchingUpConfirmsTheKeysOfAScriptAndATransaction) {
  Cluster cluster(3);
  ASSERT_TRUE(cluster.converged());
  ASSERT_TRUE(cluster.found(0).committed);
  ASSERT_EQ(cluster.run(0, {"SET", "k", "v"}), "+OK\r\n");
  ASSERT_EQ(cluster.run(0, {"SET", "other", "w"}), "+OK\r\n");
  cluster.restart(2);
  ASSERT_TRUE(cluster.converged());
  EXPECT_EQ(cluster.run(2, {"EVAL_RO", "return redis.call('GET', KEYS[1])", "1", "k"}), "$1\r\nv\r\n");
  EXPECT_EQ(cluster.run(2, {"MULTI"}), "+OK\r\n");
  EXPECT_EQ(cluster.run(2, {"GET", "other"}), "+QUEUED\r\n");
  // Confirmed or refused, but never an empty answer.
  const auto exec = cluster.run(2, {"EXEC"});
  EXPECT_TRUE(exec == "*1\r\n$1\r\nw\r\n" || exec.starts_with("-LOADING ")) << exec;
}

// A key in a shard other than `key`'s.
std::string apart_from(const std::string& key) {
  for (int i = 0;; ++i)
    if (auto other = key + ":" + std::to_string(i); shard_of(other, shards) != shard_of(key, shards)) return other;
}

// The tests below marked DISABLED_ wait on transact() (Dannan 0.16.0) and are
// enabled in the commit that moves EXEC and EVAL onto it.

// An EXEC that writes keys of several shards is one transaction (the
// transactions addendum, section 2): every key or none, on every node.
TEST(ClusterDatabase, DISABLED_AnExecOverKeysOfSeveralShardsCommitsWhole) {
  Cluster cluster(3);
  ASSERT_TRUE(cluster.converged());
  ASSERT_TRUE(cluster.found(0).committed);
  const auto other = apart_from("a");
  EXPECT_EQ(cluster.run(1, {"MULTI"}), "+OK\r\n");
  EXPECT_EQ(cluster.run(1, {"SET", "a", "1"}), "+QUEUED\r\n");
  EXPECT_EQ(cluster.run(1, {"SADD", other, "m"}), "+QUEUED\r\n");
  EXPECT_EQ(cluster.run(1, {"EXEC"}), "*2\r\n+OK\r\n:1\r\n");
  for (size_t node = 0; node < 3; ++node) {
    EXPECT_TRUE(cluster.eventually(node, {"GET", "a"}, "$1\r\n1\r\n")) << node;
    EXPECT_TRUE(cluster.eventually(node, {"SISMEMBER", other, "m"}, ":1\r\n")) << node;
  }
}

// A command error inside the EXEC is Valkey's: its reply holds the error and
// the other commands still apply (section 2).
TEST(ClusterDatabase, DISABLED_AWrongTypeInsideAnExecOverSeveralShardsKeepsTheRest) {
  Cluster cluster(3);
  ASSERT_TRUE(cluster.converged());
  ASSERT_TRUE(cluster.found(0).committed);
  const auto other = apart_from("s");
  ASSERT_EQ(cluster.run(0, {"SET", "s", "x"}), "+OK\r\n");
  EXPECT_EQ(cluster.run(0, {"MULTI"}), "+OK\r\n");
  EXPECT_EQ(cluster.run(0, {"SADD", "s", "m"}), "+QUEUED\r\n");
  EXPECT_EQ(cluster.run(0, {"SET", other, "2"}), "+QUEUED\r\n");
  EXPECT_EQ(cluster.run(0, {"EXEC"}), "*2\r\n-WRONGTYPE Operation against a key holding the wrong kind of value\r\n+OK\r\n");
  for (size_t node = 0; node < 3; ++node) {
    EXPECT_TRUE(cluster.eventually(node, {"GET", other}, "$1\r\n2\r\n")) << node;
    EXPECT_TRUE(cluster.eventually(node, {"GET", "s"}, "$1\r\nx\r\n")) << node;
  }
}

// A queue that failed to queue is refused before anything is proposed, and
// writes nothing (section 2).
TEST(ClusterDatabase, AnExecAbortOverSeveralShardsWritesNothing) {
  Cluster cluster(3);
  ASSERT_TRUE(cluster.converged());
  ASSERT_TRUE(cluster.found(0).committed);
  const auto other = apart_from("a");
  EXPECT_EQ(cluster.run(0, {"MULTI"}), "+OK\r\n");
  EXPECT_EQ(cluster.run(0, {"SET", "a", "1"}), "+QUEUED\r\n");
  EXPECT_EQ(cluster.run(0, {"SET", other}), "-ERR wrong number of arguments for 'set' command\r\n");
  EXPECT_EQ(cluster.run(0, {"EXEC"}), "-EXECABORT Transaction discarded because of previous errors.\r\n");
  EXPECT_EQ(cluster.run(0, {"CLIENT", "STRICT", "ON"}), "+OK\r\n");
  EXPECT_EQ(cluster.run(0, {"EXISTS", "a", other}), ":0\r\n");
}

// A script declaring keys of several shards is one transaction (section 3):
// its writes commit whole, and one that answers without writing (an owner
// that differs) commits nothing and answers its reply.
TEST(ClusterDatabase, DISABLED_AScriptOverSeveralShardsCommitsWholeOrNothing) {
  Cluster cluster(3);
  ASSERT_TRUE(cluster.converged());
  ASSERT_TRUE(cluster.found(0).committed);
  const auto batch = apart_from("lock");
  const std::string owned = "if redis.call('GET', KEYS[1]) == ARGV[1] then redis.call('SET', KEYS[2], ARGV[2]) return 1 end return 0";
  ASSERT_EQ(cluster.run(0, {"SET", "lock", "A", "NX", "PX", "60000"}), "+OK\r\n");
  EXPECT_EQ(cluster.run(1, {"EVAL", owned, "2", "lock", batch, "B", "from-b"}), ":0\r\n");
  EXPECT_EQ(cluster.run(1, {"EVAL", owned, "2", "lock", batch, "A", "from-a"}), ":1\r\n");
  for (size_t node = 0; node < 3; ++node) EXPECT_TRUE(cluster.eventually(node, {"GET", batch}, "$6\r\nfrom-a\r\n")) << node;
  EXPECT_EQ(cluster.run(2, {"EVAL", owned, "2", "lock", batch, "B", "from-b"}), ":0\r\n");
  EXPECT_EQ(cluster.run(2, {"CLIENT", "STRICT", "ON"}), "+OK\r\n");
  EXPECT_EQ(cluster.run(2, {"GET", batch}), "$6\r\nfrom-a\r\n");
}

// `count` keys, each in a shard of its own, `count` at most `shards`.
std::vector<std::string> in_shards(size_t count, const std::string& prefix) {
  std::vector<std::string> keys;
  std::set<uint32_t> taken;
  for (int i = 0; keys.size() < count; ++i)
    if (auto key = prefix + ":" + std::to_string(i); taken.insert(shard_of(key, shards)).second) keys.push_back(std::move(key));
  return keys;
}

// WATCH over keys of several shards: Valkey 8 has no CROSSSLOT outside
// cluster mode, so any keys mix. These wait on Dannan 0.16.0's guards across
// several slots (Decisions, 2026-12-15): a watched key is compared, never
// locked or rewritten into the transaction.

// Case c: keys watched in two shards, the write in a third. A change to the
// second watched key, made on another node, aborts the EXEC; untouched, it
// commits.
TEST(ClusterDatabase, DISABLED_AWatchOverTwoShardsAbortsAnExecWritingAThird) {
  Cluster cluster(3);
  ASSERT_TRUE(cluster.converged());
  ASSERT_TRUE(cluster.found(0).committed);
  const auto keys = in_shards(3, "w");
  const auto &a = keys[0], &c = keys[1], &b = keys[2];
  ASSERT_EQ(cluster.run(0, {"SET", a, "1"}), "+OK\r\n");
  ASSERT_EQ(cluster.run(0, {"SET", c, "1"}), "+OK\r\n");
  EXPECT_EQ(cluster.run(1, {"WATCH", a, c}), "+OK\r\n");
  EXPECT_EQ(cluster.run(2, {"SET", c, "2"}), "+OK\r\n");
  EXPECT_EQ(cluster.run(1, {"MULTI"}), "+OK\r\n");
  EXPECT_EQ(cluster.run(1, {"SET", b, "x"}), "+QUEUED\r\n");
  EXPECT_EQ(cluster.run(1, {"EXEC"}), "*-1\r\n");
  EXPECT_EQ(cluster.run(1, {"WATCH", a, c}), "+OK\r\n");
  EXPECT_EQ(cluster.run(1, {"MULTI"}), "+OK\r\n");
  EXPECT_EQ(cluster.run(1, {"SET", b, "y"}), "+QUEUED\r\n");
  EXPECT_EQ(cluster.run(1, {"EXEC"}), "*1\r\n+OK\r\n");
  EXPECT_EQ(cluster.run(0, {"CLIENT", "STRICT", "ON"}), "+OK\r\n");
  EXPECT_EQ(cluster.run(0, {"GET", b}), "$1\r\ny\r\n");
  EXPECT_EQ(cluster.run(0, {"GET", c}), "$1\r\n2\r\n");
}

// Case d: optimistic locking over a set of many keys across every shard, each
// holding a value of some size. Valkey has no bound on what WATCH names; the
// EXEC commits, and a change to any one of them aborts it.
TEST(ClusterDatabase, DISABLED_AWatchOverManyKeysInEveryShardCommits) {
  Cluster cluster(3);
  ASSERT_TRUE(cluster.converged());
  ASSERT_TRUE(cluster.found(0).committed);
  const std::string value(4096, 'v');
  std::vector<std::string> watch = {"WATCH"};
  for (int i = 0; i < 512; ++i) {
    watch.push_back("many:" + std::to_string(i));
    ASSERT_EQ(cluster.run(0, {"SET", watch.back(), value}), "+OK\r\n") << i;
  }
  const auto target = apart_from(watch[1]);
  EXPECT_EQ(cluster.run(1, watch), "+OK\r\n");
  EXPECT_EQ(cluster.run(1, {"MULTI"}), "+OK\r\n");
  EXPECT_EQ(cluster.run(1, {"SET", target, "done"}), "+QUEUED\r\n");
  EXPECT_EQ(cluster.run(1, {"EXEC"}), "*1\r\n+OK\r\n");
  EXPECT_EQ(cluster.run(1, watch), "+OK\r\n");
  EXPECT_EQ(cluster.run(2, {"APPEND", watch[300], "!"}), ":4097\r\n");
  EXPECT_EQ(cluster.run(1, {"MULTI"}), "+OK\r\n");
  EXPECT_EQ(cluster.run(1, {"SET", target, "again"}), "+QUEUED\r\n");
  EXPECT_EQ(cluster.run(1, {"EXEC"}), "*-1\r\n");
  EXPECT_EQ(cluster.run(0, {"CLIENT", "STRICT", "ON"}), "+OK\r\n");
  EXPECT_EQ(cluster.run(0, {"GET", target}), "$4\r\ndone\r\n");
}

// Case e: an EXEC that only reads still aborts when a key watched in another
// shard changed; decided at one point over both watched shards.
TEST(ClusterDatabase, DISABLED_AReadOnlyExecWatchingTwoShardsAborts) {
  Cluster cluster(3);
  ASSERT_TRUE(cluster.converged());
  ASSERT_TRUE(cluster.found(0).committed);
  const auto keys = in_shards(3, "r");
  ASSERT_EQ(cluster.run(0, {"SET", keys[0], "1"}), "+OK\r\n");
  ASSERT_EQ(cluster.run(0, {"SET", keys[1], "1"}), "+OK\r\n");
  ASSERT_EQ(cluster.run(0, {"SET", keys[2], "z"}), "+OK\r\n");
  EXPECT_EQ(cluster.run(1, {"WATCH", keys[0], keys[1]}), "+OK\r\n");
  EXPECT_EQ(cluster.run(2, {"INCR", keys[1]}), ":2\r\n");
  EXPECT_EQ(cluster.run(1, {"MULTI"}), "+OK\r\n");
  EXPECT_EQ(cluster.run(1, {"GET", keys[2]}), "+QUEUED\r\n");
  EXPECT_EQ(cluster.run(1, {"EXEC"}), "*-1\r\n");
  EXPECT_EQ(cluster.run(1, {"WATCH", keys[0], keys[1]}), "+OK\r\n");
  EXPECT_EQ(cluster.run(1, {"MULTI"}), "+OK\r\n");
  EXPECT_EQ(cluster.run(1, {"GET", keys[2]}), "+QUEUED\r\n");
  EXPECT_EQ(cluster.run(1, {"EXEC"}), "*1\r\n$1\r\nz\r\n");
}

// `key`'s register on a majority given `value` and one more write than it
// had, as another node's commit whose notice never came: no node's view is
// told. `scratch` is a key used to make the value's DUMP payload.
void commit_unannounced(Cluster& cluster, const std::string& key, const std::string& value, const std::string& scratch) {
  ASSERT_EQ(cluster.run(0, {"SET", scratch, value}), "+OK\r\n");
  const std::string dumped = cluster.run(0, {"DUMP", scratch});
  const size_t header = dumped.find("\r\n");
  ASSERT_NE(header, std::string::npos);
  const size_t length = std::stoul(dumped.substr(1, header - 1));
  const auto held = cluster.read(0, key);
  ASSERT_TRUE(held.committed) << held.why;
  auto record = decode_value(held.values.at(0));
  ASSERT_TRUE(record);
  record->payload = dumped.substr(header + 2, length);
  record->serial += 1;
  const auto bytes = encode(*record);
  ASSERT_TRUE(bytes);
  ASSERT_TRUE(cluster.put_raw(2, key, *bytes).committed);
}

// An EXEC that only reads aborts when a watched key was changed elsewhere
// after the WATCH, though this node's view has not heard of the change.
TEST(ClusterDatabase, AReadOnlyExecSeesAWatchedKeyChangedOnAnotherNode) {
  Cluster cluster(3);
  ASSERT_TRUE(cluster.converged());
  ASSERT_TRUE(cluster.found(0).committed);
  ASSERT_EQ(cluster.run(0, {"SET", "w", "1"}), "+OK\r\n");
  ASSERT_TRUE(cluster.eventually(1, {"GET", "w"}, "$1\r\n1\r\n"));
  EXPECT_EQ(cluster.run(1, {"WATCH", "w"}), "+OK\r\n");
  commit_unannounced(cluster, "w", "2", "scratch");
  EXPECT_EQ(cluster.run(1, {"MULTI"}), "+OK\r\n");
  EXPECT_EQ(cluster.run(1, {"GET", "w"}), "+QUEUED\r\n");
  EXPECT_EQ(cluster.run(1, {"EXEC"}), "*-1\r\n");
}

// A replica behind the WATCH: the WATCH found a newer write than this node
// has applied, and nothing wrote the key since, so the EXEC answers the
// value the WATCH saw, never the stale one this node still holds.
TEST(ClusterDatabase, AReadOnlyExecOnALaggingReplicaAnswersNoStaleValue) {
  Cluster cluster(3);
  ASSERT_TRUE(cluster.converged());
  ASSERT_TRUE(cluster.found(0).committed);
  ASSERT_EQ(cluster.run(0, {"SET", "w", "1"}), "+OK\r\n");
  ASSERT_TRUE(cluster.eventually(1, {"GET", "w"}, "$1\r\n1\r\n"));
  commit_unannounced(cluster, "w", "2", "scratch");
  EXPECT_EQ(cluster.run(1, {"WATCH", "w"}), "+OK\r\n");
  EXPECT_EQ(cluster.run(1, {"MULTI"}), "+OK\r\n");
  EXPECT_EQ(cluster.run(1, {"GET", "w"}), "+QUEUED\r\n");
  EXPECT_EQ(cluster.run(1, {"EXEC"}), "*1\r\n$1\r\n2\r\n");
}

// Case f: a watched key that did not exist is created on another node, and a
// watched key that existed is deleted there: each aborts an EXEC writing
// another shard.
TEST(ClusterDatabase, DISABLED_AWatchedKeyCreatedOrDeletedElsewhereAbortsTheExec) {
  Cluster cluster(3);
  ASSERT_TRUE(cluster.converged());
  ASSERT_TRUE(cluster.found(0).committed);
  const auto keys = in_shards(3, "f");
  const auto &absent = keys[0], &present = keys[1], &target = keys[2];
  ASSERT_EQ(cluster.run(0, {"SET", present, "p"}), "+OK\r\n");
  EXPECT_EQ(cluster.run(1, {"WATCH", absent}), "+OK\r\n");
  EXPECT_EQ(cluster.run(2, {"SET", absent, "now"}), "+OK\r\n");
  EXPECT_EQ(cluster.run(1, {"MULTI"}), "+OK\r\n");
  EXPECT_EQ(cluster.run(1, {"SET", target, "1"}), "+QUEUED\r\n");
  EXPECT_EQ(cluster.run(1, {"EXEC"}), "*-1\r\n");
  EXPECT_EQ(cluster.run(1, {"WATCH", present}), "+OK\r\n");
  EXPECT_EQ(cluster.run(2, {"DEL", present}), ":1\r\n");
  EXPECT_EQ(cluster.run(1, {"MULTI"}), "+OK\r\n");
  EXPECT_EQ(cluster.run(1, {"SET", target, "2"}), "+QUEUED\r\n");
  EXPECT_EQ(cluster.run(1, {"EXEC"}), "*-1\r\n");
  EXPECT_EQ(cluster.run(0, {"CLIENT", "STRICT", "ON"}), "+OK\r\n");
  EXPECT_EQ(cluster.run(0, {"EXISTS", target}), ":0\r\n");
}

// A read of the whole view cannot be confirmed key by key, so it is refused
// until the view is whole; what reads no key is served throughout.
TEST(ClusterDatabase, ANodeCatchingUpRefusesAReadOfItsWholeView) {
  Cluster cluster(3);
  ASSERT_TRUE(cluster.converged());
  ASSERT_TRUE(cluster.found(0).committed);
  ASSERT_EQ(cluster.run(0, {"SET", "k", "v"}), "+OK\r\n");
  cluster.restart(2);
  ASSERT_TRUE(cluster.converged());
  const std::vector<std::vector<std::string>> whole = {{"SCAN", "0"}, {"KEYS", "*"}, {"DBSIZE"}, {"RANDOMKEY"}, {"EVAL", "return redis.call('GET', 'k')", "0"}};
  for (const auto& args : whole) {
    const auto reply = cluster.run(2, args);
    EXPECT_TRUE(reply.starts_with("-LOADING ")) << args[0] << ": " << reply;
  }
  EXPECT_EQ(cluster.run(2, {"PING"}), "+PONG\r\n");
  EXPECT_EQ(cluster.run(2, {"EVAL", "return 7", "0"}), ":7\r\n");
  EXPECT_NE(cluster.run(2, {"INFO", "persistence"}).find("loading:0\r\n"), std::string::npos);
  auto caught = std::make_shared<std::promise<void>>();
  cluster.agreements[2]->recover([caught] { caught->set_value(); });
  ASSERT_EQ(caught->get_future().wait_for(30s), std::future_status::ready);
  EXPECT_EQ(cluster.run(2, {"DBSIZE"}), ":1\r\n");
  EXPECT_EQ(cluster.run(2, {"KEYS", "*"}), "*1\r\n$1\r\nk\r\n");
}

// With no majority to ask, the read fails and says so.
TEST(ClusterDatabase, ANodeCatchingUpWithoutAMajorityRefusesARead) {
  Cluster cluster(3);
  ASSERT_TRUE(cluster.converged());
  ASSERT_TRUE(cluster.found(0).committed);
  ASSERT_EQ(cluster.run(0, {"SET", "k", "v"}), "+OK\r\n");
  cluster.restart(1);
  cluster.restart(2);
  ASSERT_TRUE(cluster.converged());
  const auto reply = cluster.run(2, {"GET", "k"});
  EXPECT_TRUE(reply.starts_with("-CLUSTERDOWN ")) << reply;
}

// A strict read that finds nothing and may wait does wait, and is woken by the
// write it waits for; its timeout is answered as any other's.
TEST(ClusterDatabase, AStrictBlockingReadWaitsForItsEntry) {
  Cluster cluster(3);
  ASSERT_TRUE(cluster.converged());
  ASSERT_TRUE(cluster.found(0).committed);
  ASSERT_EQ(cluster.run(0, {"XADD", "s", "1-1", "f", "v"}), "$3\r\n1-1\r\n");
  ASSERT_EQ(cluster.run(1, {"CLIENT", "STRICT", "ON"}), "+OK\r\n");
  const std::string first = "*1\r\n*2\r\n$1\r\ns\r\n*1\r\n*2\r\n$3\r\n1-1\r\n*2\r\n$1\r\nf\r\n$1\r\nv\r\n";
  EXPECT_EQ(cluster.run(1, {"XREAD", "BLOCK", "5000", "STREAMS", "s", "0"}), first);
  auto waiting = std::async(std::launch::async, [&cluster] { return cluster.run(1, {"XREAD", "BLOCK", "5000", "STREAMS", "s", "1-1"}); });
  // Answered before there is an entry, it was answered wrongly.
  EXPECT_EQ(waiting.wait_for(500ms), std::future_status::timeout);
  EXPECT_EQ(cluster.run(0, {"XADD", "s", "2-1", "f", "w"}), "$3\r\n2-1\r\n");
  EXPECT_EQ(waiting.get(), "*1\r\n*2\r\n$1\r\ns\r\n*1\r\n*2\r\n$3\r\n2-1\r\n*2\r\n$1\r\nf\r\n$1\r\nw\r\n");
}

TEST(ClusterDatabase, ACatchUpOverManyPagesGathersEveryName) {
  // Three names a page: each shard's names come in several pages, each
  // resumed after the last name given.
  Cluster cluster(3, 3);
  ASSERT_TRUE(cluster.converged());
  ASSERT_TRUE(cluster.found(0).committed);
  constexpr int keys = 60;
  for (int i = 0; i < keys; ++i) ASSERT_EQ(cluster.run(i % 2, {"SET", "key:" + std::to_string(i), std::to_string(i)}), "+OK\r\n");
  cluster.restart(2);
  ASSERT_TRUE(cluster.converged());
  auto caught = std::make_shared<std::promise<void>>();
  cluster.agreements[2]->recover([caught] { caught->set_value(); });
  ASSERT_EQ(caught->get_future().wait_for(30s), std::future_status::ready);
  for (int i = 0; i < keys; ++i)
    EXPECT_EQ(cluster.run(2, {"GET", "key:" + std::to_string(i)}), "$" + std::to_string(std::to_string(i).size()) + "\r\n" + std::to_string(i) + "\r\n") << i;
}

// A shard's names are caught up at most fill_batch at a time, so no one read
// is as large as the shard.
TEST(ClusterDatabase, ACatchUpReadsAShardInBatches) {
  Cluster cluster(3);
  ASSERT_TRUE(cluster.converged());
  ASSERT_TRUE(cluster.found(0).committed);
  std::vector<std::string> keys;
  for (size_t i = 0; keys.size() < fill_batch + 44; ++i) {
    auto key = "batch:" + std::to_string(i);
    if (shard_of(key, shards) == 0) keys.push_back(std::move(key));
  }
  for (const auto& key : keys) ASSERT_EQ(cluster.run(0, {"SET", key, "v"}), "+OK\r\n");
  cluster.restart(2);
  ASSERT_TRUE(cluster.converged());
  auto caught = std::make_shared<std::promise<void>>();
  cluster.agreements[2]->recover([caught] { caught->set_value(); });
  ASSERT_EQ(caught->get_future().wait_for(30s), std::future_status::ready);
  EXPECT_GT(cluster.stores[2]->most_kept.load(), 1u);
  EXPECT_LE(cluster.stores[2]->most_kept.load(), fill_batch);
  EXPECT_EQ(cluster.run(2, {"DBSIZE"}), ":" + std::to_string(keys.size()) + "\r\n");
}

TEST(ClusterDatabase, AnExpiryIsHeardOnceWhereverItIsFound) {
  Cluster cluster(3);
  ASSERT_TRUE(cluster.converged());
  ASSERT_TRUE(cluster.found(0).committed);
  auto heard = std::make_shared<Heard>();
  size_t count = 0;
  cluster.databases[2]->pubsub().subscribe(
      command::PubSub::Kind::channel, 9002, "__keyspace@0__:brief",
      [heard](std::string bytes) {
        std::lock_guard guard(heard->mutex);
        heard->pushes.push_back(std::move(bytes));
      },
      resp::Protocol::resp2, "subscribe", count);
  EXPECT_EQ(cluster.run(0, {"SET", "brief", "v", "PX", "100"}), "+OK\r\n");
  ASSERT_TRUE(cluster.eventually(2, {"EXISTS", "brief"}, ":1\r\n"));
  std::this_thread::sleep_for(300ms);
  // Every node finds it expired in its own view; each tells its own
  // subscribers, and none carries it to the others.
  for (size_t at = 0; at < 3; ++at) EXPECT_EQ(cluster.run(at, {"GET", "brief"}), "$-1\r\n");
  std::this_thread::sleep_for(300ms);
  std::lock_guard guard(heard->mutex);
  size_t expiries = 0;
  for (const auto& push : heard->pushes)
    if (push.find("expired") != std::string::npos) ++expiries;
  EXPECT_EQ(expiries, 1u);
}

// A strict read asks a majority, whichever node took the write.
TEST(ClusterDatabase, AStrictReadOnAnyNodeSeesTheCommit) {
  Cluster cluster(3);
  ASSERT_TRUE(cluster.converged());
  ASSERT_TRUE(cluster.found(0).committed);
  EXPECT_EQ(cluster.run(0, {"SET", "k", "v"}), "+OK\r\n");
  EXPECT_EQ(cluster.run(1, {"CLIENT", "STRICT", "ON"}), "+OK\r\n");
  EXPECT_EQ(cluster.run(1, {"GET", "k"}), "$1\r\nv\r\n");
  EXPECT_EQ(cluster.run(1, {"GET", "never"}), "$-1\r\n");
}

// A register that does not hold a record is neither read nor written over,
// and the client is told why.
TEST(ClusterDatabase, ARegisterThatHoldsNoRecordIsRefused) {
  Cluster cluster(3);
  ASSERT_TRUE(cluster.converged());
  ASSERT_TRUE(cluster.found(0).committed);
  ASSERT_TRUE(cluster.put_raw(0, "bad", {'n', 'o', 't'}).committed);
  EXPECT_EQ(cluster.run(1, {"CLIENT", "STRICT", "ON"}), "+OK\r\n");
  EXPECT_EQ(cluster.run(1, {"GET", "bad"}), "-CLUSTERDOWN the key's stored record cannot be read\r\n");
  EXPECT_EQ(cluster.run(0, {"SET", "bad", "x"}), "-CLUSTERDOWN the key's stored record cannot be read\r\n");
  const auto still = cluster.read(2, "bad");
  ASSERT_TRUE(still.committed) << still.why;
  EXPECT_EQ(still.values.at(0), (agree::Bytes{'n', 'o', 't'}));
}

dannan::net::Bytes notice(size_t version_bytes, std::optional<agree::Bytes> carried, uint8_t version = 0) {
  dannan::net::Writer out;
  out.u16(0);
  out.bytes(agree::Bytes{'k'});
  out.bytes(agree::Bytes(version_bytes, version));
  out.u8(carried ? 1 : 0);
  if (carried) out.bytes(*carried);
  return out.take();
}

std::string refusal(const dannan::net::CallOutcome& outcome) {
  if (!outcome.reply) return "<no reply: " + outcome.failure + ">";
  const auto refused = dannan::net::refusal_of(*outcome.reply);
  if (!refused) return "";
  return std::to_string(refused->status) + " " + refused->code + " " + refused->message;
}

// The notice and the catch-up's request are untrusted bytes: what cannot be
// read is refused, and nothing of it is kept.
TEST(ClusterDatabase, NoticesAndNameRequestsThatCannotBeReadAreRefused) {
  Cluster cluster(2);
  ASSERT_TRUE(cluster.converged());
  ASSERT_TRUE(cluster.found(0).committed);
  EXPECT_EQ(refusal(cluster.ask(0, 1, commit_notice, {1, 2})), "400 bad_notice the notice cannot be read");
  EXPECT_EQ(refusal(cluster.ask(0, 1, commit_notice, notice(3, std::nullopt))), "400 bad_notice a version is 40 bytes");
  EXPECT_EQ(refusal(cluster.ask(0, 1, commit_notice, notice(40, agree::Bytes{'z', 'z'}))), "400 bad_notice the record cannot be read");
  // A notice that carries no record is taken: the key is read strictly, and
  // holds nothing.
  EXPECT_EQ(refusal(cluster.ask(0, 1, commit_notice, notice(40, std::nullopt))), "");
  EXPECT_EQ(cluster.run(1, {"EXISTS", "k"}), ":0\r\n");
  EXPECT_EQ(refusal(cluster.ask(0, 1, shard_names, {1, 2})), "400 bad_request the request cannot be read");
}

// A notice carrying a transaction's intent, readable here or not, leaves the
// key's view as it was and the key is read strictly, until a notice of a
// value newer than the intent (the transactions addendum, section 6).
TEST(ClusterDatabase, ANoticeOfAnIntentKeepsTheViewAndReadsTheKeyStrictly) {
  Cluster cluster(2);
  ASSERT_TRUE(cluster.converged());
  ASSERT_TRUE(cluster.found(0).committed);
  ASSERT_EQ(cluster.run(0, {"SET", "k", "v"}), "+OK\r\n");
  ASSERT_TRUE(cluster.eventually(1, {"GET", "k"}, "$1\r\nv\r\n"));
  const auto dumped = cluster.run(0, {"DUMP", "k"});
  const auto body = dumped.find("\r\n");
  ASSERT_NE(body, std::string::npos);
  Record resolved;
  resolved.payload = dumped.substr(body + 2, dumped.size() - body - 4);
  EXPECT_TRUE(cluster.agreements[1]->key_settled("k"));
  EXPECT_EQ(refusal(cluster.ask(0, 1, commit_notice, notice(40, agree::encode_intent(agree::Intent{}), 0x50))), "");
  EXPECT_FALSE(cluster.agreements[1]->key_settled("k"));
  EXPECT_EQ(refusal(cluster.ask(0, 1, commit_notice, notice(40, agree::Bytes{0xFF, 'D', 'N', 'T', 'I', 9}, 0x60))), "");
  EXPECT_FALSE(cluster.agreements[1]->key_settled("k"));
  EXPECT_EQ(cluster.run(1, {"DBSIZE"}), ":1\r\n");
  // A value older than the newest intent does not settle the key.
  EXPECT_EQ(refusal(cluster.ask(0, 1, commit_notice, notice(40, encode(resolved), 0x55))), "");
  EXPECT_FALSE(cluster.agreements[1]->key_settled("k"));
  EXPECT_EQ(refusal(cluster.ask(0, 1, commit_notice, notice(40, encode(resolved), 0x70))), "");
  EXPECT_TRUE(cluster.agreements[1]->key_settled("k"));
}

// A commit whose record is too large for its notice still reaches every
// node's plain reads: a replica told of a newer commit than its view holds
// does not keep serving the older value (ruling 32; Valkey's replicas
// converge). The M4 run left two of three healthy nodes 799 writes behind for
// good when a counter's applied operations took its record past the limit.
TEST(ClusterDatabase, ARecordTooLargeForItsNoticeIsStillReadOnEveryNode) {
  Cluster cluster(3);
  ASSERT_TRUE(cluster.converged());
  ASSERT_TRUE(cluster.found(0).committed);
  ASSERT_EQ(cluster.run(0, {"SET", "k", "v"}), "+OK\r\n");
  ASSERT_TRUE(cluster.eventually(1, {"GET", "k"}, "$1\r\nv\r\n"));
  ASSERT_TRUE(cluster.eventually(2, {"GET", "k"}, "$1\r\nv\r\n"));
  // Bytes DUMP's compression cannot shrink below the limit.
  std::string big(notice_record_limit + 1024, '\0');
  uint32_t state = 12345;
  for (auto& byte : big) {
    state = state * 1103515245u + 12345u;
    byte = static_cast<char>(state >> 24);
  }
  ASSERT_EQ(cluster.run(0, {"SET", "k", big}), "+OK\r\n");
  const std::string length = ":" + std::to_string(big.size()) + "\r\n";
  EXPECT_TRUE(cluster.eventually(1, {"STRLEN", "k"}, length));
  EXPECT_TRUE(cluster.eventually(2, {"STRLEN", "k"}, length));
}

// A change of several keys waits for Dannan's atomic commit across replica
// sets: refused, posted rather than called inline.
TEST(ClusterDatabase, AChangeOfSeveralKeysIsRefusedUntilItCanBeAtomic) {
  Cluster cluster(1);
  EXPECT_FALSE(cluster.agreements[0]->several_keys());
  auto done = std::make_shared<std::promise<command::Agreements::KeysOutcome>>();
  auto got = done->get_future();
  cluster.agreements[0]->change_keys(
      {{0, "a"}, {0, "b"}}, [](const std::vector<Record>&) { return command::Agreements::ChangedKeys{}; },
      [done](command::Agreements::KeysOutcome outcome) { done->set_value(std::move(outcome)); });
  ASSERT_EQ(got.wait_for(5s), std::future_status::ready);
  const auto outcome = got.get();
  EXPECT_FALSE(outcome.committed);
  EXPECT_FALSE(outcome.unknown);
  EXPECT_NE(outcome.why.find("atomic commit"), std::string::npos) << outcome.why;
}

}  // namespace
}  // namespace mimir::cluster
