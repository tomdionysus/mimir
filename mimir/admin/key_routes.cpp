//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

#include "mimir/admin/key_routes.h"

#include <algorithm>
#include <charconv>
#include <cstdint>
#include <initializer_list>
#include <map>
#include <memory>
#include <span>
#include <utility>
#include <variant>

#include "dannan/encoding/base.h"
#include "mimir/admin/values.h"
#include "mimir/command/browse.h"
#include "mimir/command/database.h"
#include "mimir/resp/reply.h"

namespace mimir::admin {

namespace {

namespace json = dannan::json;
using command::KeyInfo;
using command::KeyView;
using dannan::admin::Call;
using dannan::admin::Code;

// How much of a key's text is shown.
constexpr size_t shown_key_bytes = 1024;

// Its scope: a key's name is a user's data, as its value is.
constexpr const char* scope = "mimir:data.read";

json::value shown(const std::string& bytes) { return json::string(text(bytes)); }

json::object info_json(const KeyInfo& info) {
  const auto id = id_of_key(info.key);
  return {{"id", id ? json::value(*id) : json::value(nullptr)},
          {"key", shown(std::string(command::head_of(info.key, shown_key_bytes)))},
          {"key_bytes", uint64_t{info.key.size()}},
          {"type", json::string(keyspace::type_name(info.type))},
          {"expires_unix_ms", info.expires_at ? json::value(*info.expires_at) : json::value(nullptr)},
          {"length", info.length}};
}

json::array pairs_json(const KeyView::Pairs& pairs) {
  json::array out;
  for (const auto& [field, value] : pairs) out.push_back(json::object{{"field", shown(field)}, {"value", shown(value)}});
  return out;
}

struct Value {
  json::value operator()(const std::string& value) const { return shown(value); }
  json::value operator()(const KeyView::Items& value) const {
    json::array out;
    for (const auto& item : value.items) out.push_back(shown(item));
    return out;
  }
  json::value operator()(const KeyView::Fields& value) const { return pairs_json(value.fields); }
  // A score as RESP2 has it, in text: JSON has no infinity.
  json::value operator()(const KeyView::Scored& value) const {
    json::array out;
    for (const auto& [score, member] : value.members) out.push_back(json::object{{"member", shown(member)}, {"score", resp::format_double(score)}});
    return out;
  }
  json::value operator()(const KeyView::Entries& value) const {
    json::array out;
    for (const auto& [id, fields] : value.entries) out.push_back(json::object{{"id", id.text()}, {"fields", pairs_json(fields)}});
    return out;
  }
};

// The query's names, each given once at most.
class Asked {
 public:
  explicit Asked(const Call& call) : _query(call.exchange()->query()) {}

  // Nothing, `why` set, for a name given twice.
  bool once(std::initializer_list<const char*> names, std::string& why) const {
    for (const char* name : names) {
      if (_query.count(name) < 2) continue;
      why = std::string(name) + " is given twice";
      return false;
    }
    return true;
  }
  std::optional<std::string> text(const char* name) const {
    const auto found = _query.find(name);
    return found == _query.end() ? std::nullopt : std::optional<std::string>(found->second);
  }
  // A whole number, `otherwise` when it is not given; none for any other text.
  std::optional<uint64_t> number(const char* name, uint64_t otherwise) const {
    const auto given = text(name);
    if (!given) return otherwise;
    uint64_t value = 0;
    const auto [end, error] = std::from_chars(given->data(), given->data() + given->size(), value);
    if (error != std::errc() || end != given->data() + given->size()) return std::nullopt;
    return value;
  }

 private:
  const std::multimap<std::string, std::string> _query;
};

std::optional<size_t> database_asked(const Asked& asked, const command::Database& database, std::string& why) {
  const auto db = asked.number("db", 0);
  if (db && *db < database.databases()) return static_cast<size_t>(*db);
  why = "db is not the number of a database";
  return std::nullopt;
}

std::optional<command::KeySearch> search_asked(const Call& call, const command::Database& database, std::string& why) {
  const Asked asked(call);
  if (!asked.once({"db", "match", "type", "cursor", "limit"}, why)) return std::nullopt;
  command::KeySearch search;
  const auto db = database_asked(asked, database, why);
  if (!db) return std::nullopt;
  search.db = *db;
  const auto limit = asked.number("limit", call.paging().page);
  if (!limit || *limit == 0) {
    why = "limit is not a whole number from 1";
    return std::nullopt;
  }
  search.limit = static_cast<size_t>(std::min<uint64_t>(*limit, call.paging().ceiling));
  const auto cursor = asked.number("cursor", 0);
  if (!cursor) {
    why = "cursor is not one this list gave";
    return std::nullopt;
  }
  search.cursor = *cursor;
  search.match = asked.text("match");
  if (const auto type = asked.text("type")) {
    search.type = keyspace::type_named(*type);
    if (!search.type) {
      why = "type is not string, list, hash, set, zset or stream";
      return std::nullopt;
    }
  }
  return search;
}

void list_keys(command::Database& database, const std::shared_ptr<Call>& call) {
  std::string why;
  const auto search = search_asked(*call, database, why);
  if (!search) {
    call->refuse(Code::invalid(), why);
    return;
  }
  const auto page = database.search_keys(*search);
  json::array items;
  for (const auto& info : page.keys) items.push_back(info_json(info));
  call->respond(dannan::http::Status::ok,
                json::object{{"items", std::move(items)}, {"next", page.next ? json::value(std::to_string(page.next)) : json::value(nullptr)}});
}

void one_key(command::Database& database, const std::shared_ptr<Call>& call) {
  const Asked asked(*call);
  std::string why;
  const auto db = asked.once({"db"}, why) ? database_asked(asked, database, why) : std::nullopt;
  if (!db) {
    call->refuse(Code::invalid(), why);
    return;
  }
  const auto key = key_of_id(call->exchange()->parameters().at("id"));
  if (!key) {
    call->refuse(Code::invalid(), "that is not a key's id");
    return;
  }
  const auto view = database.view_key(*db, *key);
  if (!view) {
    call->refuse(Code::not_found(), "this node holds no such key");
    return;
  }
  auto out = info_json(view->about);
  out["encoding"] = json::string(view->encoding);
  out["value"] = std::visit(Value{}, view->value);
  out["truncated"] = view->truncated;
  call->respond(dannan::http::Status::ok, out);
}

}  // namespace

std::optional<std::string> id_of_key(std::string_view key) {
  if (key.empty()) return "-";
  if (key.size() > longest_named_key) return std::nullopt;
  return dannan::encoding::base64url(std::span(reinterpret_cast<const uint8_t*>(key.data()), key.size()));
}

std::optional<std::string> key_of_id(std::string_view id) {
  if (id == "-") return std::string();
  if (id.empty()) return std::nullopt;
  return dannan::encoding::base64url_decode<std::string>(id, dannan::encoding::Padding::none, dannan::encoding::Strictness::canonical);
}

void add_key_routes(dannan::admin::Api& api, command::Database& database) {
  api.add(
      dannan::http::Verb::get, "/api/v1/keys", scope, [&database](std::shared_ptr<Call> call) { list_keys(database, call); },
      about("This node's keys, walked as SCAN walks them: db, match, type, limit and cursor. A page may be short, or empty, and still have a next"));
  api.add(
      dannan::http::Verb::get, "/api/v1/keys/{id}", scope, [&database](std::shared_ptr<Call> call) { one_key(database, call); },
      about("One key by its id, with the first part of its value: at most 100 elements and 64 KiB"));
}

}  // namespace mimir::admin
