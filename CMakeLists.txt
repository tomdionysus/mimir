#
# Mimir - The Distributed Database
#
# Copyright (C) 2026 Tom Cully <mail@tomcully.com>
# Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
#

cmake_minimum_required(VERSION 3.24)

project(mimir VERSION 0.2.3 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
# Executables at the top of the build tree: ./build/mimir_tests.
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR})
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release)
endif()

option(MIMIR_BUILD_TESTING "Build mimir_tests (GoogleTest)" OFF)
option(MIMIR_BUILD_FUZZING "Build the libFuzzer targets in mimir/fuzz; needs a clang that ships libFuzzer" OFF)
option(MIMIR_BUILD_CLIENT_TESTS "Build mimir_client_tests: hiredis against a real three-node cluster (ruling 44); needs libhiredis-dev" OFF)
option(MIMIR_ADMIN_SCREENS "Install the admin screens Tir Admin loads, built first in admin/ (tools/ci.sh admin)" OFF)
option(MIMIR_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)

# Dannan, the network layer, installed: libdannan-dev from the stack's apt
# repository, or for a sanitizer build an instrumented install made from a
# local source tree and named by CMAKE_PREFIX_PATH (tools/ci.sh does both).
# Never fetched or copied in. The version is a cache variable so a build may
# try another release of the same minor without editing this file.
set(MIMIR_DANNAN_VERSION "0.16.0" CACHE STRING "The Dannan release Mimir is built against")
# While that release is unreleased, the Dannan develop commit this tree was
# built and tested against; tools/ci.sh refuses a Dannan source tree at any
# other. Empty once Mimir builds against a released Dannan.
set(MIMIR_DANNAN_COMMIT "efd28c4f4f295a4c103c04b775402a45914468a6" CACHE STRING "The unreleased Dannan commit Mimir is built against, if any")
find_package(dannan ${MIMIR_DANNAN_VERSION} CONFIG REQUIRED)
# Dagda, the store: its DurableStore keeps the acceptors' state on disk, made
# in mimir-node's composition root alone. The first Dagda on Dannan 0.16.0 is
# 0.10.0, unreleased; until then, Dagda's develop at the commit below, built
# against the Dannan above, for integration with stores that are thrown away
# (it does not yet keep 0.16.0's slot floors across a restart).
set(MIMIR_DAGDA_VERSION "0.8.6" CACHE STRING "The Dagda release Mimir is built against")
set(MIMIR_DAGDA_COMMIT "087326d6f76d0816b0ed9e7571de0cb1d3651181" CACHE STRING "The unreleased Dagda commit Mimir is built against, if any")
find_package(dagda ${MIMIR_DAGDA_VERSION} CONFIG REQUIRED)
# Boost is the one Dannan was built with, exactly (1.92.0, from
# dannan-boost1.92-dev): its types cross Dannan's interface. Dannan's config
# has found it already; this names it for Mimir's own use of Asio.
find_package(Boost 1.92.0 EXACT CONFIG REQUIRED COMPONENTS headers HINTS "/opt/dannan/boost-1.92.0")
find_package(Threads REQUIRED)
# Scripting's interpreter: Debian's Lua 5.1 (ruling 20), the version Valkey's
# scripts are written for.
find_package(PkgConfig REQUIRED)
pkg_check_modules(LUA51 REQUIRED IMPORTED_TARGET lua5.1)
# The libraries Valkey bundles for scripts (ruling 25): Debian's cjson and
# bitop through pkg-config; cmsgpack ships only its runtime library, linked
# by name.
pkg_check_modules(LUA51_CJSON REQUIRED IMPORTED_TARGET lua5.1-cjson)
pkg_check_modules(LUA51_BITOP REQUIRED IMPORTED_TARGET lua5.1-bitop)
find_library(MIMIR_LUA51_CMSGPACK NAMES lua5.1-cmsgpack liblua5.1-cmsgpack.so.0 REQUIRED)

include(GNUInstallDirs)

add_library(mimir_warnings INTERFACE)
target_compile_options(mimir_warnings INTERFACE -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wno-sign-conversion)
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
  target_compile_options(mimir_warnings INTERFACE -Wthread-safety)
endif()
if(MIMIR_WARNINGS_AS_ERRORS)
  target_compile_options(mimir_warnings INTERFACE -Werror)
endif()

configure_file(mimir/include/mimir/version.h.in ${PROJECT_BINARY_DIR}/generated/mimir/version.h @ONLY)

add_subdirectory(mimir)
add_subdirectory(tools)

# What a package installs beside /usr/bin/mimir-node: the settings (a
# conffile, /etc/mimir when the prefix is /usr), the systemd unit and the
# manual page.
install(FILES packaging/config.yaml DESTINATION ${CMAKE_INSTALL_FULL_SYSCONFDIR}/mimir)
install(FILES packaging/mimir.service DESTINATION ${CMAKE_INSTALL_PREFIX}/lib/systemd/system)
install(FILES docs/man/mimir-node.1 DESTINATION ${CMAKE_INSTALL_MANDIR}/man1)

# The admin screens, static files with nothing to run: npm builds them before
# this, never as part of it, so no build of Mimir reaches for the network.
if(MIMIR_ADMIN_SCREENS)
  set(MIMIR_ADMIN_BUILD ${PROJECT_SOURCE_DIR}/admin/build/plugin)
  if(NOT EXISTS ${MIMIR_ADMIN_BUILD}/tir-admin.json)
    message(FATAL_ERROR "The admin screens are not built: run npm ci and npm run build in admin/ (or tools/ci.sh admin), or leave MIMIR_ADMIN_SCREENS off")
  endif()
  install(DIRECTORY ${MIMIR_ADMIN_BUILD}/ DESTINATION ${CMAKE_INSTALL_DATADIR}/mimir/admin)
endif()

if(MIMIR_BUILD_TESTING)
  find_package(GTest 1.14 CONFIG REQUIRED)
  add_subdirectory(mimir/test)
endif()

# A real client, hiredis, against real mimir-node processes: a test-only
# dependency, never linked into mimir-node (ruling 44).
if(MIMIR_BUILD_CLIENT_TESTS)
  find_package(GTest 1.14 CONFIG REQUIRED)
  pkg_check_modules(HIREDIS REQUIRED IMPORTED_TARGET hiredis)
  add_subdirectory(mimir/test/client)
endif()

if(MIMIR_BUILD_FUZZING)
  add_subdirectory(mimir/fuzz)
endif()
