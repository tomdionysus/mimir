//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

// What /api/v1/cluster says of each member.

#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "dannan/identity/node_identity.h"
#include "mimir/admin/listener.h"
#include "mimir/cluster/register.h"

namespace mimir::test {
namespace {

dannan::identity::NodeId id_of(char digit) { return *dannan::identity::NodeId::parse(std::string(32, digit)); }

dannan::admin::DannanMember member(char digit, const std::string& state) {
  dannan::admin::DannanMember out;
  out.id = dannan::identity::to_string(id_of(digit));
  out.vote = "voting";
  out.state = state;
  return out;
}

dannan::membership::NodeRecord record(char digit, const std::string& host, const std::string& version) {
  dannan::membership::NodeRecord out;
  out.id = id_of(digit);
  out.host = host;
  out.port = 16379;
  if (!version.empty()) out.adverts[std::string(cluster::space)] = dannan::net::Bytes(version.begin(), version.end());
  return out;
}

TEST(AdminListener, AMembersStateIsDannansReading) {
  const auto listed =
      admin::cluster_members({member('1', "present"), member('2', "draining"), member('3', "silent"), member('4', "departed")}, {});
  ASSERT_EQ(listed.size(), 4u);
  EXPECT_EQ(listed[0].state, "up");
  EXPECT_EQ(listed[1].state, "leaving");
  EXPECT_EQ(listed[2].state, "down");
  EXPECT_EQ(listed[3].state, "down");
}

TEST(AdminListener, AMembersAddressAndVersionAreItsRecords) {
  const auto listed = admin::cluster_members({member('1', "present"), member('2', "present"), member('3', "silent")},
                                             {record('2', "2001:db8::2", ""), record('1', "192.0.2.1", "0.3.0")});
  ASSERT_EQ(listed.size(), 3u);
  EXPECT_EQ(listed[0].id, std::string(32, '1'));
  EXPECT_EQ(listed[0].address, "192.0.2.1:16379");
  EXPECT_EQ(listed[0].version, "0.3.0");
  EXPECT_EQ(listed[1].address, "[2001:db8::2]:16379");
  EXPECT_EQ(listed[1].version, "");
  // Known only from the agreed roster: nothing is made up.
  EXPECT_EQ(listed[2].address, "");
  EXPECT_EQ(listed[2].version, "");
}

}  // namespace
}  // namespace mimir::test
