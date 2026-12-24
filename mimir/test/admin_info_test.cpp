//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

// GET /api/v1/info: INFO's sections as JSON, from the values INFO's text is
// rendered from.

#include <gtest/gtest.h>

#include <string>

#include "dannan/json/json.h"
#include "mimir/admin/info_routes.h"
#include "mimir/command/info.h"
#include "mimir/test/fixtures/admin_bed.h"
#include "mimir/test/fixtures/bed.h"
#include "mimir/version.h"

namespace mimir::test {
namespace {

namespace json = dannan::json;
using command::Info;

TEST(AdminInfo, EachKindOfFigureHasItsJson) {
  Info info;
  info.sections.push_back({"Commandstats",
                           {{"count", uint64_t{18446744073709551615u}},
                            {"rate", Info::Decimal{12.3456, 2}},
                            {"word", std::string("a \"b\"")},
                            {"fields", Info::Fields{{"calls", uint64_t{1}}, {"each", Info::Decimal{0.5, 2}}, {"name", std::string("x")}}},
                            {"numbers", Info::Numbers{3, 5}},
                            {"no_fields", Info::Fields{}},
                            {"no_numbers", Info::Numbers{}}}});
  info.sections.push_back({"Keyspace", {}});
  const json::object expected{{"commandstats", json::object{{"count", uint64_t{18446744073709551615u}},
                                                            {"rate", 12.35},
                                                            {"word", "a \"b\""},
                                                            {"fields", json::object{{"calls", uint64_t{1}}, {"each", 0.5}, {"name", "x"}}},
                                                            {"numbers", json::array{uint64_t{3}, uint64_t{5}}},
                                                            {"no_fields", json::object{}},
                                                            {"no_numbers", json::array{}}}},
                              {"keyspace", json::object{}}};
  EXPECT_EQ(admin::info_json(info), expected);
}

TEST(AdminInfo, AnswersEverySectionToAReader) {
  Bed bed;
  EXPECT_EQ(bed.run({"SET", "k", "v"}), ok());
  EXPECT_EQ(bed.run({"GET", "k"}), bulk("v"));
  AdminBed served([&bed](dannan::admin::Api& api) { admin::add_info_routes(api, bed.database); });
  const auto answer = served.ask("GET", "/api/v1/info", "reader");
  ASSERT_EQ(answer.result_int(), 200u) << answer.body();
  const auto parsed = json::parse(answer.body());
  ASSERT_TRUE(parsed && parsed->is_object()) << answer.body();
  const auto& body = parsed->as_object();
  for (const char* section : {"server", "clients", "memory", "persistence", "stats", "replication", "commandstats", "errorstats", "latencystats", "keyspace"})
    ASSERT_TRUE(body.contains(section) && body.at(section).is_object()) << section;
  EXPECT_EQ(body.at("server").as_object().at("mimir_version"), json::value(std::string(mimir::version)));
  EXPECT_EQ(body.at("stats").as_object().at("keyspace_hits").to_number<uint64_t>(), 1u);
  EXPECT_EQ(body.at("keyspace").as_object().at("db0").as_object().at("keys").to_number<uint64_t>(), 1u);
  EXPECT_TRUE(body.at("commandstats").as_object().contains("cmdstat_set"));
}

TEST(AdminInfo, NeedsTheReadScope) {
  Bed bed;
  AdminBed served([&bed](dannan::admin::Api& api) { admin::add_info_routes(api, bed.database); });
  EXPECT_EQ(served.ask("GET", "/api/v1/info").result_int(), 401u);
  EXPECT_EQ(served.ask("GET", "/api/v1/info", "nobody").result_int(), 401u);
  EXPECT_EQ(served.ask("GET", "/api/v1/info", "other").result_int(), 403u);
}

}  // namespace
}  // namespace mimir::test
