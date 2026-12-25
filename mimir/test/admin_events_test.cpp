//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

// GET /api/v1/events: what a reading holds, when one is sent, how many streams
// may be open and how they end.

#include <gtest/gtest.h>

#include <boost/asio/buffer.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/read_until.hpp>
#include <boost/asio/write.hpp>
#include <chrono>
#include <memory>
#include <optional>
#include <string>

#include "mimir/admin/events.h"
#include "mimir/test/fixtures/admin_bed.h"
#include "mimir/test/fixtures/bed.h"

namespace mimir::test {
namespace {

// A client that reads a stream piece by piece. Ten real seconds without what a
// test waits for is a failure, never a pass.
class Reader {
 public:
  Reader(uint16_t port, const std::string& credential) {
    _socket.connect({boost::asio::ip::make_address("127.0.0.1"), port});
    boost::asio::write(_socket, boost::asio::buffer("GET /api/v1/events HTTP/1.1\r\nHost: x\r\nAuthorization: Bearer " + credential + "\r\n\r\n"));
  }
  // What comes up to and with `end`; "<nothing>" when it does not come.
  std::string until(const std::string& end) {
    std::optional<size_t> found;
    boost::asio::async_read_until(_socket, boost::asio::dynamic_buffer(_read), end, [&found](const boost::system::error_code& failed, size_t bytes) {
      if (!failed) found = bytes;
    });
    run();
    if (!found) return "<nothing>";
    std::string out = _read.substr(0, *found);
    _read.erase(0, *found);
    return out;
  }
  std::string reading() {
    until("event: reading\ndata: ");
    std::string out = until("\n\n");
    return out.substr(0, out.find('\n'));
  }

 private:
  void run() {
    _io.restart();
    _io.run_for(std::chrono::seconds(10));
    if (_io.stopped()) return;
    _socket.cancel();
    _io.run();
  }
  boost::asio::io_context _io;
  boost::asio::ip::tcp::socket _socket{_io};
  std::string _read;
};

struct EventsBed {
  explicit EventsBed(admin::EventLimits given = {}) : limits(given) {}
  ~EventsBed() { events->stop(); }

  admin::EventLimits limits;
  Bed bed;
  std::optional<admin::Events> events;
  AdminBed served{[this](dannan::admin::Api& api) { events.emplace(api, bed.database, served.time, served.io.get_executor(), limits); }};
};

std::string reading(const std::string& rate, int connected) {
  return R"({"operations_per_second":)" + rate + R"(,"connected_clients":)" + std::to_string(connected) + R"(,"blocked_clients":0,"catching_up":false})";
}

TEST(AdminEvents, SaysWhatTheNodeIsDoingAsItChanges) {
  EventsBed all;
  EXPECT_EQ(all.bed.run({"PING"}), "+PONG\r\n");
  Reader reader(all.served.listener.port(), "reader");
  const std::string head = reader.until("\r\n\r\n");
  EXPECT_NE(head.find("200 OK"), std::string::npos) << head;
  EXPECT_NE(head.find("text/event-stream"), std::string::npos) << head;
  // One count is no rate.
  EXPECT_EQ(reader.reading(), reading("null", 1));
  auto second = all.bed.make_session();
  for (int i = 0; i < 10; ++i) EXPECT_EQ(all.bed.run_as(second, {"PING"}), "+PONG\r\n");
  all.served.time.advance(std::chrono::seconds(2));
  EXPECT_EQ(reader.reading(), reading("5", 2));
  all.bed.database.forget(second);
  all.served.time.advance(std::chrono::seconds(1));
  EXPECT_EQ(reader.reading(), reading("0", 1));
}

TEST(AdminEvents, AQuietNodeSendsAReadingOnceAndSaysItIsThere) {
  EventsBed all;
  Reader reader(all.served.listener.port(), "reader");
  EXPECT_EQ(reader.reading(), reading("null", 0));
  all.served.time.advance(std::chrono::seconds(1));
  EXPECT_EQ(reader.reading(), reading("0", 0));
  all.served.time.advance(std::chrono::seconds(15));
  const std::string quiet = reader.until(": quiet\n\n");
  EXPECT_NE(quiet, "<nothing>");
  EXPECT_EQ(quiet.find("event:"), std::string::npos) << quiet;
}

TEST(AdminEvents, ACounterSetBackIsNoRate) {
  EventsBed all;
  EXPECT_EQ(all.bed.run({"PING"}), "+PONG\r\n");
  EXPECT_EQ(all.bed.run({"PING"}), "+PONG\r\n");
  EXPECT_EQ(all.bed.run({"PING"}), "+PONG\r\n");
  Reader reader(all.served.listener.port(), "reader");
  EXPECT_EQ(reader.reading(), reading("null", 1));
  all.served.time.advance(std::chrono::seconds(1));
  EXPECT_EQ(reader.reading(), reading("0", 1));
  EXPECT_EQ(all.bed.run({"CONFIG", "RESETSTAT"}), ok());
  all.served.time.advance(std::chrono::seconds(1));
  EXPECT_EQ(reader.reading(), reading("null", 1));
}

TEST(AdminEvents, StreamsAreCountedBySubjectAndInAll) {
  EventsBed all({3, 2});
  all.served.verifier.allow("second", {"mimir:read"});
  all.served.verifier.allow("third", {"mimir:read"});
  auto one = std::make_unique<Reader>(all.served.listener.port(), "reader");
  EXPECT_NE(one->reading(), "<nothing>");
  Reader two(all.served.listener.port(), "reader");
  EXPECT_NE(two.reading(), "<nothing>");
  const auto refused = all.served.ask("GET", "/api/v1/events", "reader");
  EXPECT_EQ(refused.result_int(), 429u);
  EXPECT_NE(refused.body().find("rate_limited"), std::string::npos) << refused.body();
  Reader three(all.served.listener.port(), "second");
  EXPECT_NE(three.reading(), "<nothing>");
  EXPECT_EQ(all.served.ask("GET", "/api/v1/events", "third").result_int(), 429u);

  // A reader that goes gives its place back once a write to it has failed.
  one.reset();
  const auto give_up = std::chrono::steady_clock::now() + std::chrono::seconds(10);
  std::string head;
  while (head.find("200 OK") == std::string::npos && std::chrono::steady_clock::now() < give_up) {
    all.served.time.advance(std::chrono::seconds(16));
    head = Reader(all.served.listener.port(), "third").until("\r\n\r\n");
  }
  EXPECT_NE(head.find("200 OK"), std::string::npos) << head;
}

TEST(AdminEvents, StopEndsEveryStreamAndTakesNoMore) {
  EventsBed all;
  Reader one(all.served.listener.port(), "reader");
  Reader two(all.served.listener.port(), "reader");
  EXPECT_NE(one.reading(), "<nothing>");
  EXPECT_NE(two.reading(), "<nothing>");
  all.events->stop();
  EXPECT_NE(one.until("0\r\n\r\n"), "<nothing>");
  EXPECT_NE(two.until("0\r\n\r\n"), "<nothing>");
  EXPECT_EQ(all.served.ask("GET", "/api/v1/events", "reader").result_int(), 503u);
}

TEST(AdminEvents, NeedsTheReadScope) {
  EventsBed all;
  EXPECT_EQ(all.served.ask("GET", "/api/v1/events").result_int(), 401u);
  EXPECT_EQ(all.served.ask("GET", "/api/v1/events", "other").result_int(), 403u);
}

}  // namespace
}  // namespace mimir::test
