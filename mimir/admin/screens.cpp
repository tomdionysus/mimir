//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

#include "mimir/admin/screens.h"

#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace mimir::admin {

namespace {

std::string text_at(const dannan::json::object& from, std::string_view name) {
  const auto* found = from.if_contains(name);
  return found && found->is_string() ? std::string(found->as_string()) : std::string();
}

}  // namespace

std::optional<Screens> read_screens(const std::filesystem::path& directory, dannan::storage::FileSystem& files) {
  using dannan::storage::ErrorClass;
  const auto path = directory / "tir-admin.json";
  const auto refuse = [&](const std::string& why) { return std::runtime_error(path.string() + " " + why); };
  const auto read = dannan::storage::read_whole(files, path);
  if (!read.ok()) {
    if (read.error().kind == ErrorClass::absent) return std::nullopt;
    throw std::runtime_error(dannan::storage::describe(read.error()));
  }
  const auto parsed = dannan::json::parse(read.value());
  const auto* manifest = parsed ? parsed->if_object() : nullptr;
  const auto* contract = manifest ? manifest->if_contains("contract") : nullptr;
  if (!contract || !contract->is_int64() || contract->as_int64() != 1) throw refuse("is not a Tir Admin manifest of contract 1");
  if (text_at(*manifest, "version").empty()) throw refuse("names no version");

  // One file of the directory itself, as the build makes it.
  const std::string_view prefix = screens_prefix;
  const auto entry = text_at(*manifest, "entry");
  const auto name = entry.starts_with(prefix) ? entry.substr(prefix.size()) : std::string();
  if (name.empty() || name.find('/') != std::string::npos) throw refuse("names no entry module under " + std::string(prefix));
  if (const auto module = files.stat(directory / name); !module.ok() || module.value().type != dannan::storage::EntryType::file)
    throw refuse("names an entry module that is not beside it: " + name);

  dannan::http::StaticSiteOptions options;
  options.root = directory;
  options.immutable_prefix = "/plugin-";  // the module's name carries its content's hash
  return Screens{*manifest, dannan::http::StaticSite(std::move(options), files)};
}

}  // namespace mimir::admin
