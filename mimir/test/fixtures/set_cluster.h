//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

#pragma once

#include <gtest/gtest.h>

#include <boost/asio/post.hpp>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "dannan/cluster/cluster.h"

namespace mimir::test {

namespace dc = dannan::cluster;

// Dannan's cluster as the test sets it: what it reads, and its events. The
// acts are not for these tests, and fail one that calls them. For tests on one
// thread.
class SetCluster final : public dc::Cluster {
 public:
  dc::Founding now_founding;
  dc::NodeStates now_states;
  std::vector<dc::Reach> now_reach;
  // By slot; one not named is `other_sets`.
  std::map<uint32_t, dc::SetState> sets;
  dc::SetState other_sets;
  dc::Placed placed;
  // Called when a subscription begins: what happens before the host reads.
  std::function<void()> subscribing;
  size_t cancelled = 0;

  // Posts `event` to the subscriber, as Dannan does.
  void tell(dc::Event event) {
    if (!_told) return;
    boost::asio::post(_executor, [told = _told, event = std::move(event)] { told(event); });
  }

  uint32_t version() const override { return 2; }
  dc::Founding founding() const override { return now_founding; }
  dc::List list() const override { return {}; }
  std::vector<dc::Reach> reach() const override { return now_reach; }
  dc::NodeStates states() const override { return now_states; }
  dc::SetState set_state(const dc::System&, const dc::Space&, uint32_t slot) const override {
    const auto found = sets.find(slot);
    return found == sets.end() ? other_sets : found->second;
  }
  dc::Placed place(const dc::PlaceQuery&) const override { return placed; }
  dannan::contract::Cancel subscribe(dannan::contract::Executor executor, std::function<void(const dc::Event&)> told) override {
    _executor = std::move(executor);
    _told = std::move(told);
    if (subscribing) subscribing();
    return [this] { ++cancelled; };
  }
  dannan::contract::Cancel subscribe_records(uint64_t, dannan::contract::Executor, std::function<void(const dc::Record&)>) override {
    ADD_FAILURE() << "subscribe_records";
    return [] {};
  }
  void own_numbers(const dc::System&, std::string, uint64_t, uint64_t, dannan::contract::Deadline, dannan::contract::Executor,
                   dannan::contract::Done<dannan::contract::Outcome<dc::Numbers>>) override {
    ADD_FAILURE() << "own_numbers";
  }
  void ordered_number(const dc::System&, std::string, dannan::contract::Deadline, dannan::contract::Executor,
                      dannan::contract::Done<dannan::contract::Outcome<dc::Numbers>>) override {
    ADD_FAILURE() << "ordered_number";
  }
  void hold(const dc::System&, std::optional<dc::NodeId>, std::vector<std::string>, std::string, dannan::contract::Deadline, dannan::contract::Executor,
            dannan::contract::Done<dannan::contract::Outcome<dc::Recorded>>) override {
    ADD_FAILURE() << "hold";
  }
  void end_hold(uint64_t, std::optional<dc::NodeId>, dannan::contract::Deadline, dannan::contract::Executor,
                dannan::contract::Done<dannan::contract::Outcome<dc::Recorded>>) override {
    ADD_FAILURE() << "end_hold";
  }
  void space_settings(const dc::System&, std::vector<dc::SpaceSettings>, dannan::contract::Deadline, dannan::contract::Executor,
                      dannan::contract::Done<dannan::contract::Outcome<dc::Recorded>>) override {
    ADD_FAILURE() << "space_settings";
  }
  void system_fields(dc::SystemFields, dannan::contract::Deadline, dannan::contract::Executor,
                     dannan::contract::Done<dannan::contract::Outcome<dc::Recorded>>) override {
    ADD_FAILURE() << "system_fields";
  }
  void incarnation(const dc::System&, std::string, dannan::contract::Deadline, dannan::contract::Executor,
                   dannan::contract::Done<dannan::contract::Outcome<dc::Recorded>>) override {
    ADD_FAILURE() << "incarnation";
  }
  void leave(dannan::contract::Deadline, dannan::contract::Executor, dannan::contract::Done<dannan::contract::Outcome<dc::Recorded>>) override {
    ADD_FAILURE() << "leave";
  }
  void delay_retired(const dc::System&, std::string, dannan::contract::Deadline, dannan::contract::Executor,
                     dannan::contract::Done<dannan::contract::Outcome<dc::Recorded>>) override {
    ADD_FAILURE() << "delay_retired";
  }
  void founding_again_warning(const dc::System&, std::string) override { ADD_FAILURE() << "founding_again_warning"; }
  void held(const dc::System&, std::vector<dc::Held>, std::vector<dc::Held>, dannan::contract::Deadline, dannan::contract::Executor,
            dannan::contract::Done<dannan::contract::Outcome<std::vector<dc::HeldAnswer>>>) override {
    ADD_FAILURE() << "held";
  }
  void leftovers(const dc::System&, bool, std::string, dannan::contract::Deadline, dannan::contract::Executor,
                 dannan::contract::Done<dannan::contract::Outcome<>>) override {
    ADD_FAILURE() << "leftovers";
  }

 private:
  dannan::contract::Executor _executor;
  std::function<void(const dc::Event&)> _told;
};

}  // namespace mimir::test
