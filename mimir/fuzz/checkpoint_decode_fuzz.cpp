//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

// The checkpoint's reader over arbitrary bytes: it returns a checkpoint or
// refuses, never anything else, and a checkpoint it returns encodes back to
// the same bytes.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <span>

#include "mimir/cluster/checkpoint.h"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  const std::span<const uint8_t> bytes(data, size);
  const auto checkpoint = mimir::cluster::decode_checkpoint(bytes);
  if (checkpoint) {
    const auto again = mimir::cluster::encode(*checkpoint);
    if (!std::equal(again.begin(), again.end(), bytes.begin(), bytes.end())) std::abort();
  }
  return 0;
}
