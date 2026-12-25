//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

// Active expiry in a real mimir-node process, read through hiredis.

#include <gtest/gtest.h>

#include <chrono>
#include <string>
#include <thread>

#include "mimir/test/client/cluster.h"

namespace mimir::test {
namespace {

// The keys the node holds, one whose life has ended among them until it is
// removed; -1 if it did not say.
long long held(Client& client) {
  const auto reply = client.command({"DBSIZE"});
  return reply && reply->type == REDIS_REPLY_INTEGER ? reply->integer : -1;
}

// How soon is CommandExpiry's to judge, on stepped time: here only that it
// happens, so the wait is generous.
TEST(NodeExpiry, ANodeRemovesAnExpiredKeyNobodyAsksFor) {
  Cluster cluster(1);
  Client client(cluster.port(0));
  const long long before = held(client);
  ASSERT_GE(before, 0);
  // The first is held for ever: the node counts what it is given.
  ASSERT_EQ(text(client.command({"SET", "expiry:kept", "v"}).get()), "OK");
  ASSERT_EQ(held(client), before + 1);
  ASSERT_EQ(text(client.command({"SET", "expiry:ends", "v", "PX", "100"}).get()), "OK");
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
  std::this_thread::sleep_for(std::chrono::milliseconds(101));
  while (held(client) != before + 1 && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(50));
  EXPECT_EQ(held(client), before + 1);
}

}  // namespace
}  // namespace mimir::test
