//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

#pragma once

#include <filesystem>
#include <optional>

#include "dannan/http/static_site.h"
#include "dannan/json/json.h"
#include "dannan/storage/file_system.h"

namespace mimir::admin {

// Where the node serves the module and what stands beside it.
inline constexpr const char* screens_prefix = "/admin/";

// Mimir's screens as a Tir Admin plugin (admin/ in the source): what the
// console asks for first, and the built files.
struct Screens {
  dannan::json::object manifest;
  dannan::http::StaticSite site;
};

// The screens built into `directory`; none when it holds no tir-admin.json.
// `files` outlives what is returned.
// Throws std::runtime_error for a manifest that cannot be read, is not of
// contract 1, or names a module that is not in the directory.
std::optional<Screens> read_screens(const std::filesystem::path& directory, dannan::storage::FileSystem& files);

}  // namespace mimir::admin
