//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

// A key's stored record, as another node sent it, over arbitrary bytes: it is
// read or refused, and one that is read encodes and reads back as itself.

#include <cstddef>
#include <cstdint>
#include <cstdlib>

#include "mimir/cluster/register.h"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  const auto record = mimir::cluster::decode({data, size});
  if (!record) return 0;
  const auto again = mimir::cluster::encode(*record);
  if (!again || mimir::cluster::decode(*again) != record) std::abort();
  return 0;
}
