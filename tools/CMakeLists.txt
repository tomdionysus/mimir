#
# Mimir - The Distributed Database
#
# Copyright (C) 2026 Tom Cully <mail@tomcully.com>
# Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
#

# mimir-node: a node that serves RESP.
add_executable(mimir-node mimir_node.cpp)
# Dagda for the acceptors' durable store, made here alone.
target_link_libraries(mimir-node PRIVATE mimir dagda::dagda mimir_warnings)
install(TARGETS mimir-node RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
