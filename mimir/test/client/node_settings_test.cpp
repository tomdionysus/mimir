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

#include <string>
#include <utility>
#include <vector>

#include "dannan/test/fixtures/ports.h"
#include "mimir/test/client/node_run.h"

namespace mimir::test {
namespace {

// A node that keeps its state, its custody made, as every node of a cluster is.
class NodeSettings : public NodeRun {
 protected:
  void SetUp() override { init_state(); }

  Ran serve(const std::vector<std::string>& more, const std::vector<std::string>& variables = {}) { return run(serving(passphrase(more)), variables); }
};

TEST_F(NodeSettings, DannansClusterFlagsAreTaken) {
  const auto ran = serve({"--cluster-listen-address", "127.0.0.1", "--cluster-listen-port", std::to_string(dannan::test::free_port()),
                          "--cluster-listen-advertise", "127.0.0.1", "--cluster-heartbeat-ms", "500"});
  EXPECT_TRUE(ran.listened) << ran.error;
  EXPECT_EQ(ran.code, 0) << ran.error;
}

TEST_F(NodeSettings, DannansClusterKeysInTheFileAreTaken) {
  write_config("cluster:\n  listen:\n    address: 127.0.0.1\n    port: " + std::to_string(dannan::test::free_port()) +
               "\n    advertise: 127.0.0.1\n  heartbeat_ms: 500\n");
  const auto ran = serve({});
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
    const auto ran = serve(old);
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
    const auto ran = serve({});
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
    const auto ran = serve({}, {variable});
    EXPECT_FALSE(ran.listened) << variable;
    EXPECT_NE(ran.code, 0) << variable;
    EXPECT_NE(ran.error.find(replacement), std::string::npos) << variable << ran.error;
  }
}

}  // namespace
}  // namespace mimir::test
