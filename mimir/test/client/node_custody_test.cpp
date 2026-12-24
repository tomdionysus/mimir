//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

// A node that keeps state needs key custody (the maintainer, 2026-12-23):
// what it keeps is sealed under the node-local key Dannan's custody holds.
// --init-state makes the custody with the node's id; a node with
// cluster.state and no custody refuses to start, saying what to set or run;
// a node without cluster.state keeps nothing and needs none.

#include <gtest/gtest.h>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <span>
#include <string>
#include <vector>

#include "dannan/crypto/openssl/standard.h"
#include "dannan/identity/clock_ceiling.h"
#include "dannan/identity/key_custody.h"
#include "dannan/identity/node_identity.h"
#include "dannan/identity/sealed_counters.h"
#include "dannan/identity/secure_memory.h"
#include "dannan/storage/file_system.h"
#include "mimir/test/client/node_run.h"

namespace mimir::test {
namespace {

class NodeCustody : public NodeRun {
 protected:
  bool has_custody() { return dannan::identity::KeyCustody::exists(_files, state()); }

  // A state as a node before 0.3.0 left it: an id, started before, no custody.
  std::string state_of_an_older_node() {
    const auto id = dannan::identity::load_or_create_node_id(state(), _files, _crypto.suite().entropy);
    return dannan::identity::to_string(id);
  }

  std::string custody_file() const {
    std::ifstream in(state() / "identity" / "custody", std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), {});
  }

  // The id in an `initialised` event, or nothing.
  static std::string id_in(const std::string& line) {
    const std::string marker = "{\"event\":\"initialised\",\"id\":\"";
    const auto at = line.find(marker);
    return at == std::string::npos ? std::string() : line.substr(at + marker.size(), 32);
  }

  static bool is_hex(const std::string& text, size_t digits) {
    return text.size() == digits && text.find_first_not_of("0123456789abcdef") == std::string::npos;
  }

  const dannan::crypto::openssl::StandardSuite _crypto;
  dannan::storage::PosixFileSystem _files;
};

TEST_F(NodeCustody, InitStateMakesTheIdAndTheCustody) {
  const auto ran = run(stateful(passphrase({"--init-state"})));
  ASSERT_EQ(ran.code, 0) << ran.error;
  ASSERT_EQ(ran.out.size(), 1u);
  EXPECT_TRUE(is_hex(id_in(ran.out[0]), 32)) << ran.out[0];
  EXPECT_TRUE(std::filesystem::exists(state() / "node-id"));
  EXPECT_TRUE(std::filesystem::exists(state() / "never-started"));
  EXPECT_TRUE(has_custody());
}

TEST_F(NodeCustody, InitStateWithNoCustodySourceIsRefusedAndMakesNothing) {
  const auto ran = run(stateful({"--init-state"}));
  EXPECT_NE(ran.code, 0);
  EXPECT_TRUE(ran.out.empty());
  EXPECT_NE(ran.error.find("cluster.custody.credential"), std::string::npos) << ran.error;
  EXPECT_NE(ran.error.find("cluster.custody.passphrase_env"), std::string::npos) << ran.error;
  EXPECT_FALSE(std::filesystem::exists(state() / "node-id"));
  EXPECT_FALSE(std::filesystem::exists(state() / "never-started"));
}

// Every node before 0.3.0: it gains custody and nothing else. Marked never
// started, it would vote at once on its next start, without catching up.
TEST_F(NodeCustody, AStateWithAnIdGainsCustodyAndIsNotMadeNew) {
  const auto id = state_of_an_older_node();
  const auto ran = run(stateful(passphrase({"--init-state"})));
  ASSERT_EQ(ran.code, 0) << ran.error;
  ASSERT_EQ(ran.out.size(), 1u);
  EXPECT_EQ(id_in(ran.out[0]), id);
  EXPECT_TRUE(has_custody());
  EXPECT_FALSE(std::filesystem::exists(state() / "never-started"));
}

// Dannan keeps a node's clock ceiling in a plain file without custody and in
// the sealed counters with it. A node that gains custody keeps its ceiling:
// begun again at the wall, its clock could issue a stamp it issued before.
TEST_F(NodeCustody, AStateThatGainsCustodyKeepsItsClockCeiling) {
  state_of_an_older_node();
  const uint64_t ceiling = 1'900'000'000'123;
  dannan::identity::write_clock_ceiling(_files, state(), ceiling);
  const auto ran = run(stateful(passphrase({"--init-state"})));
  ASSERT_EQ(ran.code, 0) << ran.error;
  ASSERT_TRUE(has_custody());
  const auto source = dannan::identity::KeySource::typed_passphrase([] {
    const std::string typed = custody_passphrase;
    return dannan::identity::Secret(std::span(reinterpret_cast<const uint8_t*>(typed.data()), typed.size()));
  });
  const auto custody = dannan::identity::KeyCustody::open(_files, state(), source, _crypto.suite());
  dannan::identity::SealedCounters counters(_files, state(), custody.derive(dannan::identity::counters_label), _crypto.suite().entropy);
  EXPECT_EQ(counters.read(dannan::identity::clock_ceiling_label), ceiling);
}

TEST_F(NodeCustody, InitStateOnAnInitialisedStateIsRefusedAndReplacesNothing) {
  init_state();
  ASSERT_TRUE(has_custody());
  const auto before = custody_file();
  ASSERT_FALSE(before.empty());
  const auto ran = run(stateful(passphrase({"--init-state"})));
  EXPECT_NE(ran.code, 0);
  EXPECT_TRUE(ran.out.empty());
  EXPECT_NE(ran.error.find("already"), std::string::npos) << ran.error;
  EXPECT_EQ(custody_file(), before);
}

// The packaged service's source. The new root is all that reaches stdout,
// for `systemd-creds encrypt` to seal; the event is on stderr beside it.
TEST_F(NodeCustody, ACredentialsRootIsAloneOnStdoutAndOpensTheNode) {
  const std::vector<std::string> credential{"--cluster-custody-credential", "mimir-custody"};
  auto init = credential;
  init.push_back("--init-state");
  const auto made = run(stateful(init));
  ASSERT_EQ(made.code, 0) << made.error;
  ASSERT_EQ(made.out.size(), 1u);
  EXPECT_TRUE(is_hex(made.out[0], 64)) << made.out[0].size();
  EXPECT_TRUE(is_hex(id_in(made.error), 32)) << made.error;
  EXPECT_TRUE(has_custody());

  // As systemd hands it to the service: a file named for the credential in
  // $CREDENTIALS_DIRECTORY.
  const auto credentials = _dir.path() / "credentials";
  std::filesystem::create_directory(credentials);
  std::ofstream(credentials / "mimir-custody") << made.out[0] << "\n";
  const auto ran = run(serving(credential), {"CREDENTIALS_DIRECTORY=" + credentials.string()});
  EXPECT_TRUE(ran.listened) << ran.error;
  EXPECT_EQ(ran.code, 0) << ran.error;
}

TEST_F(NodeCustody, ANodeWithCustodyStartsAndServes) {
  init_state();
  const auto ran = run(serving(passphrase()));
  EXPECT_TRUE(ran.listened) << ran.error;
  EXPECT_EQ(ran.code, 0) << ran.error;
}

TEST_F(NodeCustody, ANodeThatKeepsStateRefusesToStartWithNoCustodySource) {
  const auto ran = run(serving({}));
  EXPECT_FALSE(ran.listened);
  EXPECT_NE(ran.code, 0);
  EXPECT_NE(ran.error.find("cluster.custody.credential"), std::string::npos) << ran.error;
  EXPECT_NE(ran.error.find("cluster.custody.passphrase_env"), std::string::npos) << ran.error;
  EXPECT_FALSE(std::filesystem::exists(state() / "node-id"));
}

TEST_F(NodeCustody, ANodeWhoseCustodyWasNeverMadeRefusesToStartNamingInitState) {
  const auto ran = run(serving(passphrase()));
  EXPECT_FALSE(ran.listened);
  EXPECT_NE(ran.code, 0);
  EXPECT_NE(ran.error.find("--init-state"), std::string::npos) << ran.error;
  EXPECT_FALSE(std::filesystem::exists(state() / "node-id"));
}

TEST_F(NodeCustody, AnotherPassphraseDoesNotOpenTheNode) {
  init_state();
  const auto ran = run(serving(passphrase()), {std::string(custody_variable) + "=not the passphrase"});
  EXPECT_FALSE(ran.listened);
  EXPECT_NE(ran.code, 0);
  EXPECT_NE(ran.error.find("does not open"), std::string::npos) << ran.error;
}

TEST_F(NodeCustody, ANodeThatKeepsNoStateNeedsNoCustody) {
  const auto ran = run(node({"--listen", "127.0.0.1", "--port", "0", "--seconds", "1"}));
  EXPECT_TRUE(ran.listened) << ran.error;
  EXPECT_EQ(ran.code, 0) << ran.error;
}

TEST_F(NodeCustody, ACustodySourceWithNoStateIsRefused) {
  const auto ran = run(node(passphrase({"--listen", "127.0.0.1", "--port", "0", "--seconds", "1"})));
  EXPECT_FALSE(ran.listened);
  EXPECT_NE(ran.code, 0);
  EXPECT_NE(ran.error.find("cluster.state"), std::string::npos) << ran.error;
}

}  // namespace
}  // namespace mimir::test
