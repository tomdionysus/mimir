//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

#pragma once

#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <vector>

#include "dannan/test/fixtures/child_process.h"
#include "dannan/test/fixtures/temp_dir.h"
#include "mimir/test/client/cluster.h"

namespace mimir::test {

// One mimir-node run to its end by a test: a directory with a cluster key
// and a configuration file of its own, so none on the host is read.
class NodeRun : public ::testing::Test {
 protected:
  NodeRun() {
    std::ofstream(_dir.path() / "cluster.key", std::ios::binary) << std::string(32, 'k');
    write_config("");
  }

  void write_config(const std::string& extra) { std::ofstream(_dir.path() / "config.yaml") << "log:\n  level: ERROR\n" << extra; }

  std::filesystem::path state() const { return _dir.path() / "state"; }

  // mimir-node on this directory's file, with `more`.
  std::vector<std::string> node(const std::vector<std::string>& more) const {
    std::vector<std::string> out{MIMIR_NODE_BINARY, "--config", (_dir.path() / "config.yaml").string()};
    out.insert(out.end(), more.begin(), more.end());
    return out;
  }

  // That node keeping its state here, with `more`.
  std::vector<std::string> stateful(const std::vector<std::string>& more) const {
    std::vector<std::string> all{"--cluster-state", state().string()};
    all.insert(all.end(), more.begin(), more.end());
    return node(all);
  }

  // A node of the cluster key here, serving for a second on a port of the
  // host's choosing.
  std::vector<std::string> serving(const std::vector<std::string>& more) const {
    std::vector<std::string> all{"--cluster-key", (_dir.path() / "cluster.key").string(), "--listen", "127.0.0.1", "--port", "0", "--seconds", "1"};
    all.insert(all.end(), more.begin(), more.end());
    return stateful(all);
  }

  // The custody source the tests' nodes use: a passphrase, in custody_variable.
  static std::vector<std::string> passphrase(std::vector<std::string> more = {}) {
    more.insert(more.begin(), {"--cluster-custody-passphrase-env", custody_variable});
    return more;
  }

  struct Ran {
    std::optional<int> code;
    std::vector<std::string> out;
    std::string error;
    bool listened = false;
  };

  // Runs `argv` to its end: its exit code, each line it wrote to stdout, what
  // it wrote to stderr, and whether it got as far as listening.
  Ran run(const std::vector<std::string>& argv, const std::vector<std::string>& variables = {}) {
    const auto log = _dir.path() / "node.log";
    Ran out;
    {
      dannan::test::ChildProcess child(argv, log, child_environment(variables));
      const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
      while (auto line = child.line(deadline)) {
        if (line->find("\"event\":\"listening\"") != std::string::npos) out.listened = true;
        out.out.push_back(std::move(*line));
      }
      out.code = child.wait(deadline);
    }
    std::ifstream in(log);
    out.error.assign(std::istreambuf_iterator<char>(in), {});
    return out;
  }

  // The state's node id and key custody are made, as an operator makes them
  // before a node's first start.
  void init_state() {
    const auto ran = run(stateful(passphrase({"--init-state"})));
    ASSERT_EQ(ran.code, 0) << ran.error;
  }

  dannan::test::TempDir _dir;
};

}  // namespace mimir::test
