//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

// mimir-node's cluster settings are Dannan's (stack rule 3; the maintainer,
// 2026-12-23): every node binary in the stack takes the same cluster.* keys,
// flags and variables. The names Mimir had before 0.3.0 are refused, each
// naming what replaced it, so an old configuration never starts a node that
// listens somewhere other than where it was told.

#include <gtest/gtest.h>

#include <chrono>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <vector>

#include "dannan/test/fixtures/child_process.h"
#include "dannan/test/fixtures/temp_dir.h"
#include "mimir/test/client/cluster.h"

namespace mimir::test {
namespace {

// A node directory with a cluster key and a configuration file of its own,
// so none on the host is read.
class NodeSettings : public ::testing::Test {
 protected:
  NodeSettings() {
    std::ofstream(_dir.path() / "cluster.key", std::ios::binary) << std::string(32, 'k');
    write_config("");
  }

  void write_config(const std::string& extra) { std::ofstream(_dir.path() / "config.yaml") << "log:\n  level: ERROR\n" << extra; }

  std::vector<std::string> argv(const std::vector<std::string>& more) const {
    std::vector<std::string> out{MIMIR_NODE_BINARY,
                                 "--config",
                                 (_dir.path() / "config.yaml").string(),
                                 "--cluster-state",
                                 (_dir.path() / "state").string(),
                                 "--cluster-key",
                                 (_dir.path() / "cluster.key").string(),
                                 "--listen",
                                 "127.0.0.1",
                                 "--port",
                                 "0",
                                 "--seconds",
                                 "1"};
    out.insert(out.end(), more.begin(), more.end());
    return out;
  }

  struct Ran {
    std::optional<int> code;
    std::string error;
    bool listened = false;
  };

  // Runs mimir-node to its end: its exit code, what it wrote to stderr, and
  // whether it got as far as listening.
  Ran run(const std::vector<std::string>& more, dannan::test::ChildOptions options = {}) {
    const auto log = _dir.path() / "node.log";
    Ran out;
    {
      dannan::test::ChildProcess child(argv(more), log, std::move(options));
      const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
      while (const auto line = child.line(deadline))
        if (line->find("\"event\":\"listening\"") != std::string::npos) out.listened = true;
      out.code = child.wait(deadline);
    }
    std::ifstream in(log);
    out.error.assign(std::istreambuf_iterator<char>(in), {});
    return out;
  }

  // This process's environment with `extra` added.
  static dannan::test::ChildOptions with_variable(const std::string& extra) {
    dannan::test::ChildOptions options;
    std::vector<std::string> environment;
    for (char** at = environ; *at; ++at) environment.emplace_back(*at);
    environment.push_back(extra);
    options.environment = environment;
    return options;
  }

  dannan::test::TempDir _dir;
};

TEST_F(NodeSettings, DannansClusterFlagsAreTaken) {
  const auto ran = run({"--cluster-listen-address", "127.0.0.1", "--cluster-listen-port", std::to_string(dannan::test::free_port()),
                        "--cluster-listen-advertise", "127.0.0.1", "--cluster-heartbeat-ms", "500"});
  EXPECT_TRUE(ran.listened) << ran.error;
  EXPECT_EQ(ran.code, 0) << ran.error;
}

TEST_F(NodeSettings, DannansClusterKeysInTheFileAreTaken) {
  write_config("cluster:\n  listen:\n    address: 127.0.0.1\n    port: " + std::to_string(dannan::test::free_port()) +
               "\n    advertise: 127.0.0.1\n  heartbeat_ms: 500\n");
  const auto ran = run({});
  EXPECT_TRUE(ran.listened) << ran.error;
  EXPECT_EQ(ran.code, 0) << ran.error;
  EXPECT_EQ(ran.error.find("unknown key"), std::string::npos) << ran.error;
}

TEST_F(NodeSettings, TheOldClusterFlagsAreRefusedNamingTheNew) {
  const std::vector<std::pair<std::vector<std::string>, std::string>> cases{
      {{"--cluster-listen", "127.0.0.1"}, "--cluster-listen-address"},
      {{"--cluster-port", "16379"}, "--cluster-listen-port"},
      {{"--cluster-advertise", "127.0.0.1"}, "--cluster-listen-advertise"},
      {{"--bootstrap", "127.0.0.1:16379"}, "--cluster-bootstrap"},
  };
  for (const auto& [old, replacement] : cases) {
    const auto ran = run(old);
    EXPECT_FALSE(ran.listened) << old.front();
    EXPECT_NE(ran.code, 0) << old.front();
    EXPECT_NE(ran.error.find(old.front()), std::string::npos) << ran.error;
    EXPECT_NE(ran.error.find(replacement), std::string::npos) << ran.error;
  }
}

TEST_F(NodeSettings, TheOldClusterKeysInTheFileAreRefusedNamingTheNew) {
  const std::vector<std::pair<std::string, std::string>> cases{
      {"cluster:\n  listen: 127.0.0.1\n", "cluster.listen.address"},
      {"cluster:\n  port: 16379\n", "cluster.listen.port"},
      {"cluster:\n  advertise: 127.0.0.1\n", "cluster.listen.advertise"},
  };
  for (const auto& [yaml, replacement] : cases) {
    write_config(yaml);
    const auto ran = run({});
    EXPECT_FALSE(ran.listened) << yaml;
    EXPECT_NE(ran.code, 0) << yaml;
    EXPECT_NE(ran.error.find(replacement), std::string::npos) << yaml << ran.error;
  }
}

TEST_F(NodeSettings, TheOldClusterVariablesAreRefusedNamingTheNew) {
  const std::vector<std::pair<std::string, std::string>> cases{
      {"MIMIR_CLUSTER_LISTEN=127.0.0.1", "MIMIR_CLUSTER_LISTEN_ADDRESS"},
      {"MIMIR_CLUSTER_PORT=16379", "MIMIR_CLUSTER_LISTEN_PORT"},
      {"MIMIR_CLUSTER_ADVERTISE=127.0.0.1", "MIMIR_CLUSTER_LISTEN_ADVERTISE"},
  };
  for (const auto& [variable, replacement] : cases) {
    const auto ran = run({}, with_variable(variable));
    EXPECT_FALSE(ran.listened) << variable;
    EXPECT_NE(ran.code, 0) << variable;
    EXPECT_NE(ran.error.find(replacement), std::string::npos) << variable << ran.error;
  }
}

}  // namespace
}  // namespace mimir::test
