//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

// A plain string key written on any replica: every replica that has the same
// writes holds the same key, whatever order they came in. The rule is that the
// key is what its writes give when replayed in stamp order, each judged at its
// own stamp; the model at the end is that sentence and nothing else.

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <optional>
#include <random>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "mimir/keyspace/merged_string.h"

namespace mimir::keyspace {
namespace {

using dannan::contract::HlcStamp;

WriteStamp at(uint64_t ms, uint8_t node = 1, uint16_t logical = 0) {
  WriteStamp stamp{HlcStamp::of(ms, logical), {}};
  stamp.node.bytes[15] = node;
  return stamp;
}

StringWrite set(WriteStamp stamp, std::string value, std::optional<uint64_t> expires_at = std::nullopt) {
  return StringWrite{.kind = StringWrite::Kind::set, .stamp = stamp, .value = std::move(value), .expires_at = expires_at};
}
StringWrite set_keeping(WriteStamp stamp, std::string value) {
  return StringWrite{.kind = StringWrite::Kind::set_keep_ttl, .stamp = stamp, .value = std::move(value)};
}
StringWrite del(WriteStamp stamp, WriteStamp seen) { return StringWrite{.kind = StringWrite::Kind::del, .stamp = stamp, .seen = seen}; }
StringWrite expire(WriteStamp stamp, uint64_t expires_at) { return StringWrite{.kind = StringWrite::Kind::expire, .stamp = stamp, .expires_at = expires_at}; }
StringWrite persist(WriteStamp stamp) { return StringWrite{.kind = StringWrite::Kind::persist, .stamp = stamp}; }

// What a client reads: the value and the expiry, or nothing.
using Seen = std::optional<std::pair<std::string, std::optional<uint64_t>>>;
Seen seen(const MergedString& key, uint64_t now_ms) {
  const auto live = key.read(now_ms);
  if (!live) return std::nullopt;
  return std::pair(std::string(live->value), live->expires_at);
}
Seen holds(std::string value, std::optional<uint64_t> expires_at = std::nullopt) { return std::pair(std::move(value), expires_at); }

// The one state `writes` give in every order of arrival.
MergedString in_every_order(const std::vector<StringWrite>& writes) {
  std::vector<size_t> order(writes.size());
  for (size_t i = 0; i < order.size(); ++i) order[i] = i;
  std::optional<MergedString> first;
  do {
    MergedString key;
    for (const size_t i : order) EXPECT_TRUE(key.apply(writes[i]));
    if (!first) first = key;
    EXPECT_EQ(key, *first) << "the state depends on the order of arrival";
  } while (std::next_permutation(order.begin(), order.end()));
  return *first;
}

TEST(KeyspaceMergedString, AKeyNeverWrittenIsNotThere) {
  const MergedString key;
  EXPECT_EQ(seen(key, 0), std::nullopt);
  EXPECT_TRUE(key.empty());
}

TEST(KeyspaceMergedString, TheNewestSetStandsAndANodeBreaksATie) {
  EXPECT_EQ(seen(in_every_order({set(at(10), "a"), set(at(11), "b")}), 20), holds("b"));
  EXPECT_EQ(seen(in_every_order({set(at(10, 1, 1), "a"), set(at(10, 1, 2), "b")}), 20), holds("b"));
  EXPECT_EQ(seen(in_every_order({set(at(10, 1), "a"), set(at(10, 2), "b")}), 20), holds("b"));
}

TEST(KeyspaceMergedString, ASetReplacesTheExpiryAndKeepTtlDoesNot) {
  EXPECT_EQ(seen(in_every_order({set(at(10), "a", 100), set(at(11), "b")}), 200), holds("b"));
  EXPECT_EQ(seen(in_every_order({set(at(10), "a", 100), set_keeping(at(11), "b")}), 50), holds("b", 100));
  EXPECT_EQ(seen(in_every_order({set(at(10), "a", 100), set_keeping(at(11), "b")}), 100), std::nullopt);
}

TEST(KeyspaceMergedString, KeepTtlOnAKeyThatHadEndedKeepsNothing) {
  EXPECT_EQ(seen(in_every_order({set(at(10), "a", 20), set_keeping(at(30), "b")}), 200), holds("b"));
}

TEST(KeyspaceMergedString, ExpiryIsReachedAtItsMillisecond) {
  const auto key = in_every_order({set(at(10), "a"), expire(at(11), 100)});
  EXPECT_EQ(seen(key, 99), holds("a", 100));
  EXPECT_EQ(seen(key, 100), std::nullopt);
}

TEST(KeyspaceMergedString, AnExpireOnAnEndedKeyDoesNothing) {
  EXPECT_EQ(seen(in_every_order({set(at(10), "a", 20), expire(at(20), 500)}), 30), std::nullopt);
  EXPECT_EQ(seen(in_every_order({set(at(10), "a", 20), persist(at(25))}), 30), std::nullopt);
}

TEST(KeyspaceMergedString, PersistTakesTheExpiryAway) { EXPECT_EQ(seen(in_every_order({set(at(10), "a", 20), persist(at(15))}), 1000), holds("a")); }

// The extension at 15 bridges the first expiry at 20; the one at 30 finds the key
// alive only because of it. Keeping only the newest EXPIRE would lose the key.
TEST(KeyspaceMergedString, ALateExtensionShowsThatTheKeyNeverEnded) {
  EXPECT_EQ(seen(in_every_order({set(at(10), "a", 20), expire(at(15), 50), expire(at(30), 90)}), 60), holds("a", 90));
  EXPECT_EQ(seen(in_every_order({set(at(10), "a", 20), expire(at(30), 90)}), 60), std::nullopt);
}

TEST(KeyspaceMergedString, ADeleteTakesWhatItsNodeHadSeenAndNoMore) {
  EXPECT_EQ(seen(in_every_order({set(at(10), "a"), del(at(20), at(10))}), 30), std::nullopt);
  EXPECT_EQ(seen(in_every_order({set(at(10), "a"), set(at(15, 2), "b"), del(at(20), at(10))}), 30), holds("b"));
  EXPECT_EQ(seen(in_every_order({set(at(10), "a"), del(at(20), at(10)), set(at(25), "b")}), 30), holds("b"));
}

TEST(KeyspaceMergedString, ADeleteThatLeavesTheKeyLeavesItsExpiry) {
  EXPECT_EQ(seen(in_every_order({set(at(10), "a", 100), set_keeping(at(15, 2), "b"), del(at(20), at(10))}), 30), holds("b", 100));
  EXPECT_EQ(seen(in_every_order({set(at(10), "a", 100), del(at(20), at(10)), set_keeping(at(25), "b")}), 200), holds("b"));
}

TEST(KeyspaceMergedString, AWriteTakenTwiceCountsOnce) {
  MergedString key;
  EXPECT_TRUE(key.apply(set(at(10), "a", 100)));
  EXPECT_TRUE(key.apply(expire(at(11), 200)));
  const MergedString once = key;
  EXPECT_TRUE(key.apply(expire(at(11), 200)));
  EXPECT_TRUE(key.apply(set(at(10), "a", 100)));
  EXPECT_EQ(key, once);
  key.merge(once);
  EXPECT_EQ(key, once);
}

TEST(KeyspaceMergedString, AnOrdinaryKeyHoldsOneWriteAndTheNewestBytes) {
  MergedString key;
  EXPECT_TRUE(key.apply(set(at(10), std::string(1000, 'a'))));
  EXPECT_TRUE(key.apply(expire(at(11), 500)));
  EXPECT_TRUE(key.apply(set(at(12), "b")));
  EXPECT_EQ(key.writes_held(), 1u);
  EXPECT_EQ(key.bytes_held(), 1u);
  // One from before the SET adds nothing.
  EXPECT_TRUE(key.apply(expire(at(11, 2), 500)));
  EXPECT_EQ(key.writes_held(), 1u);
}

TEST(KeyspaceMergedString, ADeletedValuesBytesGoAtOnce) {
  MergedString key;
  EXPECT_TRUE(key.apply(set(at(10), std::string(1000, 'a'))));
  EXPECT_TRUE(key.apply(del(at(20), at(10))));
  EXPECT_EQ(key.bytes_held(), 0u);
  EXPECT_FALSE(key.empty()) << "the delete must be kept until every replica has it";
}

TEST(KeyspaceMergedString, FoldingKeepsWhatIsReadAndFreesTheWrites) {
  MergedString key;
  EXPECT_TRUE(key.apply(set(at(10), "a", 20)));
  EXPECT_TRUE(key.apply(expire(at(15), 50)));
  EXPECT_TRUE(key.apply(expire(at(30), 90)));
  key.fold(HlcStamp::of(40, 0));
  EXPECT_EQ(key.writes_held(), 0u);
  EXPECT_EQ(seen(key, 60), holds("a", 90));
  EXPECT_EQ(seen(key, 90), std::nullopt);
  EXPECT_FALSE(key.empty()) << "an extension may still come";
}

TEST(KeyspaceMergedString, AnEndedKeyIsForgottenOnceTheSettledStampPassesItsEnd) {
  MergedString expired;
  EXPECT_TRUE(expired.apply(set(at(10), "a", 20)));
  expired.fold(HlcStamp::of(19, 9));
  EXPECT_FALSE(expired.empty());
  expired.fold(HlcStamp::of(20, 0));
  EXPECT_TRUE(expired.empty());
  EXPECT_EQ(expired.bytes_held(), 0u);

  MergedString deleted;
  EXPECT_TRUE(deleted.apply(set(at(10), "a")));
  EXPECT_TRUE(deleted.apply(del(at(20), at(10))));
  deleted.fold(HlcStamp::of(19, 0));
  EXPECT_FALSE(deleted.empty());
  deleted.fold(HlcStamp::of(20, 0));
  EXPECT_TRUE(deleted.empty());
}

// Late data is never merged blind: a write at or below the settled stamp should
// already be here, so one that is not is told to the caller, and changes nothing.
TEST(KeyspaceMergedString, AWriteFromBeforeTheSettledStampIsRefused) {
  MergedString key;
  EXPECT_TRUE(key.apply(set(at(10), "a")));
  key.fold(HlcStamp::of(20, 0));
  const MergedString before = key;
  EXPECT_FALSE(key.apply(set(at(15, 2), "late")));
  EXPECT_FALSE(key.apply(set(at(20, 2), "late")));
  EXPECT_EQ(key, before);
  key.fold(HlcStamp::of(5, 0));
  EXPECT_EQ(key, before) << "the settled stamp never goes back";
  EXPECT_TRUE(key.apply(set(at(20, 2, 1), "b")));
  EXPECT_EQ(seen(key, 30), holds("b"));
}

TEST(KeyspaceMergedString, ACopyThatHasNotFoldedMeetsOneThatHas) {
  MergedString behind;
  EXPECT_TRUE(behind.apply(set(at(10), "a")));
  EXPECT_TRUE(behind.apply(del(at(20), at(10))));
  MergedString ahead = behind;
  ahead.fold(HlcStamp::of(20, 0));
  EXPECT_TRUE(behind.apply(expire(at(25), 90)));

  MergedString one = behind;
  one.merge(ahead);
  MergedString other = ahead;
  other.merge(behind);
  EXPECT_EQ(one, other);
  EXPECT_EQ(seen(one, 30), std::nullopt);
}

TEST(KeyspaceMergedString, AWriteReadsBackAsItself) {
  const std::string binary("a\0b", 3);
  for (const auto& write :
       {set(at(10), binary), set(at(10, 2, 7), "", 99), set_keeping(at(11), "b"), del(at(20), at(10)), expire(at(12), 0), persist(at(13))}) {
    const auto bytes = encode(write);
    EXPECT_EQ(decode_string_write(bytes), write);
    // Cut short anywhere, or with a byte over, it is refused.
    for (size_t size = 0; size < bytes.size(); ++size) EXPECT_EQ(decode_string_write(std::span(bytes).first(size)), std::nullopt) << size;
    auto longer = bytes;
    longer.push_back(0);
    EXPECT_EQ(decode_string_write(longer), std::nullopt);
  }
}

TEST(KeyspaceMergedString, AWriteThatMakesNoSenseIsRefused) {
  auto bytes = encode(persist(at(13)));
  ASSERT_GT(bytes.size(), 1u);
  bytes[0] = 2;
  EXPECT_EQ(decode_string_write(bytes), std::nullopt) << "a format not known";
  bytes[0] = 1;
  bytes[1] = 5;
  EXPECT_EQ(decode_string_write(bytes), std::nullopt) << "a kind not known";
  EXPECT_EQ(decode_string_write(encode(del(at(20), at(20)))), std::nullopt) << "a delete that saw itself";
  EXPECT_EQ(decode_string_write(encode(StringWrite{.kind = StringWrite::Kind::expire, .stamp = at(10)})), std::nullopt) << "an EXPIRE that says no time";
}

// Every byte of a copy changed in turn: what is still read is a copy that would
// have been written so, and never a second spelling of another.
TEST(KeyspaceMergedString, ACopyHasOneEncoding) {
  MergedString key;
  EXPECT_TRUE(key.apply(set(at(10), "abc", 100)));
  key.fold(HlcStamp::of(12, 0));
  EXPECT_TRUE(key.apply(expire(at(15), 200)));
  EXPECT_TRUE(key.apply(set_keeping(at(16), "def")));
  EXPECT_TRUE(key.apply(del(at(20), at(10))));
  const auto bytes = key.encode();
  EXPECT_EQ(MergedString::decode(bytes), key);
  for (size_t size = 0; size < bytes.size(); ++size) EXPECT_EQ(MergedString::decode(std::span(bytes).first(size)), std::nullopt) << size;
  for (size_t i = 0; i < bytes.size(); ++i) {
    for (int value = 0; value < 256; ++value) {
      auto changed = bytes;
      changed[i] = static_cast<uint8_t>(value);
      const auto read = MergedString::decode(changed);
      if (read) {
        EXPECT_EQ(read->encode(), changed) << "byte " << i << " as " << value;
      }
    }
  }
}

// The rule itself, over every write there was.
Seen replayed(std::vector<StringWrite> writes, uint64_t now_ms) {
  std::sort(writes.begin(), writes.end(), [](const StringWrite& a, const StringWrite& b) { return a.stamp < b.stamp; });
  std::optional<std::string> value;
  WriteStamp written;
  std::optional<uint64_t> expires_at;
  const auto end_by = [&](uint64_t ms) {
    if (value && expires_at && *expires_at <= ms) value.reset();
    if (!value) expires_at.reset();
  };
  for (const auto& write : writes) {
    end_by(write.stamp.at.unix_ms());
    switch (write.kind) {
      case StringWrite::Kind::set:
        expires_at = write.expires_at;
        [[fallthrough]];
      case StringWrite::Kind::set_keep_ttl:
        value = write.value;
        written = write.stamp;
        break;
      case StringWrite::Kind::del:
        if (value && written <= write.seen) value.reset();
        break;
      case StringWrite::Kind::expire:
        if (value) expires_at = write.expires_at;
        break;
      case StringWrite::Kind::persist:
        expires_at.reset();
        break;
    }
  }
  end_by(now_ms);
  if (!value) return std::nullopt;
  return std::pair(*value, expires_at);
}

// Three replicas, each write reaching each in its own order, one of them folding
// part way through and the copies then merged: all read as the replay does.
TEST(KeyspaceMergedString, AnyHistoryReadsAsItsReplay) {
  std::mt19937 random(20261226);
  const auto pick = [&random](uint64_t below) { return static_cast<uint64_t>(random() % below); };
  for (int round = 0; round < 20000; ++round) {
    std::vector<StringWrite> writes;
    std::vector<WriteStamp> sets;
    const size_t count = 1 + pick(7);
    for (size_t i = 0; i < count; ++i) {
      // Close together, so expiries fall between writes and stamps tie but for the node.
      const WriteStamp stamp = at(10 + pick(20), static_cast<uint8_t>(i + 1));
      const uint64_t expiry = stamp.at.unix_ms() + 1 + pick(12);
      const std::string value = "v" + std::to_string(i);
      switch (pick(6)) {
        case 0:
          writes.push_back(set(stamp, value));
          break;
        case 1:
          writes.push_back(set(stamp, value, expiry));
          break;
        case 2:
          writes.push_back(set_keeping(stamp, value));
          break;
        case 3:
          writes.push_back(expire(stamp, expiry));
          break;
        case 4:
          writes.push_back(persist(stamp));
          break;
        default:
          writes.push_back(del(stamp, sets.empty() ? WriteStamp{} : sets[pick(sets.size())]));
          break;
      }
      if (writes.back().kind == StringWrite::Kind::set || writes.back().kind == StringWrite::Kind::set_keep_ttl) sets.push_back(stamp);
    }
    // A delete has seen only what was stamped before it.
    for (auto& write : writes) {
      if (write.kind == StringWrite::Kind::del && write.stamp < write.seen) write.seen = WriteStamp{};
    }

    const HlcStamp settled = HlcStamp::of(10 + pick(20), 0);
    MergedString whole;
    MergedString folding;
    MergedString left;
    MergedString right;
    std::shuffle(writes.begin(), writes.end(), random);
    for (const auto& write : writes) {
      ASSERT_TRUE(whole.apply(write));
      ASSERT_TRUE((pick(2) == 0 ? left : right).apply(write));
    }
    // The folding copy has every write up to the settled stamp before it folds.
    for (const auto& write : writes) {
      if (write.stamp.at <= settled) {
        ASSERT_TRUE(folding.apply(write));
      }
    }
    folding.fold(settled);
    for (const auto& write : writes) {
      if (write.stamp.at > settled) {
        ASSERT_TRUE(folding.apply(write));
      }
    }
    MergedString joined = left;
    joined.merge(right);
    MergedString joined_back = right;
    joined_back.merge(left);
    ASSERT_EQ(joined, whole) << "round " << round;
    ASSERT_EQ(joined_back, whole) << "round " << round;
    MergedString met = whole;
    met.merge(folding);
    ASSERT_EQ(met, folding) << "round " << round;
    MergedString folded_late = whole;
    folded_late.fold(settled);
    ASSERT_EQ(folded_late, folding) << "round " << round;

    ASSERT_EQ(MergedString::decode(whole.encode()), whole) << "round " << round;
    ASSERT_EQ(MergedString::decode(folding.encode()), folding) << "round " << round;

    // Read from the last write on: a read is never earlier than what it reads.
    for (uint64_t now = 30; now < 45; ++now) {
      const Seen expected = replayed(writes, now);
      ASSERT_EQ(seen(whole, now), expected) << "round " << round << " at " << now;
      ASSERT_EQ(seen(folding, now), expected) << "round " << round << " at " << now;
    }
  }
}

}  // namespace
}  // namespace mimir::keyspace
