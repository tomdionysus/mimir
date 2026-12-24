//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

// The command log as Valkey 8 documents SLOWLOG and COMMANDLOG: the newest
// entries first, each under a number that is never used twice, the oldest
// forgotten past the length set, and an entry's arguments bounded.

#include "mimir/command/command_log.h"

#include <gtest/gtest.h>

#include <string>
#include <vector>

namespace mimir::test {
namespace {

using command::CommandLog;

std::vector<std::string> numbered(size_t count) {
  std::vector<std::string> out;
  for (size_t i = 0; i < count; ++i) out.push_back("a" + std::to_string(i));
  return out;
}

TEST(CommandLog, NewestFirstUnderRisingNumbers) {
  CommandLog log;
  EXPECT_EQ(log.size(), 0u);
  EXPECT_TRUE(log.newest(10).empty());
  log.add(100, 7, std::vector<std::string>{"SET", "k", "v"}, "192.0.2.1:5000", "one", 128);
  log.add(101, 9, std::vector<std::string>{"GET", "k"}, "192.0.2.2:5001", "", 128);
  ASSERT_EQ(log.size(), 2u);
  const auto all = log.newest(10);
  ASSERT_EQ(all.size(), 2u);
  EXPECT_EQ(all[0].id, 1u);
  EXPECT_EQ(all[0].unix_seconds, 101u);
  EXPECT_EQ(all[0].value, 9u);
  EXPECT_EQ(all[0].args, (std::vector<std::string>{"GET", "k"}));
  EXPECT_EQ(all[0].address, "192.0.2.2:5001");
  EXPECT_EQ(all[0].name, "");
  EXPECT_EQ(all[1].id, 0u);
  EXPECT_EQ(all[1].unix_seconds, 100u);
  EXPECT_EQ(all[1].value, 7u);
  EXPECT_EQ(all[1].args, (std::vector<std::string>{"SET", "k", "v"}));
  EXPECT_EQ(all[1].address, "192.0.2.1:5000");
  EXPECT_EQ(all[1].name, "one");
  // Only as many as are asked for, the newest of them.
  const auto one = log.newest(1);
  ASSERT_EQ(one.size(), 1u);
  EXPECT_EQ(one[0].id, 1u);
  EXPECT_TRUE(log.newest(0).empty());
}

TEST(CommandLog, ResetEmptiesAndTheNumberingGoesOn) {
  CommandLog log;
  log.add(1, 1, std::vector<std::string>{"PING"}, "", "", 128);
  log.add(2, 1, std::vector<std::string>{"PING"}, "", "", 128);
  log.reset();
  EXPECT_EQ(log.size(), 0u);
  EXPECT_TRUE(log.newest(10).empty());
  log.add(3, 1, std::vector<std::string>{"PING"}, "", "", 128);
  ASSERT_EQ(log.size(), 1u);
  EXPECT_EQ(log.newest(10)[0].id, 2u);
}

TEST(CommandLog, ForgetsTheOldestPastItsLength) {
  CommandLog log;
  for (uint64_t i = 0; i < 5; ++i) log.add(i, i, std::vector<std::string>{"PING"}, "", "", 3);
  ASSERT_EQ(log.size(), 3u);
  auto kept = log.newest(10);
  ASSERT_EQ(kept.size(), 3u);
  EXPECT_EQ(kept[0].id, 4u);
  EXPECT_EQ(kept[2].id, 2u);
  // A shorter length takes effect at the next entry.
  log.add(5, 5, std::vector<std::string>{"PING"}, "", "", 1);
  ASSERT_EQ(log.size(), 1u);
  EXPECT_EQ(log.newest(10)[0].id, 5u);
  // A length of zero keeps nothing and uses no number.
  log.add(6, 6, std::vector<std::string>{"PING"}, "", "", 0);
  EXPECT_EQ(log.size(), 1u);
  log.add(7, 7, std::vector<std::string>{"PING"}, "", "", 2);
  ASSERT_EQ(log.size(), 2u);
  EXPECT_EQ(log.newest(10)[0].id, 6u);
}

TEST(CommandLog, KeepsAtMostThirtyTwoArguments) {
  EXPECT_EQ(CommandLog::kept(std::vector<std::string>{}), std::vector<std::string>{});
  const auto whole = numbered(32);
  EXPECT_EQ(CommandLog::kept(whole), whole);
  // One too many: the last place stands for the two it replaced.
  auto cut = CommandLog::kept(numbered(33));
  ASSERT_EQ(cut.size(), 32u);
  EXPECT_EQ(cut[30], "a30");
  EXPECT_EQ(cut[31], "... (2 more arguments)");
  cut = CommandLog::kept(numbered(42));
  ASSERT_EQ(cut.size(), 32u);
  EXPECT_EQ(cut[0], "a0");
  EXPECT_EQ(cut[30], "a30");
  EXPECT_EQ(cut[31], "... (11 more arguments)");
}

TEST(CommandLog, KeepsAtMostAHundredAndTwentyEightBytesOfEach) {
  const std::string edge(128, 'x');
  EXPECT_EQ(CommandLog::kept(std::vector<std::string>{"SET", "k", edge}), (std::vector<std::string>{"SET", "k", edge}));
  EXPECT_EQ(CommandLog::kept(std::vector<std::string>{"SET", "k", edge + "y"}), (std::vector<std::string>{"SET", "k", edge + "... (1 more bytes)"}));
  EXPECT_EQ(CommandLog::kept(std::vector<std::string>{"SET", std::string(200, 'x')}), (std::vector<std::string>{"SET", edge + "... (72 more bytes)"}));
  // Binary bytes are counted and kept as they are.
  std::string binary(130, '\0');
  binary[0] = '\xff';
  EXPECT_EQ(CommandLog::kept(std::vector<std::string>{binary}), (std::vector<std::string>{binary.substr(0, 128) + "... (2 more bytes)"}));
  // An entry holds what was kept.
  CommandLog log;
  log.add(1, 1, numbered(40), "", "", 8);
  const auto newest = log.newest(1);
  ASSERT_EQ(newest.size(), 1u);
  ASSERT_EQ(newest[0].args.size(), 32u);
  EXPECT_EQ(newest[0].args[31], "... (9 more arguments)");
}

}  // namespace
}  // namespace mimir::test
