//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>

#include "dagda/context_v10.h"
#include "dannan/cluster/cluster.h"
#include "mimir/command/standing.h"

// This node's standing, read from Dannan's cluster contract (version 2) and,
// for whether its data's domain has reached it, from Dagda's catalogue. A
// command asks for it under the database's lock, so the answers are kept here
// and brought up to date by the events of both.
namespace mimir::cluster {

class ClusterStanding final : public command::Standing {
 public:
  // The space that holds the shards, a shard being its register table's slot.
  struct Shards {
    dannan::cluster::System system;
    dannan::cluster::Space space;
    uint32_t count = 0;
  };

  // Events are told on `strand`, which must run one at a time and in order.
  // `domain` is the name Mimir's fixed domain is declared under. `cluster` and
  // `catalogue` must outlive this.
  ClusterStanding(dannan::cluster::Cluster& cluster, dagda::v10::Catalogue& catalogue, std::string domain, Shards shards, dannan::contract::Executor strand);
  ~ClusterStanding() override;
  ClusterStanding(const ClusterStanding&) = delete;
  ClusterStanding& operator=(const ClusterStanding&) = delete;

  bool founded() const override;
  bool stores_lost() const override;
  bool arrived() const override;
  uint32_t shards() const override;
  bool caught_up(uint32_t shard) const override;
  bool all_caught_up() const override;
  void on_reformed(std::function<void(uint32_t shard)> reformed) override;
  // Not from on_reformed's handler: it waits for that.
  void close() override;

 private:
  // Shared with the subscription, whose last event may run after this is gone.
  struct State;
  std::shared_ptr<State> _state;
};

}  // namespace mimir::cluster
