//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

// mimir-node's admin API, by the real binary and openssl's own client: served
// only when it is given a port, over TLS 1.3 and X25519MLKEM768 alone, each
// route behind its scope.

#include <gtest/gtest.h>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "dannan/admin/tokens.h"
#include "dannan/crypto/algorithm.h"
#include "dannan/crypto/openssl/adapters.h"
#include "dannan/crypto/openssl/standard.h"
#include "dannan/test/fixtures/child_process.h"
#include "dannan/test/fixtures/temp_dir.h"
#include "mimir/test/client/tls_client.h"
#include "mimir/version.h"

#ifndef MIMIR_NODE_BINARY
#error "MIMIR_NODE_BINARY must name the mimir-node built beside these tests"
#endif

namespace mimir::test {
namespace {

using namespace std::chrono_literals;

class NodeAdmin : public ::testing::Test {
 protected:
  // A token with `scopes`; its digest goes into the next start's settings.
  std::string token(const std::string& subject, const std::vector<std::string>& scopes) {
    const dannan::crypto::openssl::StandardSuite crypto;
    const dannan::crypto::openssl::EvpHash hash(dannan::crypto::algorithm::sha3_256);
    const auto made = dannan::admin::make_token(crypto.suite().entropy, hash, subject, std::nullopt, scopes);
    _tokens += "    " + made.line + "\n";
    return made.text;
  }

  // The admin API's settings with `own` as its certificate.
  std::string admin(const Pair& own) const {
    return "admin:\n  listen:\n    port: 0\n  tls:\n    certificate: " + own.chain + "\n    key: " + own.key + "\n" +
           (_tokens.empty() ? "" : "  tokens:\n" + _tokens);
  }
  static std::string allowing_classical() {
    return "tls:\n  relaxations:\n    mimir:\n      admin:\n        classical_certificate:\n          refuse: false\n";
  }

  // Starts a throwaway node: true once it listens and its cluster of one is founded.
  bool start(const std::string& extra) {
    std::ofstream(_dir.path() / "config.yaml") << "log:\n  level: WARN\n" << extra;
    _node = std::make_unique<dannan::test::ChildProcess>(
        std::vector<std::string>{MIMIR_NODE_BINARY, "--config", (_dir.path() / "config.yaml").string(), "--listen", "127.0.0.1", "--port", "0"}, node_log());
    const auto deadline = std::chrono::steady_clock::now() + 30s;
    bool listening = false;
    bool founded = false;
    while (!listening || !founded) {
      const auto line = _node->line(deadline);
      if (!line) return false;
      if (line->find("\"event\":\"founded\",\"committed\":true") != std::string::npos) founded = true;
      if (line->find("\"event\":\"listening\"") == std::string::npos) continue;
      listening = true;
      _said = *line;
      const std::string marker = "\"admin_port\":";
      if (const auto at = line->find(marker); at != std::string::npos) _port = static_cast<uint16_t>(std::stoi(line->substr(at + marker.size())));
    }
    return true;
  }

  std::optional<int> exit_code() { return _node->wait(std::chrono::steady_clock::now() + 30s); }
  std::string stop() {
    _node->terminate();
    exit_code();
    return logged();
  }
  std::string logged() const { return text_of(node_log()); }

  // GET `path`, to the end of the connection: the status line, fields and body
  // among openssl's own account.
  std::string get(const Pair& own, const std::string& path, const std::string& credential = "", const std::vector<std::string>& more = {}) {
    dannan::test::ChildOptions options;
    options.input = "GET " + path + " HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n" +
                    (credential.empty() ? "" : "Authorization: Bearer " + credential + "\r\n") + "\r\n";
    dannan::test::ChildProcess client(tls_client(_port, own, more), _dir.path() / "client.log", std::move(options));
    return client.read_all(std::chrono::steady_clock::now() + 10s);
  }
  static bool has(const std::string& text, const std::string& what) { return text.find(what) != std::string::npos; }

  std::filesystem::path node_log() const { return _dir.path() / "node.log"; }

  dannan::test::TempDir _dir;
  std::string _tokens;
  std::string _said;  // the node's listening line
  std::unique_ptr<dannan::test::ChildProcess> _node;
  uint16_t _port = 0;
};

TEST_F(NodeAdmin, IsServedOnlyWithAPort) {
  ASSERT_TRUE(start("")) << logged();
  EXPECT_FALSE(has(_said, "admin_port")) << _said;
}

TEST_F(NodeAdmin, AnswersHealthAndReadyWithoutACredential) {
  const auto own = self_signed(_dir.path(), "admin", "ML-DSA-65");
  ASSERT_TRUE(start(admin(own))) << logged();
  ASSERT_NE(_port, 0) << _said;
  EXPECT_TRUE(has(get(own, "/health"), "HTTP/1.1 200")) << logged();
  const auto ready = get(own, "/ready");
  EXPECT_TRUE(has(ready, "HTTP/1.1 200") && has(ready, "\"ready\":true")) << ready;
  EXPECT_FALSE(has(stop(), "mimir.admin.classical")) << logged();
}

TEST_F(NodeAdmin, AsksEachRouteForItsScope) {
  const auto own = self_signed(_dir.path(), "admin", "ML-DSA-65");
  const auto reader = token("reader", {"mimir:read"});
  const auto other = token("other", {"mimir:data.read"});
  ASSERT_TRUE(start(admin(own))) << logged();
  EXPECT_TRUE(has(get(own, "/api/v1/info"), "HTTP/1.1 401"));
  EXPECT_TRUE(has(get(own, "/api/v1/info", "not-a-token"), "HTTP/1.1 401"));
  EXPECT_TRUE(has(get(own, "/api/v1/info", other), "HTTP/1.1 403"));
  // Served, and at a scope of its own.
  EXPECT_TRUE(has(get(own, "/api/v1/keys", reader), "HTTP/1.1 403"));
  const auto info = get(own, "/api/v1/info", reader);
  EXPECT_TRUE(has(info, "HTTP/1.1 200") && has(info, "\"mimir_version\":\"" + std::string(mimir::version) + "\"")) << info;
}

TEST_F(NodeAdmin, ListsTheClusterAndTheNode) {
  const auto own = self_signed(_dir.path(), "admin", "ML-DSA-65");
  const auto reader = token("reader", {"mimir:read"});
  ASSERT_TRUE(start(admin(own))) << logged();
  const std::string marker = "\"id\":\"";
  const auto id = _said.substr(_said.find(marker) + marker.size(), 32);
  const auto cluster = get(own, "/api/v1/cluster", reader);
  EXPECT_TRUE(has(cluster, "HTTP/1.1 200") && has(cluster, id) && has(cluster, "\"state\":\"up\"")) << cluster;
  EXPECT_TRUE(has(cluster, "\"version\":\"" + std::string(mimir::version) + "\"")) << cluster;
  const auto node = get(own, "/api/v1/node", reader);
  EXPECT_TRUE(has(node, "HTTP/1.1 200") && has(node, id) && has(node, "\"acceptors\"")) << node;
  const auto members = get(own, "/api/v1/dannan/members", reader);
  EXPECT_TRUE(has(members, "HTTP/1.1 200") && has(members, id)) << members;
}

TEST_F(NodeAdmin, RefusesAClassicalGroupAndTls12) {
  const auto own = self_signed(_dir.path(), "admin", "ML-DSA-65");
  ASSERT_TRUE(start(admin(own))) << logged();
  EXPECT_FALSE(has(get(own, "/health", "", {"-groups", "X25519"}), "HTTP/1.1"));
  EXPECT_FALSE(has(get(own, "/health", "", {"-tls1_2"}), "HTTP/1.1"));
  // The refusals were theirs: a post-quantum client is still answered.
  EXPECT_TRUE(has(get(own, "/health", "", {"-groups", "X25519MLKEM768", "-alpn", "http/1.1"}), "ALPN protocol: http/1.1"));
}

TEST_F(NodeAdmin, RefusesAClassicalCertificateNamingItsSetting) {
  const auto own = self_signed(_dir.path(), "admin", "EC");
  EXPECT_FALSE(start(admin(own)));
  EXPECT_EQ(exit_code(), 2) << logged();
  EXPECT_TRUE(has(logged(), "tls.relaxations.mimir.admin.classical_certificate.refuse")) << logged();
}

TEST_F(NodeAdmin, ServesAClassicalCertificateWithAWarningWhenAllowed) {
  const auto own = self_signed(_dir.path(), "admin", "EC");
  ASSERT_TRUE(start(admin(own) + allowing_classical())) << logged();
  EXPECT_TRUE(has(get(own, "/health"), "HTTP/1.1 200")) << logged();
  EXPECT_TRUE(has(stop(), "mimir.admin.classical_certificate")) << logged();
}

TEST_F(NodeAdmin, NamesTheSettingsWhenItsCertificateCannotBeRead) {
  EXPECT_FALSE(start(admin({(_dir.path() / "none.pem").string(), (_dir.path() / "none.key").string()})));
  EXPECT_EQ(exit_code(), 2) << logged();
  EXPECT_TRUE(has(logged(), "none.pem") && has(logged(), "admin.tls.certificate")) << logged();
}

TEST_F(NodeAdmin, ServesTheScreensItsDirectoryHolds) {
  const auto own = self_signed(_dir.path(), "admin", "ML-DSA-65");
  const auto screens = _dir.path() / "screens";
  std::filesystem::create_directory(screens);
  std::ofstream(screens / "tir-admin.json") << R"({"contract":1,"version":"0.0.1","entry":"/admin/plugin-Ab12.js"})";
  std::ofstream(screens / "plugin-Ab12.js") << "export default 'the module';";
  ASSERT_TRUE(start(admin(own) + "  plugin: " + screens.string() + "\n")) << logged();
  // Both open: the console asks before anyone has signed on.
  const auto manifest = get(own, "/.well-known/tir-admin.json");
  EXPECT_TRUE(has(manifest, "HTTP/1.1 200") && has(manifest, R"("entry":"/admin/plugin-Ab12.js")")) << manifest;
  const auto module = get(own, "/admin/plugin-Ab12.js");
  EXPECT_TRUE(has(module, "HTTP/1.1 200") && has(module, "export default 'the module';") && has(module, "immutable")) << module;
  EXPECT_TRUE(has(get(own, "/admin/none.js"), "HTTP/1.1 404"));
}

TEST_F(NodeAdmin, RefusesANamedScreensDirectoryThatHoldsNone) {
  const auto own = self_signed(_dir.path(), "admin", "ML-DSA-65");
  EXPECT_FALSE(start(admin(own) + "  plugin: " + (_dir.path() / "none").string() + "\n"));
  EXPECT_EQ(exit_code(), 2) << logged();
  EXPECT_TRUE(has(logged(), "admin.plugin") && has(logged(), "tir-admin.json")) << logged();
}

TEST_F(NodeAdmin, StopsWithAConnectionOpen) {
  const auto own = self_signed(_dir.path(), "admin", "ML-DSA-65");
  ASSERT_TRUE(start(admin(own))) << logged();
  // A request answered, and the connection kept open for the next.
  dannan::test::ChildOptions options;
  options.input = "GET /health HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n";
  dannan::test::ChildProcess client(tls_client(_port, own, {}), _dir.path() / "client.log", std::move(options));
  const auto deadline = std::chrono::steady_clock::now() + 10s;
  bool answered = false;
  while (const auto line = client.line(deadline))
    if (has(*line, "HTTP/1.1 200")) {
      answered = true;
      break;
    }
  ASSERT_TRUE(answered) << logged();
  _node->terminate();
  EXPECT_EQ(_node->wait(std::chrono::steady_clock::now() + 10s), 0) << logged();
}

}  // namespace
}  // namespace mimir::test
