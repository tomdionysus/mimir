//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

// mimir-node's TLS port, by the real binary and openssl's own client (the
// maintainer, 2026-12-13): post-quantum by default, X25519MLKEM768 and
// ML-DSA-65; what is classical is taken only under its named relaxation,
// refused until its setting allows it, and each use is logged WARN.

#include <gtest/gtest.h>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include "dannan/test/fixtures/child_process.h"
#include "dannan/test/fixtures/temp_dir.h"

#ifndef MIMIR_NODE_BINARY
#error "MIMIR_NODE_BINARY must name the mimir-node built beside these tests"
#endif

namespace mimir::test {
namespace {

using namespace std::chrono_literals;

inline constexpr const char* openssl = "/usr/bin/openssl";

std::string text_of(const std::filesystem::path& path) {
  std::ifstream in(path);
  return std::string(std::istreambuf_iterator<char>(in), {});
}

class NodeTls : public ::testing::Test {
 protected:
  struct Pair {
    std::string chain;
    std::string key;
  };

  // A self-signed certificate for 127.0.0.1 and its key, as an operator makes
  // them: "ML-DSA-65", or "EC" for ECDSA over P-256.
  Pair pair(const std::string& name, const std::string& type) {
    Pair out{(_dir.path() / (name + ".pem")).string(), (_dir.path() / (name + ".key")).string()};
    std::vector<std::string> argv{openssl, "req",     "-x509",   "-noenc", "-days",   "1", "-subj", "/CN=" + name, "-addext", "subjectAltName=IP:127.0.0.1",
                                  "-out",  out.chain, "-keyout", out.key,  "-newkey", type};
    if (type == "EC") argv.insert(argv.end(), {"-pkeyopt", "ec_paramgen_curve:P-256"});
    const auto log = _dir.path() / "req.log";
    dannan::test::ChildProcess made(argv, log);
    if (made.wait(std::chrono::steady_clock::now() + 10s) != 0) throw std::runtime_error("openssl req failed: " + text_of(log));
    return out;
  }

  // The relaxations `names` allowed, as a configuration file says it.
  static std::string allowing(const std::vector<std::string>& names) {
    std::string out = "tls:\n  relaxations:\n    mimir:\n      resp:\n";
    for (const auto& name : names) out += "        " + name + ":\n          refuse: false\n";
    return out;
  }

  // Starts a throwaway node with a TLS port: true once it listens.
  bool start(const Pair& own, const std::string& extra = "", const std::vector<std::string>& more = {}) {
    std::ofstream(_dir.path() / "config.yaml") << "log:\n  level: WARN\n" << extra;
    std::vector<std::string> argv{MIMIR_NODE_BINARY,
                                  "--config",
                                  (_dir.path() / "config.yaml").string(),
                                  "--listen",
                                  "127.0.0.1",
                                  "--port",
                                  "0",
                                  "--tls-port",
                                  "0",
                                  "--tls-certificate",
                                  own.chain,
                                  "--tls-key",
                                  own.key};
    argv.insert(argv.end(), more.begin(), more.end());
    _node = std::make_unique<dannan::test::ChildProcess>(argv, node_log());
    const auto deadline = std::chrono::steady_clock::now() + 30s;
    while (const auto line = _node->line(deadline)) {
      const std::string marker = "\"tls_port\":";
      const auto at = line->find(marker);
      if (line->find("\"event\":\"listening\"") == std::string::npos || at == std::string::npos) continue;
      _port = static_cast<uint16_t>(std::stoi(line->substr(at + marker.size())));
      return true;
    }
    return false;
  }

  std::optional<int> exit_code() { return _node->wait(std::chrono::steady_clock::now() + 30s); }

  // Everything the node logged, once it has stopped.
  std::string stop() {
    _node->terminate();
    exit_code();
    return text_of(node_log());
  }
  std::string logged() const { return text_of(node_log()); }

  struct Talked {
    bool answered = false;
    std::string said;  // openssl's account of the connection
  };

  // One PING by openssl's client, trusting `own` alone.
  Talked ping(const Pair& own, const std::vector<std::string>& more) { return ask(own, more, "PING", "+PONG"); }

  // One command by that client, answered once a line ends with `reply`.
  Talked ask(const Pair& own, const std::vector<std::string>& more, const std::string& command, const std::string& reply) {
    std::vector<std::string> argv{openssl,    "s_client",   "-connect", "127.0.0.1:" + std::to_string(_port), "-CAfile", own.chain, "-verify_return_error",
                                  "-ign_eof", "-nocommands"};
    argv.insert(argv.end(), more.begin(), more.end());
    dannan::test::ChildOptions options;
    options.input = command + "\r\n";
    const auto log = _dir.path() / "client.log";
    Talked out;
    dannan::test::ChildProcess client(argv, log, std::move(options));
    const auto deadline = std::chrono::steady_clock::now() + 10s;
    while (const auto line = client.line(deadline)) {
      out.said += *line + "\n";
      // openssl writes what it receives past its own buffered account, so the
      // reply can land in the middle of one of its lines.
      if (!line->ends_with(reply) && !line->ends_with(reply + "\r")) continue;
      out.answered = true;
      break;
    }
    out.said += text_of(log);
    return out;
  }

  std::filesystem::path node_log() const { return _dir.path() / "node.log"; }

  dannan::test::TempDir _dir;
  std::unique_ptr<dannan::test::ChildProcess> _node;
  uint16_t _port = 0;
};

TEST_F(NodeTls, IsPostQuantumByDefault) {
  const auto own = pair("node", "ML-DSA-65");
  ASSERT_TRUE(start(own)) << logged();
  const auto talked = ping(own, {"-groups", "X25519MLKEM768", "-sigalgs", "mldsa65"});
  EXPECT_TRUE(talked.answered) << talked.said << logged();
  EXPECT_NE(talked.said.find("X25519MLKEM768"), std::string::npos) << talked.said;
  EXPECT_EQ(stop().find("mimir.resp.classical"), std::string::npos) << logged();
}

TEST_F(NodeTls, InfoCountsTheNegotiatedGroup) {
  const auto own = pair("node", "ML-DSA-65");
  ASSERT_TRUE(start(own)) << logged();
  const auto talked = ask(own, {"-groups", "X25519MLKEM768"}, "INFO clients", "mimir_tls_groups:X25519MLKEM768=1");
  EXPECT_TRUE(talked.answered) << talked.said << logged();
}

TEST_F(NodeTls, RefusesAClassicalGroupByDefault) {
  const auto own = pair("node", "ML-DSA-65");
  ASSERT_TRUE(start(own)) << logged();
  EXPECT_FALSE(ping(own, {"-groups", "X25519"}).answered);
  EXPECT_FALSE(ping(own, {"-groups", "P-256"}).answered);
  // The refusals were the group's: a post-quantum client is still answered.
  EXPECT_TRUE(ping(own, {"-groups", "X25519MLKEM768"}).answered) << logged();
}

TEST_F(NodeTls, TakesAClassicalGroupWithAWarningWhenAllowed) {
  const auto own = pair("node", "ML-DSA-65");
  ASSERT_TRUE(start(own, allowing({"classical_groups"}))) << logged();
  for (const char* group : {"X25519", "P-256"}) {
    const auto talked = ping(own, {"-groups", group});
    EXPECT_TRUE(talked.answered) << group << talked.said;
  }
  EXPECT_NE(stop().find("mimir.resp.classical_groups"), std::string::npos) << logged();
}

// A client that can do both, and guesses X25519 first, is moved to the hybrid.
TEST_F(NodeTls, PrefersTheHybridWhenClassicalGroupsAreAllowed) {
  const auto own = pair("node", "ML-DSA-65");
  ASSERT_TRUE(start(own, allowing({"classical_groups"}))) << logged();
  const auto talked = ping(own, {"-groups", "X25519:X25519MLKEM768"});
  EXPECT_TRUE(talked.answered) << talked.said;
  EXPECT_NE(talked.said.find("X25519MLKEM768"), std::string::npos) << talked.said;
  EXPECT_EQ(stop().find("mimir.resp.classical_groups"), std::string::npos) << logged();
}

TEST_F(NodeTls, RefusesAClassicalCertificateNamingItsSetting) {
  const auto own = pair("node", "EC");
  EXPECT_FALSE(start(own));
  EXPECT_EQ(exit_code(), 2) << logged();
  EXPECT_NE(logged().find("tls.relaxations.mimir.resp.classical_certificate.refuse"), std::string::npos) << logged();
}

TEST_F(NodeTls, ServesAClassicalCertificateWithAWarningWhenAllowed) {
  const auto own = pair("node", "EC");
  ASSERT_TRUE(start(own, allowing({"classical_certificate"}))) << logged();
  const auto talked = ping(own, {"-groups", "X25519MLKEM768"});
  EXPECT_TRUE(talked.answered) << talked.said << logged();
  EXPECT_NE(stop().find("mimir.resp.classical_certificate"), std::string::npos) << logged();
}

// TLS 1.2 has neither ML-KEM nor ML-DSA: it needs both relaxations.
TEST_F(NodeTls, ServesTls12OnlyWithBothRelaxations) {
  const auto own = pair("node", "EC");
  ASSERT_TRUE(start(own, allowing({"classical_certificate"}))) << logged();
  EXPECT_FALSE(ping(own, {"-tls1_2"}).answered);
  stop();
  ASSERT_TRUE(start(own, allowing({"classical_certificate", "classical_groups"}))) << logged();
  const auto talked = ping(own, {"-tls1_2"});
  EXPECT_TRUE(talked.answered) << talked.said << logged();
}

TEST_F(NodeTls, TakesAClassicalClientCertificateOnlyWhenAllowed) {
  const auto own = pair("node", "ML-DSA-65");
  const auto good = pair("good", "ML-DSA-65");
  const auto classical = pair("classical", "EC");
  const auto bundle = _dir.path() / "clients.pem";
  std::ofstream(bundle) << text_of(good.chain) << text_of(classical.chain);
  const std::vector<std::string> mutual{"--tls-client-ca", bundle.string()};
  const std::vector<std::string> as_good{"-cert", good.chain, "-key", good.key};
  const std::vector<std::string> as_classical{"-cert", classical.chain, "-key", classical.key};

  ASSERT_TRUE(start(own, "", mutual)) << logged();
  const auto taken = ping(own, as_good);
  EXPECT_TRUE(taken.answered) << taken.said << logged();
  EXPECT_FALSE(ping(own, as_classical).answered);
  EXPECT_FALSE(ping(own, {}).answered);
  stop();

  ASSERT_TRUE(start(own, allowing({"classical_client"}), mutual)) << logged();
  const auto relaxed = ping(own, as_classical);
  EXPECT_TRUE(relaxed.answered) << relaxed.said << logged();
  EXPECT_NE(stop().find("mimir.resp.classical_client"), std::string::npos) << logged();
}

}  // namespace
}  // namespace mimir::test
