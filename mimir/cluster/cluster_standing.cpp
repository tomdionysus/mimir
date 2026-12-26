//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

#include "mimir/cluster/cluster_standing.h"

#include <atomic>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "dannan/contract/thread_safety.h"

namespace mimir::cluster {

namespace dc = dannan::cluster;

struct ClusterStanding::State {
  State(dc::Cluster& cluster_, dagda::v10::Catalogue& catalogue_, std::string domain_, Shards shards_)
      : cluster(cluster_), catalogue(catalogue_), domain(std::move(domain_)), shards(std::move(shards_)), behind(shards.count), marks(shards.count) {}

  dc::Cluster& cluster;
  dagda::v10::Catalogue& catalogue;
  const std::string domain;
  const Shards shards;

  std::atomic<bool> founded{false};
  std::atomic<bool> stores_lost{false};
  std::atomic<bool> arrived{false};
  std::atomic<uint32_t> behind_count{0};
  std::vector<std::atomic<bool>> behind;

  // Held while the handler is told, so close() waits for it. Taken before the
  // database's lock, never after it.
  dannan::contract::Mutex mutex;
  bool closed DANNAN_GUARDED_BY(mutex) = false;
  std::function<void(uint32_t)> reformed DANNAN_GUARDED_BY(mutex);
  dannan::contract::Cancel cancel DANNAN_GUARDED_BY(mutex);
  std::optional<uint64_t> watch DANNAN_GUARDED_BY(mutex);
  // The newest formation of each shard that opened with a loss, and the
  // founding they are of.
  std::vector<std::pair<uint64_t, uint64_t>> marks DANNAN_GUARDED_BY(mutex);
  dc::FoundingId founding DANNAN_GUARDED_BY(mutex);

  void told(const dc::Event& event) DANNAN_EXCLUDES(mutex);
  // Reads all of it again, and tells of what was formed again since the last
  // reading.
  void read_all_locked() DANNAN_REQUIRES(mutex);
  void read_node_locked() DANNAN_REQUIRES(mutex);
  // Whether the shard's loss mark is another than it was.
  bool read_shard_locked(uint32_t shard) DANNAN_REQUIRES(mutex);
  void tell_locked(uint32_t shard) DANNAN_REQUIRES(mutex);
  // This node's stores are lost, and no shard has a holder in reach.
  bool alone_without_stores() const;
  void read_arrival_locked() DANNAN_REQUIRES(mutex);
};

bool ClusterStanding::State::alone_without_stores() const {
  if (!cluster.states().has(dc::NodeState::stores_lost)) return false;
  for (uint32_t shard = 0; shard < shards.count; ++shard) {
    const auto standing = cluster.set_state(shards.system, shards.space, shard);
    if (standing.arrived || standing.holders_reached > 0) return false;
  }
  return true;
}

void ClusterStanding::State::read_arrival_locked() { arrived.store(catalogue.look_fixed(domain).state != dagda::v10::DomainState::no_entry); }

void ClusterStanding::State::read_node_locked() {
  founded.store(!cluster.states().has(dc::NodeState::not_founded));
  stores_lost.store(alone_without_stores());
}

bool ClusterStanding::State::read_shard_locked(uint32_t shard) {
  const auto standing = cluster.set_state(shards.system, shards.space, shard);
  const bool now_behind = !standing.not_behind;
  if (behind[shard].exchange(now_behind) != now_behind) {
    if (now_behind)
      behind_count.fetch_add(1);
    else
      behind_count.fetch_sub(1);
  }
  const std::pair<uint64_t, uint64_t> mark{standing.loss.generation, standing.loss.formation};
  return std::exchange(marks[shard], mark) != mark;
}

void ClusterStanding::State::tell_locked(uint32_t shard) {
  if (reformed) reformed(shard);
}

void ClusterStanding::State::read_all_locked() {
  auto now = cluster.founding().id;
  const bool founded_over = !founding.empty() && founding != now;
  founding = std::move(now);
  std::vector<uint32_t> again;
  for (uint32_t shard = 0; shard < shards.count; ++shard)
    if (read_shard_locked(shard) || founded_over) again.push_back(shard);
  read_node_locked();
  for (const uint32_t shard : again) tell_locked(shard);
}

void ClusterStanding::State::told(const dc::Event& event) {
  dannan::contract::Lock lock(mutex);
  if (closed) return;
  switch (event.kind) {
    case dc::EventKind::set_state:
    case dc::EventKind::set_moving:
    case dc::EventKind::set_reformed: {
      if (event.system != shards.system || !(event.space == shards.space) || event.slot >= shards.count) return;
      const bool marked = read_shard_locked(event.slot);
      read_node_locked();
      if (marked || event.kind == dc::EventKind::set_reformed) tell_locked(event.slot);
      return;
    }
    case dc::EventKind::founded_over:
      // Every shard, whether or not the change was seen already.
      founding = cluster.founding().id;
      for (uint32_t shard = 0; shard < shards.count; ++shard) read_shard_locked(shard);
      read_node_locked();
      for (uint32_t shard = 0; shard < shards.count; ++shard) tell_locked(shard);
      return;
    case dc::EventKind::some_may_be_missed:
      read_all_locked();
      return;
    default:
      read_node_locked();
  }
}

ClusterStanding::ClusterStanding(dc::Cluster& cluster, dagda::v10::Catalogue& catalogue, std::string domain, Shards shards, dannan::contract::Executor strand)
    : _state(std::make_shared<State>(cluster, catalogue, std::move(domain), std::move(shards))) {
  // Subscribed first, then read: nothing between the two is missed.
  const uint64_t watch = catalogue.watch(strand, [state = _state](const dagda::v10::DomainEntry&) {
    dannan::contract::Lock lock(state->mutex);
    if (!state->closed) state->read_arrival_locked();
  });
  auto cancel = cluster.subscribe(std::move(strand), [state = _state](const dc::Event& event) { state->told(event); });
  dannan::contract::Lock lock(_state->mutex);
  _state->watch = watch;
  _state->cancel = std::move(cancel);
  _state->read_arrival_locked();
  _state->read_all_locked();
}

ClusterStanding::~ClusterStanding() { close(); }

bool ClusterStanding::founded() const { return _state->founded.load(); }
bool ClusterStanding::stores_lost() const { return _state->stores_lost.load(); }
bool ClusterStanding::arrived() const { return _state->arrived.load(); }
uint32_t ClusterStanding::shards() const { return _state->shards.count; }
bool ClusterStanding::caught_up(uint32_t shard) const { return shard < _state->shards.count && !_state->behind[shard].load(); }
bool ClusterStanding::all_caught_up() const { return _state->behind_count.load() == 0; }

void ClusterStanding::on_reformed(std::function<void(uint32_t shard)> reformed) {
  dannan::contract::Lock lock(_state->mutex);
  _state->reformed = std::move(reformed);
}

void ClusterStanding::close() {
  dannan::contract::Cancel cancel;
  std::optional<uint64_t> watch;
  {
    dannan::contract::Lock lock(_state->mutex);
    _state->closed = true;
    _state->reformed = nullptr;
    cancel = std::exchange(_state->cancel, nullptr);
    watch = std::exchange(_state->watch, std::nullopt);
  }
  // Without the lock: unwatch waits for a notice, and a notice takes it.
  if (watch) _state->catalogue.unwatch(*watch);
  if (cancel) cancel();
}

}  // namespace mimir::cluster
