//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

#pragma once

#include <cstdint>
#include <functional>
#include <set>
#include <string_view>
#include <utility>

#include "mimir/cluster/register.h"
#include "mimir/command/standing.h"

namespace mimir::test {

// A node's standing as the test sets it. For tests on one thread.
class SetStanding final : public command::Standing {
 public:
  bool is_founded = true;
  bool lost = false;
  bool has_arrived = true;
  uint32_t shard_count = 256;
  std::set<uint32_t> behind;

  bool founded() const override { return is_founded; }
  bool stores_lost() const override { return lost; }
  bool arrived() const override { return has_arrived; }
  uint32_t shards() const override { return shard_count; }
  bool caught_up(uint32_t shard) const override { return !behind.contains(shard); }
  bool all_caught_up() const override { return behind.empty(); }
  void on_reformed(std::function<void(uint32_t)> reformed) override { _reformed = std::move(reformed); }
  void close() override { _reformed = nullptr; }

  uint32_t shard_of(std::string_view key) const { return cluster::shard_of(key, shard_count); }
  // The replica set of `shard`, formed again.
  void reform(uint32_t shard) {
    if (_reformed) _reformed(shard);
  }
  bool listened_to() const { return static_cast<bool>(_reformed); }

 private:
  std::function<void(uint32_t)> _reformed;
};

}  // namespace mimir::test
