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
//     (and "admin_port":A with an admin API)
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
// Every setting is also a key in a YAML file (--config PATH, $MIMIR_CONFIG, or
// /usr/local/etc/mimir/config.yaml when it exists), in secrets.yaml beside
// it, or a MIMIR_* variable, the flags winning: `--port 6379` is
// `listen: {port: 6379}` and MIMIR_PORT.
//
// Users are `acl: {users: [...]}`, each a line of a Valkey ACL file, best kept
// in secrets.yaml (`user alice on >secret ~app:* +@read`); AUTH is taken only
// over TLS unless `auth: {plaintext: true}` (ruling 28).
//
// TLS is post-quantum alone, X25519MLKEM768 and ML-DSA-65, unless a named
// relaxation is allowed (mimir-node(1)): `tls: {relaxations: {mimir: {resp:
// {classical_groups: {refuse: false}}}}}`, and likewise classical_certificate
// and classical_client. RSA is never taken.
//
// The admin API (HTTPS and JSON) is served only with `admin: {listen: {port:
// N}}`, on 127.0.0.1 unless admin.listen.address says otherwise, by the same
// rule: X25519MLKEM768 alone, over TLS 1.3 (mimir/admin/settings.h).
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

#include "dannan/admin/tokens.h"
#include "dannan/agree/memory_store.h"
#include "dannan/agree/registers.h"
#include "dannan/config/config.h"
#include "dannan/config/environment.h"
#include "dannan/config/node_settings.h"
#include "dannan/contract/time_source.h"
#include "dannan/crypto/algorithm.h"
#include "dannan/crypto/openssl/adapters.h"
#include "dannan/crypto/openssl/standard.h"
#include "dannan/crypto/relaxation.h"
#include "dannan/crypto/suite.h"
#include "dannan/identity/cluster_key.h"
#include "dannan/identity/crypto.h"
#include "dannan/identity/durable_file.h"
#include "dannan/identity/node_identity.h"
#include "dannan/listen/certificates.h"
#include "dannan/listen/listener.h"
#include "dannan/node.h"
#include "dannan/ports.h"
#include "dannan/status/log.h"
#include "dannan/storage/file_system.h"
#include "mimir/admin/listener.h"
#include "mimir/admin/screens.h"
#include "mimir/admin/settings.h"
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

// What the TLS port takes that is not post-quantum, each refused until its
// setting, tls.relaxations.<name>.refuse, is false (the maintainer,
// 2026-12-13). The settings are spelt as Dannan's later helper spells them,
// and have no flag: one could only repeat the default.
struct ClassicalUse {
  const char* name;
  const char* allows;
  const char* variable;
};
inline constexpr ClassicalUse classical_groups{"mimir.resp.classical_groups", "key exchange with a client that has no ML-KEM",
                                               "MIMIR_TLS_RELAXATIONS_MIMIR_RESP_CLASSICAL_GROUPS_REFUSE"};
inline constexpr ClassicalUse classical_certificate{"mimir.resp.classical_certificate", "the operator's own ECDSA or Ed25519 certificate",
                                                    "MIMIR_TLS_RELAXATIONS_MIMIR_RESP_CLASSICAL_CERTIFICATE_REFUSE"};
inline constexpr ClassicalUse classical_client{"mimir.resp.classical_client", "a client's ECDSA or Ed25519 certificate",
                                               "MIMIR_TLS_RELAXATIONS_MIMIR_RESP_CLASSICAL_CLIENT_REFUSE"};

// The admin API's one relaxation, declared with its settings (mimir/admin/settings.h).
inline constexpr ClassicalUse admin_certificate{mimir::admin::classical_certificate, "the admin API's own ECDSA or Ed25519 certificate", ""};

// The pair the package makes for the admin API at install.
const dannan::listen::CertificatePaths packaged_admin_pair{"/etc/mimir/admin.pem", "/etc/mimir/admin.key", {}};

std::string setting_of(const ClassicalUse& use) { return "tls.relaxations." + std::string(use.name) + ".refuse"; }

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
      Setting{"init_state", Setting::Kind::toggle, "--init-state", "", "make cluster.state and the node's id, print the id, and exit"},
      Setting{"version", Setting::Kind::toggle, "--version", "", "print the version and exit"},
  };
  for (const auto& use : {classical_groups, classical_certificate, classical_client})
    r.settings.push_back(Setting{setting_of(use), Setting::Kind::toggle, "", use.variable, "whether to refuse " + std::string(use.allows)});
  // Every node setting under cluster.* is Dannan's, its keys, flags and
  // variables (stack rule 3; the maintainer, 2026-12-23).
  dannan::config::add_node_settings(r, "MIMIR");
  mimir::admin::add_settings(r, "MIMIR");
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

// What a classical certificate signs with, beside the Suite's own.
inline constexpr const char* classical_signatures = ":ECDSA+SHA256:ECDSA+SHA384:ECDSA+SHA512:ed25519";

// The one TLS policy of what clients reach: the Suite's algorithms, and the
// classical ones beside them only where the settings allow, the hybrid still
// preferred. TLS 1.2 has no ML-KEM, so it comes with the classical groups.
dannan::listen::TlsPolicy tls_policy(const dannan::config::Settings& settings, const dannan::crypto::TlsAlgorithms& algorithms,
                                     const dannan::status::ScopedLogger& logger) {
  const auto relaxation = [&settings](const ClassicalUse& use) {
    return dannan::crypto::Relaxation{use.name, use.allows, settings.toggle(setting_of(use)).value_or(true)};
  };
  dannan::listen::TlsPolicy policy;
  auto& classical = policy.tuning.classical;
  classical.logger = logger;
  classical.groups = relaxation(classical_groups);
  classical.certificate = relaxation(classical_certificate);
  classical.peer = relaxation(classical_client);
  policy.tuning.groups = algorithms.groups;
  policy.tuning.signature_algorithms = algorithms.signature_algorithms;
  policy.minimum = dannan::listen::TlsVersion::tls13;
  if (!classical.groups->refuse) {
    // OpenSSL's tuples: a client that can do the hybrid is asked for it, even
    // when its first key share is a classical one.
    policy.tuning.groups += "/X25519:P-256";
    policy.minimum = dannan::listen::TlsVersion::tls12;
  }
  if (!classical.certificate->refuse || !classical.peer->refuse) policy.tuning.signature_algorithms += classical_signatures;
  return policy;
}

// The admin API's: the Suite's groups alone, whatever the RESP port allows,
// and a classical certificate only as its settings say.
dannan::listen::TlsPolicy admin_tls_policy(const mimir::admin::Settings& settings, const dannan::crypto::TlsAlgorithms& algorithms,
                                           const dannan::status::ScopedLogger& logger) {
  dannan::listen::TlsPolicy policy;
  policy.minimum = dannan::listen::TlsVersion::tls13;
  policy.alpn = {"http/1.1"};
  policy.tuning.groups = algorithms.groups;
  policy.tuning.signature_algorithms = algorithms.signature_algorithms;
  if (!settings.refuse_classical_certificate) policy.tuning.signature_algorithms += classical_signatures;
  policy.tuning.classical.logger = logger;
  policy.tuning.classical.certificate = dannan::crypto::Relaxation{admin_certificate.name, admin_certificate.allows, settings.refuse_classical_certificate};
  return policy;
}

// The admin API's tokens as the settings gave them at start.
class ConfiguredTokens final : public dannan::admin::TokenStore {
 public:
  explicit ConfiguredTokens(std::vector<dannan::admin::Token> tokens) : _tokens(std::move(tokens)) {}
  std::vector<dannan::admin::Token> tokens() override { return _tokens; }

 private:
  const std::vector<dannan::admin::Token> _tokens;
};

// Called where a listener's TLS was refused: Dannan's words name the
// relaxation, and the operator is told the setting that allows it. Anything
// else goes on as it was.
[[noreturn]] void rethrow_tls(const std::exception& error) {
  const std::string what = error.what();
  for (const auto& use : {classical_groups, classical_certificate, classical_client, admin_certificate})
    if (what.find("is refused by " + std::string(use.name)) != std::string::npos)
      throw dannan::config::ConfigError(what + "; set " + setting_of(use) + " to false to allow " + use.allows);
  throw;
}

// Beside the node id of a state made by --init-state and never started: the
// node is new, and votes at once, on its first start alone.
inline constexpr const char* never_started = "never-started";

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
    if (settings.toggle("init_state").value_or(false)) {
      const auto named = settings.path_of("cluster.state");
      if (!named) throw dannan::config::ConfigError("--init-state needs cluster.state");
      const std::filesystem::path state = *named;
      if (std::filesystem::exists(state / "node-id")) throw dannan::config::ConfigError("cluster.state already holds a node id: " + state.string());
      // The id first: a crash between the two leaves a node that counts as
      // restarted, which catches up before it votes, never the reverse.
      const auto id = dannan::identity::load_or_create_node_id(state, files, suite.entropy);
      dannan::identity::durable_replace_file(state / never_started, "", files);
      std::cout << "{\"event\":\"initialised\",\"id\":\"" << dannan::identity::to_string(id) << "\"}" << std::endl;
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
    const auto admin_settings = mimir::admin::read_settings(settings, packaged_admin_pair);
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
    const dannan::crypto::openssl::EvpHash hash(dannan::crypto::algorithm::sha384);
    auto node_config = dannan::config::node_config(settings, environment, [&](const std::filesystem::path& path) {
      return dannan::identity::load_cluster_key(files, path, hash, cluster_kdf(), dannan::identity::cluster_key_v2);
    });
    if (!settings.find("cluster.listen.port")) node_config.port = 16379;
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
    // One rule for every node, a cluster of one included (the maintainer, 2026-11-20: no
    // special case for a single node): a node whose state is not new restarted
    // without its acceptor state, and does not vote until it has caught up.
    if (!fresh) logger.info("this node restarted without its acceptor state: it catches up before it votes");

    signal(SIGPIPE, SIG_IGN);
    asio::io_context io;
    IoThreads threads(io, 2);
    // Destroyed before the io threads end: a node destroyed after its io
    // stopped never returns.
    const dannan::Ports ports{steady, wall, environment, files, *sink, suite};
    std::optional<dannan::Node> node;
    node.emplace(io, ports, node_config);
    mimir::cluster::Agreements::register_types(node->context());
    node->start();
    for (const auto& revocation : revocations) node->context().identity().revoke(revocation);
    // The acceptors' store, held in memory until 0.3.0's DurableStore; the
    // space serves whichever store it is given.
    auto store = std::make_shared<dannan::agree::MemoryStore>(node->context().time().executor(), fresh);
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
    database_settings.time = &steady;
    database_settings.entropy = &suite.entropy;
    std::unique_ptr<mimir::command::Database> made;
    try {
      made = std::make_unique<mimir::command::Database>(wall, database_settings);
    } catch (const std::invalid_argument& e) {
      throw dannan::config::ConfigError(e.what());
    }
    mimir::command::Database& database = *made;
    // A member that restarted without its acceptor state catches up before
    // it votes (the restart rule); its view fills as it does.
    if (!space->store().ready()) {
      logger.info("waiting " + std::to_string(std::chrono::duration_cast<std::chrono::seconds>(mimir::cluster::recovery_wait).count()) +
                  " seconds for every write under way at the restart to end, then asking the other nodes for every key they hold");
      agreements->recover([&logger] {
        say("{\"event\":\"caught_up\"}");
        logger.info("caught up with the cluster: this node's acceptors vote again");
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
      config.tls = tls_policy(settings, suite.tls, logger.child("tls"));
      if (!paths.client_ca.empty()) config.tls.client_certificates = dannan::listen::ClientCertificates::required;
      try {
        tls = std::make_unique<dannan::listen::StreamListener>(io, config, &steady);
        tls->start(io.get_executor(), accepted);
      } catch (const std::exception& e) {
        rethrow_tls(e);
      }
    }
    // The admin API, its listener outliving the server that starts it.
    std::optional<ConfiguredTokens> admin_tokens;
    const dannan::crypto::openssl::EvpHash token_hash(dannan::crypto::algorithm::sha3_256);
    std::optional<dannan::admin::TokenVerifier> admin_verifier;
    dannan::storage::PosixFileSystem admin_files;
    std::optional<mimir::admin::Screens> admin_screens;
    std::unique_ptr<dannan::listen::StreamListener> admin_listener;
    std::unique_ptr<mimir::admin::Listener> admin;
    if (admin_settings) {
      const auto admin_logger = logger.child("admin");
      if (!admin_settings->step_up())
        admin_logger.warn("admin.step_up.acr is empty: a route that would ask for a recent sign-on takes any credential with its scope");
      admin_tokens.emplace(admin_settings->tokens);
      try {
        admin_verifier.emplace(*admin_tokens, token_hash);
      } catch (const std::invalid_argument& e) {
        throw dannan::config::ConfigError("admin.tokens: " + std::string(e.what()));
      }
      try {
        admin_screens = mimir::admin::read_screens(admin_settings->plugin, admin_files);
      } catch (const std::runtime_error& e) {
        throw dannan::config::ConfigError("the admin screens cannot be used (admin.plugin): " + std::string(e.what()));
      }
      if (!admin_screens) {
        const std::string none = admin_settings->plugin.string() + " holds no tir-admin.json";
        if (admin_settings->plugin_named) throw dannan::config::ConfigError("admin.plugin: " + none);
        admin_logger.info("no admin screens, the API alone: " + none);
      }
      dannan::listen::ListenerConfig config;
      config.name = "admin";
      config.host = admin_settings->address;
      config.port = admin_settings->port;
      try {
        config.certificates = std::make_shared<dannan::listen::Certificates>(admin_settings->certificates);
      } catch (const std::runtime_error& e) {
        throw dannan::config::ConfigError("the admin API's certificate cannot be used: " + std::string(e.what()) +
                                          "; set admin.tls.certificate and admin.tls.key, or leave admin.listen.port out");
      }
      config.tls = admin_tls_policy(*admin_settings, suite.tls, admin_logger);
      admin = std::make_unique<mimir::admin::Listener>(
          *admin_settings,
          mimir::admin::Sources{io.get_executor(), steady, wall, *admin_verifier, database, node->context().nodes(), node->context().hlc(),
                                [&node] { return node->votes(); }, node_config.clock_offset_bound, [&space] { return space->store().ready(); }, admin_logger,
                                admin_screens ? &*admin_screens : nullptr},
          dannan::identity::to_string(self), std::string(mimir::version));
      try {
        admin_listener = std::make_unique<dannan::listen::StreamListener>(io, config, &steady);
        admin->serve(*admin_listener);
      } catch (const std::exception& e) {
        rethrow_tls(e);
      }
    }
    // Where clients may reach this node, for every node's MIMIR NODES: the
    // listening host, unless it is a wildcard, then the cluster's advertised
    // host, then the address peers dial.
    const bool wildcard = host == "0.0.0.0" || host == "::" || host.empty();
    space->advertise_clients(node_config.node_name, wildcard ? node_config.advertise_host : host, plain.port(), static_cast<uint16_t>(tls ? tls->port() : 0));
    say("{\"event\":\"listening\",\"port\":" + std::to_string(plain.port()) + ",\"tls_port\":" + std::to_string(tls ? tls->port() : 0) + ",\"id\":\"" +
        dannan::identity::to_string(self) + "\",\"cluster_port\":" + std::to_string(node->port()) +
        (admin_listener ? ",\"admin_port\":" + std::to_string(admin_listener->port()) : "") + "}");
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
    std::atomic<bool> admin_done{admin == nullptr};
    std::function<void()> drained = [&] {
      if ((server->counters().open == 0 && admin_done) || ++drain_turns > 200) {
        finished.set_value();
        return;
      }
      drain.expires_after(std::chrono::milliseconds(10));
      drain.async_wait([&](boost::system::error_code) { drained(); });
    };
    std::atomic<bool> stopping{false};
    const auto stop = [&] {
      if (stopping.exchange(true)) return;
      if (admin) admin->stop([&admin_done] { admin_done = true; });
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
    // The admin API first: it reads the database and the node.
    if (admin_listener) admin_listener->stop();
    admin.reset();
    admin_listener.reset();
    // The cluster goes after the clients, while the io still runs: the node
    // stops first, so no write in flight is proposed again; then the database
    // and its agreements, which hold the space by reference, then the space,
    // then the node. A store completion that runs after them reaches nothing
    // of them (Dannan 0.10.0).
    fanout.reset();
    node->stop();
    made.reset();
    database_settings = {};
    agreements.reset();
    space.reset();
    node.reset();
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
