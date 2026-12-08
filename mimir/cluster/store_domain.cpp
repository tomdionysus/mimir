//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

#include "mimir/cluster/store_domain.h"

#include <algorithm>
#include <cstdint>
#include <span>

#include "dannan/identity/crypto.h"

namespace mimir::cluster {

namespace {

std::span<const uint8_t> bytes_of(std::string_view text) { return {reinterpret_cast<const uint8_t*>(text.data()), text.size()}; }

}  // namespace

dagda::domain::Domain store_domain() {
  const auto digest = dannan::identity::sha256(bytes_of(store_domain_label));
  dagda::domain::Domain domain;
  std::copy_n(digest.bytes.begin(), domain.id.bytes.size(), domain.id.bytes.begin());
  domain.name = "mimir";
  domain.role = dagda::domain::Role::member;
  return domain;
}

std::shared_ptr<const dagda::domain::StorageKey> store_key(const dannan::identity::ClusterKey& cluster) {
  return std::make_shared<const dagda::domain::StorageKey>(dannan::identity::hkdf_sha256_secret(cluster.master, {}, bytes_of(store_key_label)));
}

}  // namespace mimir::cluster
