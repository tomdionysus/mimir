//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

#pragma once

#include <memory>
#include <string_view>

#include "dagda/domain/domain.h"
#include "dagda/domain/storage_key.h"
#include "dannan/identity/cluster_key.h"

// Mimir's place in Dagda (TODO/2026-12-08-checkpoints.md): one domain of its
// own, never Macha's, whose key only the cluster key gives.
namespace mimir::cluster {

// The labels the domain's id and key are derived under; a change of either is
// a new store.
inline constexpr std::string_view store_domain_label = "mimir/domain/v1";
inline constexpr std::string_view store_key_label = "mimir/storage/v1";

// Mimir's Dagda domain: its id the first sixteen bytes of
// SHA-256("mimir/domain/v1"), named "mimir", this node a member. Waits on
// nothing.
dagda::domain::Domain store_domain();

// The domain's key: HKDF-SHA256 of the cluster key's master under
// "mimir/storage/v1", no salt, so every node of the cluster derives the same
// one and no other cluster can. Waits on nothing.
std::shared_ptr<const dagda::domain::StorageKey> store_key(const dannan::identity::ClusterKey& cluster);

}  // namespace mimir::cluster
