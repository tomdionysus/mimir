//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

// mimir-node: one Mimir node. It serves RESP on its own port (6379 by
// default, and optionally a TLS port), and is a Dannan node holding its share
// of Mimir's agreement space (stage 3; ruling 34: a lone node is a cluster of
// one). It reports what it does as one JSON object per line on stdout:
//
//   {"event":"listening","port":N,"tls_port":T,"id":"...","cluster_port":C}
//   {"event":"founded","committed":true|false}
//   {"event":"stopped"}
//
// It runs for --seconds (0: until SIGTERM or SIGINT).
//
// The cluster: `cluster: {key: FILE, state: DIR, listen: {address: ADDR,
// port: 16379, advertise: HOST}, bootstrap: [HOST:PORT...], genesis:
// [NODE-ID...], shards: 256}`. Every cluster.* setting but genesis and shards
// is Dannan's (dannan/config/node_settings.h), its flags and variables made
// from the key: cluster.listen.port is --cluster-listen-port and
// MIMIR_CLUSTER_LISTEN_PORT. Without a state
// directory the node is a throwaway cluster of one: a fresh key and a
// temporary state directory, its cluster port on loopback, removed at exit.
// Without `genesis`, a node with no bootstrap peers founds the cluster alone.
//
// A cluster of several founders names each in every founder's `genesis`, so
// each founder's id is made first: `mimir-node --cluster-state DIR
// --init-state` makes DIR and the node's id, prints
// {"event":"initialised","id":"..."} and exits. Its state stays new (its
// acceptors vote at once) until its first start, and never again after.
//
// A node that keeps state seals it under its key custody (the maintainer,
// 2026-12-23), which --init-state also makes, from cluster.custody.*: a
// systemd credential, whose new root is then all that stdout carries (for
// `systemd-creds encrypt`; the event goes to stderr), or a passphrase in a
// variable. A state that already has an id (a node from before 0.3.0) gains
// its custody and is not made new. A node with cluster.state and no custody
// does not start.
//
// A node that keeps state keeps what its acceptors voted for in DIR/acceptors
// (Dagda's DurableStore, sealed under the node-local key its custody gives),
// so a write a client was answered for outlives the node's stops and its
// host's power. A throwaway node keeps it in memory.
//
// Every setting is also a key in a YAML file (--config PATH, $MIMIR_CONFIG, or
// /usr/local/etc/mimir/config.yaml when it exists), in secrets.yaml beside
// it, or a MIMIR_* variable, the flags winning: `--port 6379` is
// `listen: {port: 6379}` and MIMIR_PORT.
//
// Users are `acl: {users: [...]}`, each a line of a Valkey ACL file, best kept
// in secrets.yaml (`user alice on >secret ~app:* +@read`); AUTH is taken only
// over TLS unless `auth: {plaintext: true}` (ruling 28).
//
//   mimir-node [--listen ADDR] [--port N] [--databases N] [--tls-port N --tls-certificate PEM --tls-key PEM]
//              [--tls-client-ca PEM] [--auth-plaintext] [--user LINE]... [--seconds N] [--log-level LEVEL]
//              [--log-format text|json]
//   mimir-node --cluster-state DIR --init-state
//   mimir-node --version

#include <signal.h>
#include <stdlib.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <boost/asio/executor_work_guard.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/post.hpp>
#include <boost/asio/signal_set.hpp>
#include <boost/asio/steady_timer.hpp>
#include <boost/asio/thread_pool.hpp>
#include <chrono>
#include <filesystem>
#include <functional>
#include <future>
#include <iostream>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "dagda/agree/durable_store.h"
#include "dagda/domain/domain_id.h"
#include "dagda/domain/storage_key.h"
#include "dannan/agree/memory_store.h"
#include "dannan/agree/registers.h"
#include "dannan/config/config.h"
#include "dannan/config/environment.h"
#include "dannan/config/node_settings.h"
#include "dannan/contract/time_source.h"
#include "dannan/crypto/algorithm.h"
#include "dannan/crypto/openssl/adapters.h"
#include "dannan/crypto/openssl/standard.h"
#include "dannan/identity/clock_ceiling.h"
#include "dannan/identity/cluster_key.h"
#include "dannan/identity/crypto.h"
#include "dannan/identity/durable_file.h"
#include "dannan/identity/key_custody.h"
#include "dannan/identity/node_identity.h"
#include "dannan/identity/sealed_counters.h"
#include "dannan/listen/listener.h"
#include "dannan/node.h"
#include "dannan/ports.h"
#include "dannan/status/log.h"
#include "dannan/storage/file_system.h"
#include "mimir/cluster/agreements.h"
#include "mimir/cluster/fanout.h"
#include "mimir/cluster/register.h"
#include "mimir/cluster/space.h"
#include "mimir/command/database.h"
#include "mimir/server/server.h"
#include "mimir/version.h"

namespace {

namespace asio = boost::asio;
using namespace std::chrono_literals;

// Every cluster setting whose name changed when mimir-node took Dannan's
// (0.3.0), refused naming its replacement: an old configuration must not
// start a node that listens where it was not told to. The old file key
// cluster.listen is a section now, refused by the reader (read_settings()).
struct Retired {
  const char* key;
  const char* name;
  const char* flag;
  const char* variable;
  const char* replacement;
};
inline constexpr std::array<Retired, 4> retired_settings{{
    {"retired.cluster_listen", "cluster.listen", "--cluster-listen", "MIMIR_CLUSTER_LISTEN",
     "cluster.listen.address (--cluster-listen-address, MIMIR_CLUSTER_LISTEN_ADDRESS)"},
    {"cluster.port", "cluster.port", "--cluster-port", "MIMIR_CLUSTER_PORT", "cluster.listen.port (--cluster-listen-port, MIMIR_CLUSTER_LISTEN_PORT)"},
    {"cluster.advertise", "cluster.advertise", "--cluster-advertise", "MIMIR_CLUSTER_ADVERTISE",
     "cluster.listen.advertise (--cluster-listen-advertise, MIMIR_CLUSTER_LISTEN_ADVERTISE)"},
    {"retired.bootstrap", "--bootstrap", "--bootstrap", "", "cluster.bootstrap (--cluster-bootstrap, MIMIR_CLUSTER_BOOTSTRAP)"},
}};

dannan::config::Reader reader(const dannan::config::Environment& environment) {
  using dannan::config::Setting;
  dannan::config::Reader r;
  r.environment = &environment;
  r.config_variable = "MIMIR_CONFIG";
  r.default_path = "/usr/local/etc/mimir/config.yaml";
  r.settings = {
      Setting{"listen.host", Setting::Kind::value, "--listen", "MIMIR_LISTEN", "an address to listen on"},
      Setting{"listen.port", Setting::Kind::value, "--port", "MIMIR_PORT", "a port, 0 to 65535"},
      Setting{"tls.port", Setting::Kind::value, "--tls-port", "MIMIR_TLS_PORT", "a port, 0 to 65535"},
      Setting{"tls.certificate", Setting::Kind::value, "--tls-certificate", "MIMIR_TLS_CERTIFICATE", "a PEM chain's path"},
      Setting{"tls.key", Setting::Kind::value, "--tls-key", "MIMIR_TLS_KEY", "a PEM key's path"},
      Setting{"tls.client_ca", Setting::Kind::value, "--tls-client-ca", "MIMIR_TLS_CLIENT_CA", "a PEM bundle's path"},
      Setting{"databases", Setting::Kind::value, "--databases", "MIMIR_DATABASES", "a count of databases, 1 to 1024"},
      Setting{"auth.plaintext", Setting::Kind::toggle, "--auth-plaintext", "MIMIR_AUTH_PLAINTEXT", "whether AUTH is taken without TLS"},
      Setting{"acl.users", Setting::Kind::list, "--user", "", "lines of a Valkey ACL file: \"user <name> <rules>...\""},
      Setting{"notify.keyspace_events", Setting::Kind::value, "--notify-keyspace-events", "MIMIR_NOTIFY_KEYSPACE_EVENTS",
              "Valkey's notify-keyspace-events letters, as \"Khgx\""},
      // On by default, as Valkey's: a flag could only turn it on, so it has none.
      Setting{"latency.tracking", Setting::Kind::toggle, "", "MIMIR_LATENCY_TRACKING", "whether each command's latency is tracked"},
      Setting{"cluster.genesis", Setting::Kind::list, "--genesis", "", "a founding node's id, 32 hex digits"},
      Setting{"cluster.shards", Setting::Kind::value, "--shards", "MIMIR_SHARDS", "the shard count, 1 to 8192, fixed for the cluster's life"},
      Setting{"seconds", Setting::Kind::value, "--seconds", "", "seconds to run, 0 for ever"},
      Setting{"log.level", Setting::Kind::value, "--log-level", "MIMIR_LOG_LEVEL", "ALL, DEBUG, INFO, WARN or ERROR"},
      Setting{"log.format", Setting::Kind::value, "--log-format", "MIMIR_LOG_FORMAT", "text or json"},
      Setting{"init_state", Setting::Kind::toggle, "--init-state", "", "make cluster.state, the node's id and its key custody, print the id, and exit"},
      Setting{"version", Setting::Kind::toggle, "--version", "", "print the version and exit"},
  };
  // Every node setting under cluster.* is Dannan's, its keys, flags and
  // variables (stack rule 3; the maintainer, 2026-12-23).
  dannan::config::add_node_settings(r, "MIMIR");
  // The names they replaced are declared only to be refused (retired_settings).
  for (const auto& retired : retired_settings) r.settings.push_back(Setting{retired.key, Setting::Kind::value, retired.flag, retired.variable, ""});
  return r;
}

dannan::config::Settings read_settings(const dannan::config::Environment& environment, const std::vector<std::string>& arguments) {
  dannan::config::Settings settings;
  try {
    settings = reader(environment).read(arguments);
  } catch (const dannan::config::ConfigError& e) {
    const std::string what = e.what();
    const std::string scalar = ": cluster.listen must be a map";
    if (what.size() >= scalar.size() && what.compare(what.size() - scalar.size(), scalar.size(), scalar) == 0)
      throw dannan::config::ConfigError(what +
                                        ": cluster.listen as an address is no longer read (0.3.0); use cluster.listen.address, and cluster.listen.port for "
                                        "what was cluster.port");
    throw;
  }
  for (const auto& retired : retired_settings)
    if (const auto* given = settings.find(retired.key))
      throw dannan::config::ConfigError(given->source + ": " + retired.name + " is no longer read (0.3.0 takes Dannan's cluster settings); use " +
                                        retired.replacement);
  return settings;
}

// Beside the node id of a state made by --init-state and never started: the
// node is new, and votes at once, on its first start alone.
inline constexpr const char* never_started = "never-started";

// What a node that keeps state is told when nothing says how its custody opens.
inline constexpr const char* no_custody_source =
    "a node with cluster.state seals what it keeps under its key custody: set cluster.custody.credential (a systemd credential) or "
    "cluster.custody.passphrase_env (a variable holding a passphrase); mimir-node(1), KEY CUSTODY";

std::mutex output;

void say(const std::string& line) {
  std::lock_guard lock(output);
  std::cout << line << std::endl;
}

// The io context's threads: joined when the node is done, or when a start
// fails part way, so none is left running.
class IoThreads {
 public:
  IoThreads(asio::io_context& io, int count) : _io(io), _work(asio::make_work_guard(io)) {
    for (int i = 0; i < count; ++i) _threads.emplace_back([this] { _io.run(); });
  }
  ~IoThreads() { join(); }
  IoThreads(const IoThreads&) = delete;
  IoThreads& operator=(const IoThreads&) = delete;
  void join() {
    _work.reset();
    _io.stop();
    for (auto& thread : _threads)
      if (thread.joinable()) thread.join();
  }

 private:
  asio::io_context& _io;
  asio::executor_work_guard<asio::io_context::executor_type> _work;
  std::vector<std::thread> _threads;
};

// The thread the acceptors' store does its disk work on, which may block.
// Joined, never stopped: what the store queued (a keep's sync above all) is
// done before the node is, whether it stops or its start fails part way.
class DiskThread {
 public:
  DiskThread() : _pool(1) {}
  ~DiskThread() { join(); }
  DiskThread(const DiskThread&) = delete;
  DiskThread& operator=(const DiskThread&) = delete;
  asio::any_io_executor executor() { return _pool.get_executor(); }
  void join() {
    if (_joined) return;
    _joined = true;
    _pool.join();
  }

 private:
  asio::thread_pool _pool;
  bool _joined = false;
};

// A throwaway node's state directory, removed when it goes.
class TemporaryState {
 public:
  TemporaryState() {
    auto pattern = (std::filesystem::temp_directory_path() / "mimir-node-XXXXXX").string();
    if (!mkdtemp(pattern.data())) throw std::runtime_error("cannot make a temporary state directory");
    _path = pattern;
  }
  ~TemporaryState() {
    std::error_code ignored;
    std::filesystem::remove_all(_path, ignored);
  }
  TemporaryState(const TemporaryState&) = delete;
  TemporaryState& operator=(const TemporaryState&) = delete;
  const std::filesystem::path& path() const noexcept { return _path; }

 private:
  std::filesystem::path _path;
};

// The cluster key's derivations: version 2, SHA-384 and HKDF-SHA384, Dannan's suite.
std::shared_ptr<const dannan::crypto::Kdf> cluster_kdf() { return std::make_shared<const dannan::crypto::openssl::EvpHkdf>(dannan::crypto::algorithm::sha384); }

}  // namespace

int main(int argc, char** argv) {
  try {
    // The ports, made once here and handed to everything built below (the
    // composition root): nothing else names a clock, the environment, the
    // disk or a source of randomness.
    const dannan::config::ProcessEnvironment environment;
    const dannan::crypto::openssl::StandardSuite crypto;
    const auto& suite = crypto.suite();
    dannan::storage::PosixFileSystem files;
    const dannan::contract::SteadyTimeSource steady;
    const dannan::contract::SystemWallClock wall;
    const auto settings = read_settings(environment, std::vector<std::string>(argv + 1, argv + argc));
    if (settings.toggle("version").value_or(false)) {
      std::cout << "mimir-node " << mimir::version << std::endl;
      return 0;
    }
    const dannan::crypto::openssl::EvpHash hash(dannan::crypto::algorithm::sha384);
    const auto read_key = [&](const std::filesystem::path& path) {
      return dannan::identity::load_cluster_key(files, path, hash, cluster_kdf(), dannan::identity::cluster_key_v2);
    };
    if (settings.toggle("init_state").value_or(false)) {
      const auto named = settings.path_of("cluster.state");
      if (!named) throw dannan::config::ConfigError("--init-state needs cluster.state");
      const std::filesystem::path state = *named;
      const auto source = dannan::config::node_config(settings, environment, read_key).custody;
      if (!source) throw dannan::config::ConfigError(no_custody_source);
      const bool has_id = std::filesystem::exists(state / "node-id");
      const bool has_custody = has_id && dannan::identity::KeyCustody::exists(files, state);
      if (has_custody) throw dannan::config::ConfigError("cluster.state already holds a node id and its key custody: " + state.string());
      // The id first: a crash between the two leaves a node that counts as
      // restarted, which catches up before it votes, never the reverse. A
      // state that had its id has started before, and is not made new.
      const auto id = dannan::identity::load_or_create_node_id(state, files, suite.entropy);
      if (!has_id) dannan::identity::durable_replace_file(state / never_started, "", files);
      const std::string initialised = "{\"event\":\"initialised\",\"id\":\"" + dannan::identity::to_string(id) + "\"}";
      if (dannan::identity::KeyCustody::exists(files, state)) {
        std::cout << initialised << std::endl;
        return 0;
      }
      // Custody last: a credential's new root exists nowhere but here until
      // it is printed, so nothing that can fail stands between the two but
      // the clock's ceiling.
      auto [custody, root] = dannan::identity::KeyCustody::create_and_open(files, state, *source, suite);
      // Without custody Dannan keeps the clock's ceiling in a file, with it in
      // the sealed counters: a node that gains custody takes its ceiling
      // along, or its clock could issue a stamp it issued before.
      if (const auto ceiling = dannan::identity::read_clock_ceiling(files, state)) {
        dannan::identity::SealedCounters counters(files, state, custody.derive(dannan::identity::counters_label), suite.entropy);
        if (counters.read(dannan::identity::clock_ceiling_label) < *ceiling) counters.advance(dannan::identity::clock_ceiling_label, *ceiling);
      }
      if (root) {
        // The root is all stdout carries, as it is piped to be sealed.
        std::cout << dannan::identity::hex(root->reveal()) << std::endl;
        std::cerr << initialised << std::endl;
      } else {
        std::cout << initialised << std::endl;
      }
      return 0;
    }
    const auto level = dannan::status::parse_log_level(settings.text("log.level").value_or("INFO"));
    const auto format = dannan::status::parse_log_format(settings.text("log.format").value_or("text"));
    auto sink = std::make_shared<dannan::status::AsyncSink>(dannan::status::console_sink(format, level, wall), wall);
    dannan::status::ScopedLogger logger(sink, "mimir");
    for (const auto& warning : settings.warnings) logger.warn(warning);

    const std::string host = settings.text("listen.host").value_or("0.0.0.0");
    const auto port = static_cast<uint16_t>(settings.number("listen.port", 0, 65535).value_or(6379));
    const auto tls_port = settings.number("tls.port", 0, 65535);
    const auto seconds = settings.number("seconds", 0, 1u << 30).value_or(0);

    // The cluster (stage 3). Its shard count is the agreement table's slot
    // count, the same on every node for the cluster's life (ruling 26).
    const auto shards = static_cast<uint32_t>(settings.number("cluster.shards", 1, dannan::agree::max_slots).value_or(256));
    std::vector<dannan::identity::NodeId> genesis;
    for (const auto& text : settings.list("cluster.genesis")) {
      const auto id = dannan::identity::NodeId::parse(text);
      if (!id) throw settings.refuse("cluster.genesis", "a node id, 32 hex digits");
      genesis.push_back(*id);
    }
    const bool stateful = settings.path_of("cluster.state").has_value();
    if (stateful && !settings.find("cluster.key")) throw dannan::config::ConfigError("cluster.state needs cluster.key");
    // Dannan's reading of every cluster.* setting; what none gave keeps
    // NodeConfig's default, except the cluster port, Mimir's 16379.
    auto node_config = dannan::config::node_config(settings, environment, read_key);
    if (!settings.find("cluster.listen.port")) node_config.port = 16379;
    // A node that keeps state has custody, made once by --init-state; one
    // that keeps none has nothing to seal.
    if (stateful) {
      if (!node_config.custody) throw dannan::config::ConfigError(no_custody_source);
      if (!dannan::identity::KeyCustody::exists(files, node_config.state_path))
        throw dannan::config::ConfigError(
            "cluster.state holds no key custody: run mimir-node --init-state once, with this configuration, before the node starts (" +
            node_config.state_path.string() + ")");
    } else if (node_config.custody) {
      throw dannan::config::ConfigError("cluster.custody is the custody of a node that keeps state: it needs cluster.state");
    }
    // Read before the node starts, so a bad file refuses the start.
    const auto revocations = dannan::config::node_revocations(settings);
    std::optional<TemporaryState> temporary;
    if (!stateful) {
      if (!node_config.bootstrap.empty() || !genesis.empty() || settings.find("cluster.key"))
        throw dannan::config::ConfigError("a node that joins or founds a cluster with others needs cluster.state");
      // A throwaway cluster of one: nothing outside this host can reach it.
      temporary.emplace();
      node_config.state_path = temporary->path();
      std::array<uint8_t, 32> master{};
      suite.entropy.fill(master);
      node_config.key = dannan::identity::ClusterKey(dannan::identity::Secret(master), cluster_kdf(), dannan::identity::cluster_key_v2);
      dannan::identity::cleanse(master);
      node_config.listen_host = "127.0.0.1";
      node_config.port = 0;
    }
    // A node whose state is new never voted, so its acceptors may vote at once:
    // one with no id yet, or one made by --init-state and never started.
    const auto unstarted = node_config.state_path / never_started;
    const bool fresh = !std::filesystem::exists(node_config.state_path / "node-id") || std::filesystem::exists(unstarted);
    const auto self = dannan::identity::load_or_create_node_id(node_config.state_path, files, suite.entropy);
    // Spent, durably, before this node can vote: started once, it is never new
    // again.
    if (std::filesystem::exists(unstarted)) {
      if (!files.remove(unstarted)) throw std::runtime_error("cannot remove " + unstarted.string() + ": the node would vote as new at its next start");
      dannan::identity::durable_sync_directory(node_config.state_path, files);
    }
    if (genesis.empty() && node_config.bootstrap.empty()) genesis.push_back(self);
    const bool founder = std::find(genesis.begin(), genesis.end(), self) != genesis.end();
    node_config.version = "mimir-node " + std::string(mimir::version);
    node_config.agreement_slots = shards;
    node_config.agreement_genesis = genesis;

    signal(SIGPIPE, SIG_IGN);
    asio::io_context io;
    IoThreads threads(io, 2);
    // Made before the node, which holds the store, and so joined after both
    // are gone: the files outlive the store's last disk work.
    std::optional<DiskThread> disk;
    if (stateful) disk.emplace();
    // Destroyed before the io threads end: a node destroyed after its io
    // stopped never returns.
    const dannan::Ports ports{steady, wall, environment, files, *sink, suite};
    std::optional<dannan::Node> node;
    node.emplace(io, ports, node_config);
    mimir::cluster::Agreements::register_types(node->context());
    node->start();
    for (const auto& revocation : revocations) node->context().identity().revoke(revocation);
    // The acceptors' store; the space serves whichever it is given. A node
    // that keeps state keeps what it voted for on disk, sealed under its
    // node-local key (the stack's rule 2); a throwaway node has no disk of its
    // own and nothing to come back to.
    std::shared_ptr<dannan::agree::AcceptorStore> store;
    std::shared_ptr<const dagda::agree::DurableStore> kept;
    if (stateful) {
      dagda::agree::DurableStoreOptions store_options;
      store_options.fresh = fresh;
      auto durable = std::make_shared<dagda::agree::DurableStore>(
          dagda::agree::DurableStore::Parts{
              files, node_config.state_path / "acceptors",
              std::make_shared<const dagda::domain::StorageKey>(dagda::domain::StorageKey::require_node_local(node->context().identity())),
              dagda::domain::domain_v1, std::string(mimir::cluster::space), disk->executor(), node->context().time().executor(), logger.child("acceptors"),
              suite},
          dagda::agree::DurableStore::Codec{}, store_options);
      store = durable;
      kept = durable;
    } else {
      store = std::make_shared<dannan::agree::MemoryStore>(node->context().time().executor(), fresh);
    }
    // One rule for every node, a cluster of one included (the maintainer,
    // 2026-11-20: no special case for a single node): a store that is not
    // whole (a node from before 0.3.0, a lost or damaged disk) does not vote
    // until the node has caught up.
    const bool whole = store->ready();
    if (!whole) logger.info("this node restarted without its acceptor state: it catches up before it votes");
    auto space = std::make_unique<mimir::cluster::Space>(node->context(), store);
    if (founder)
      space->found(10s, [](dannan::agree::Outcome outcome) {
        say(std::string("{\"event\":\"founded\",\"committed\":") + (outcome.committed ? "true" : "false") + "}");
      });

    mimir::command::DatabaseSettings database_settings;
    database_settings.databases = static_cast<size_t>(settings.number("databases", 1, 1024).value_or(16));
    database_settings.auth_plaintext = settings.toggle("auth.plaintext").value_or(false);
    database_settings.users = settings.list("acl.users");
    database_settings.notify_keyspace_events = settings.text("notify.keyspace_events").value_or("");
    // Valkey's latency-tracking: on unless the settings turn it off.
    database_settings.latency_tracking = settings.toggle("latency.tracking").value_or(true);
    // SHUTDOWN (ruling 31): the stop is posted, never run on the command's
    // thread under the database's lock.
    std::function<void()> stop_node;
    database_settings.shutdown = [&io, &stop_node] { asio::post(io, [&stop_node] { stop_node(); }); };
    // Every write commits by agreement (ruling 34), a lone node's included,
    // through Mimir's registers, which place names by Mimir's shards and
    // find each shard's set; made before, and so destroyed after, what uses them.
    dannan::agree::Registers registers(node->context().agreement(), std::string(mimir::cluster::space), &steady, {}, mimir::cluster::slot_of_name);
    auto agreements = std::make_shared<mimir::cluster::Agreements>(*space, registers);
    database_settings.agreements = agreements;
    // MIMIR NODES (ruling 40): every node's client address, read from the roster.
    database_settings.nodes = [&space] { return space->client_addresses(); };
    // INFO persistence: what this node's store holds. Moved into the settings,
    // so the store still goes with the database and the node at a stop.
    if (kept)
      database_settings.store = [kept = std::move(kept)] {
        const auto held = kept->figures();
        return mimir::command::StoreFigures{held.names, held.segments, held.file_bytes, held.live_bytes, held.keeps, held.syncs, held.failed};
      };
    database_settings.time = &steady;
    database_settings.entropy = &suite.entropy;
    std::unique_ptr<mimir::command::Database> made;
    try {
      made = std::make_unique<mimir::command::Database>(wall, database_settings);
    } catch (const std::invalid_argument& e) {
      throw dannan::config::ConfigError(e.what());
    }
    mimir::command::Database& database = *made;
    // A node that started before has a view to fill. With its store whole it
    // votes at once and reads every key it or its peers hold at a majority;
    // without, it catches up before it votes (the restart rule), and its view
    // fills as it does.
    if (!fresh) {
      if (whole)
        logger.info("this node kept its acceptor state and votes at once: reading every key at a majority to fill its view");
      else
        logger.info("waiting " + std::to_string(std::chrono::duration_cast<std::chrono::seconds>(mimir::cluster::recovery_wait).count()) +
                    " seconds for every write under way at the restart to end, then asking the other nodes for every key they hold");
      agreements->recover([&logger, whole] {
        say("{\"event\":\"caught_up\"}");
        logger.info(whole ? "this node's view is whole again" : "caught up with the cluster: this node's acceptors vote again");
      });
    }
    // PUBLISH and keyspace notifications reach every node's subscribers.
    auto fanout = std::make_unique<mimir::cluster::Fanout>(node->context(), database.pubsub(), steady);
    auto server = std::make_shared<mimir::server::Server>(io, database, steady, logger.child("server"));
    const auto accepted = [server](std::shared_ptr<dannan::listen::Stream> stream) { server->serve(std::move(stream)); };

    dannan::listen::ListenerConfig plain_config;
    plain_config.name = "resp";
    plain_config.host = host;
    plain_config.port = port;
    dannan::listen::StreamListener plain(io, plain_config, &steady);
    plain.start(io.get_executor(), accepted);

    std::unique_ptr<dannan::listen::StreamListener> tls;
    if (tls_port) {
      dannan::listen::CertificatePaths paths;
      paths.chain = settings.path_of("tls.certificate").value_or("");
      paths.key = settings.path_of("tls.key").value_or("");
      if (paths.chain.empty() || paths.key.empty()) throw dannan::config::ConfigError("tls.port needs tls.certificate and tls.key");
      paths.client_ca = settings.text("tls.client_ca").value_or("");
      dannan::listen::ListenerConfig config;
      config.name = "resp-tls";
      config.host = host;
      config.port = static_cast<uint16_t>(*tls_port);
      config.certificates = std::make_shared<dannan::listen::Certificates>(paths);
      config.tls.minimum = dannan::listen::TlsVersion::tls12;
      if (!paths.client_ca.empty()) config.tls.client_certificates = dannan::listen::ClientCertificates::required;
      tls = std::make_unique<dannan::listen::StreamListener>(io, config, &steady);
      tls->start(io.get_executor(), accepted);
    }
    // Where clients may reach this node, for every node's MIMIR NODES: the
    // listening host, unless it is a wildcard, then the cluster's advertised
    // host, then the address peers dial.
    const bool wildcard = host == "0.0.0.0" || host == "::" || host.empty();
    space->advertise_clients(node_config.node_name, wildcard ? node_config.advertise_host : host, plain.port(), static_cast<uint16_t>(tls ? tls->port() : 0));
    say("{\"event\":\"listening\",\"port\":" + std::to_string(plain.port()) + ",\"tls_port\":" + std::to_string(tls ? tls->port() : 0) + ",\"id\":\"" +
        dannan::identity::to_string(self) + "\",\"cluster_port\":" + std::to_string(node->port()) + "}");
    logger.info("mimir-node " + std::string(mimir::version) + " listening on " + host + ":" + std::to_string(plain.port()));

    // Active expiry, ten times a second as Valkey's default hz, bounded per
    // turn (speculative work: a turn never holds the database for long).
    asio::steady_timer expiry(io);
    std::function<void()> expire_turn = [&] {
      expiry.expires_after(100ms);
      expiry.async_wait([&](boost::system::error_code error) {
        if (error) return;
        database.expire_step(200);
        expire_turn();
      });
    };
    expire_turn();

    // At a stop, every open connection is closed and given two seconds to
    // finish before the executor stops: one left open holds itself forever.
    std::promise<void> finished;
    asio::steady_timer drain(io);
    int drain_turns = 0;
    std::function<void()> drained = [&] {
      if (server->counters().open == 0 || ++drain_turns > 200) {
        finished.set_value();
        return;
      }
      drain.expires_after(std::chrono::milliseconds(10));
      drain.async_wait([&](boost::system::error_code) { drained(); });
    };
    std::atomic<bool> stopping{false};
    const auto stop = [&] {
      if (stopping.exchange(true)) return;
      plain.stop();
      if (tls) tls->stop();
      expiry.cancel();
      server->close_all();
      drained();
    };
    stop_node = [&] {
      logger.info("SHUTDOWN from a client: stopping");
      stop();
    };
    asio::signal_set signals(io, SIGINT, SIGTERM);
    signals.async_wait([&](boost::system::error_code, int) { stop(); });
    asio::steady_timer deadline(io);
    if (seconds > 0) {
      deadline.expires_after(std::chrono::seconds(seconds));
      deadline.async_wait([&](boost::system::error_code error) {
        if (!error) stop();
      });
    }
    finished.get_future().wait();
    // The cluster goes after the clients, while the io still runs: the node
    // stops first, so no write in flight is proposed again; then the database
    // and its agreements, which hold the space by reference, then the space,
    // then the node. A store completion that runs after them reaches nothing
    // of them (Dannan 0.10.0). The store goes with its last holder, the node,
    // and its disk work is done before the node says it stopped.
    fanout.reset();
    node->stop();
    made.reset();
    database_settings = {};
    agreements.reset();
    space.reset();
    store.reset();
    node.reset();
    if (disk) disk->join();
    threads.join();
    say("{\"event\":\"stopped\"}");
    return 0;
  } catch (const dannan::config::ConfigError& e) {
    std::cerr << "mimir-node: " << e.what() << std::endl;
    return 2;
  } catch (const std::exception& e) {
    std::cerr << "mimir-node: " << e.what() << std::endl;
    return 1;
  }
}
