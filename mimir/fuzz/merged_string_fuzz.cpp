//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

// A merged key's writes and whole copies, as another replica sent them, over
// arbitrary bytes: read or refused, and what is read encodes to the same bytes.
// A copy folded part way is still one that would be read.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <span>

#include "mimir/keyspace/merged_string.h"

using mimir::keyspace::MergedString;

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  if (size == 0) return 0;
  const std::span<const uint8_t> bytes(data + 1, size - 1);
  if (data[0] % 2 == 0) {
    const auto write = mimir::keyspace::decode_string_write(bytes);
    if (!write) return 0;
    if (!std::ranges::equal(mimir::keyspace::encode(*write), bytes)) std::abort();
    MergedString key;
    if (key.apply(*write) && MergedString::decode(key.encode()) != key) std::abort();
    return 0;
  }
  const auto key = MergedString::decode(bytes);
  if (!key) return 0;
  if (!std::ranges::equal(key->encode(), bytes)) std::abort();
  key->read(0);
  MergedString folded = *key;
  folded.fold(dannan::contract::HlcStamp{key->writes_held() * 0x10000});
  if (MergedString::decode(folded.encode()) != folded) std::abort();
  return 0;
}
