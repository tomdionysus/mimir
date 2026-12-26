#
# Mimir - The Distributed Database
#
# Copyright (C) 2026 Tom Cully <mail@tomcully.com>
# Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
#

add_executable(mimir_tests
  cluster_durable_test.cpp
  cluster_limits_test.cpp
  cluster_recovery_test.cpp
  cluster_register_test.cpp
  cluster_sim_test.cpp
  cluster_space_test.cpp
  cluster_store_test.cpp
  command_acl_test.cpp
  command_agreement_test.cpp
  command_applied_once_test.cpp
  command_bitmaps_test.cpp
  command_blocking_test.cpp
  command_databases_test.cpp
  command_dump_test.cpp
  command_functions_test.cpp
  command_generic_test.cpp
  command_geo_test.cpp
  command_hashes_test.cpp
  command_hyperloglog_test.cpp
  command_introspection_test.cpp
  command_lcs_test.cpp
  command_lists_test.cpp
  command_notifications_test.cpp
  command_pubsub_test.cpp
  command_scan_test.cpp
  command_scripting_test.cpp
  command_server_test.cpp
  command_sets_test.cpp
  command_sort_test.cpp
  command_standing_test.cpp
  command_stream_groups_test.cpp
  command_streams_test.cpp
  command_tracking_test.cpp
  command_strings_test.cpp
  command_transactions_test.cpp
  command_zsets_test.cpp
  differential_test.cpp
  ioc_check_test.cpp
  keyspace_keyspace_test.cpp
  keyspace_merged_string_test.cpp
  keyspace_rdb_test.cpp
  keyspace_slot_test.cpp
  resp_parser_test.cpp
  resp_reply_test.cpp
  server_test.cpp
  version_test.cpp
)
target_link_libraries(mimir_tests PRIVATE mimir dagda::dagda dannan::sim_checkers GTest::gtest_main mimir_warnings)
# Dannan's fixtures write only inside Mimir's build tree.
target_compile_definitions(mimir_tests PRIVATE DANNAN_TEST_TEMP_ROOT="${PROJECT_BINARY_DIR}/test-tmp"
                                                MIMIR_SOURCE_DIR="${PROJECT_SOURCE_DIR}")

# The adapter onto Dannan's second contract and Dagda's version 10, whose headers the pinned releases do not have. Until
# Mimir is built against releases that do, it is a program of its own, given where those headers are; Mimir does not link it.
set(MIMIR_CONTRACT_INCLUDES "" CACHE STRING "Directories holding the new contracts' dannan/ and dagda/ headers; empty leaves their adapter out")
if(MIMIR_CONTRACT_INCLUDES)
  add_executable(mimir_contract_tests cluster_standing_test.cpp ${PROJECT_SOURCE_DIR}/mimir/cluster/cluster_standing.cpp)
  target_include_directories(mimir_contract_tests BEFORE PRIVATE ${PROJECT_SOURCE_DIR} ${MIMIR_CONTRACT_INCLUDES})
  target_link_libraries(mimir_contract_tests PRIVATE dagda::dagda dannan::dannan GTest::gtest_main mimir_warnings)
endif()
