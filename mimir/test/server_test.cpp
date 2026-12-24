//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

// The server over a real socket on loopback, from the protocol's
// specification: a request gets its reply, pipelined requests get theirs in
// order, a protocol error is answered and the connection closed, and QUIT
// closes after its reply.

#include "mimir/server/server.h"

#include <gtest/gtest.h>
#include <sys/socket.h>
#include <sys/time.h>

#include <boost/asio/executor_work_guard.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/read.hpp>
#include <boost/asio/write.hpp>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <ostream>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "dannan/listen/listener.h"
#include "dannan/test/fixtures/crypto_fakes.h"
#include "dannan/test/fixtures/stepped_time.h"
#include "mimir/test/fixtures/bed.h"

namespace mimir::server {
namespace {

namespace asio = boost::asio;

// The bed's clock: a SteppedTime that tells the test, by a condition, when
// the server reads it or begins a watch on it, so a test steps the clock only
// once a wait has been parked, with nothing polled.
// Only the Server is given it, and only park() reads it, once the wait is
// parked: were the database or the agreements handed it, the first read
// would no longer mean parked.
class TellingTime final : public dannan::contract::TimeSource {
 public:
  explicit TellingTime(dannan::test::SteppedTime& time) : _time(time) {}

  dannan::contract::TimePoint now() const noexcept override {
    tell(_reads);
    return _time.now();
  }
  std::chrono::milliseconds wake_within(std::chrono::milliseconds remaining) const noexcept override { return _time.wake_within(remaining); }
  uint64_t watch(std::function<void()> moved) const override {
    const auto id = _time.watch(std::move(moved));
    tell(_watches);
    return id;
  }
  void unwatch(uint64_t id) const noexcept override { _time.unwatch(id); }

  // Whether the clock has been read, or watched, `n` times within five
  // seconds.
  bool read(size_t n) const { return reached(_reads, n); }
  bool watched(size_t n) const { return reached(_watches, n); }

 private:
  void tell(size_t& count) const {
    {
      std::lock_guard lock(_mutex);
      ++count;
    }
    _changed.notify_all();
  }
  bool reached(const size_t& count, size_t n) const {
    std::unique_lock lock(_mutex);
    return _changed.wait_for(lock, std::chrono::seconds(5), [&] { return count >= n; });
  }

  dannan::test::SteppedTime& _time;
  mutable std::mutex _mutex;
  mutable std::condition_variable _changed;
  mutable size_t _reads = 0;
  mutable size_t _watches = 0;
};

struct ServerBed {
  dannan::test::SteppedWall wall;
  asio::io_context io;
  // Every write commits by agreement, on an in-process cluster of one run on
  // the server's own io thread.
  dannan::test::SteppedTime stepped;
  TellingTime time{stepped};
  std::shared_ptr<test::LocalAgreements> agreements = std::make_shared<test::LocalAgreements>(io);
  dannan::contract::SteadyTimeSource steady;
  dannan::test::SeededEntropy entropy{1};
  command::Database database{wall, test::Bed::settings_with(agreements, steady, entropy)};
  asio::executor_work_guard<asio::io_context::executor_type> work{io.get_executor()};
  std::shared_ptr<dannan::status::LogSink> quiet = std::make_shared<dannan::status::NullSink>();
  std::shared_ptr<Server> server = std::make_shared<Server>(io, database, time, dannan::status::ScopedLogger(quiet, "server"));
  dannan::listen::StreamListener listener{io, loopback(), &steady};

  static dannan::listen::ListenerConfig loopback() {
    dannan::listen::ListenerConfig config;
    config.name = "resp";
    config.host = "127.0.0.1";
    return config;
  }
  std::thread thread;

  ServerBed() {
    listener.start(io.get_executor(), [s = server](std::shared_ptr<dannan::listen::Stream> stream) { s->serve(std::move(stream)); });
    thread = std::thread([this] { io.run(); });
  }
  ~ServerBed() {
    listener.stop();
    // Every connection finishes before the executor stops, or a connection
    // and its stream, holding each other, are never freed.
    server->close_all();
    wait_until([&] { return server->counters().open == 0; });
    work.reset();
    io.stop();
    thread.join();
  }
  // Polls the server thread's progress: a socket's close is not steppable time.
  template <typename Done>
  static bool wait_until(Done done) {
    for (int i = 0; i < 5000 && !done(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    return done();
  }
};

// A client whose every read gives up after five seconds. The wait is asio's
// own: a socket receive timeout does not bound asio's blocking read, which
// polls again without limit when the timeout fires, so a reply shorter than
// expected would hang the suite instead of failing the test.
struct Client {
  asio::io_context io;
  asio::ip::tcp::socket socket{io};

  explicit Client(uint16_t port) { socket.connect(asio::ip::tcp::endpoint(asio::ip::make_address("127.0.0.1"), port)); }
  void send(const std::string& bytes) { asio::write(socket, asio::buffer(bytes)); }
  std::string read(size_t bytes) {
    std::string out(bytes, '\0');
    size_t got = 0;
    asio::async_read(socket, asio::buffer(out), [&](const boost::system::error_code&, size_t n) { got = n; });
    finish_within_deadline();
    out.resize(got);
    return out;
  }
  void finish_within_deadline() {
    io.restart();
    io.run_for(std::chrono::seconds(5));
    if (!io.stopped()) {
      socket.cancel();
      io.restart();
      io.run();
    }
  }
  // One line, its CRLF included.
  std::string line() {
    std::string out;
    while (out.size() < 2 || out.compare(out.size() - 2, 2, "\r\n") != 0) {
      const std::string got = read(1);
      if (got.empty()) return out;
      out += got;
    }
    return out;
  }
  // Everything until the server closes.
  std::string read_to_end() {
    std::string out;
    char chunk[4096];
    for (;;) {
      boost::system::error_code error = asio::error::operation_aborted;
      size_t got = 0;
      socket.async_read_some(asio::buffer(chunk), [&](const boost::system::error_code& e, size_t n) {
        error = e;
        got = n;
      });
      finish_within_deadline();
      out.append(chunk, got);
      if (error) return out;
    }
  }
};

TEST(Server, ARequestGetsItsReply) {
  ServerBed bed;
  Client client(bed.listener.port());
  client.send("*1\r\n$4\r\nPING\r\n");
  EXPECT_EQ(client.read(7), "+PONG\r\n");
  client.send("SET k v\r\n");
  EXPECT_EQ(client.read(5), "+OK\r\n");
  client.send("*2\r\n$3\r\nGET\r\n$1\r\nk\r\n");
  EXPECT_EQ(client.read(7), "$1\r\nv\r\n");
}

TEST(Server, PipelinedRequestsAreAnsweredInOrder) {
  ServerBed bed;
  Client client(bed.listener.port());
  std::string requests;
  std::string expected;
  for (int i = 0; i < 100; ++i) {
    requests += "INCR n\r\n";
    expected += ":" + std::to_string(i + 1) + "\r\n";
  }
  client.send(requests);
  EXPECT_EQ(client.read(expected.size()), expected);
}

TEST(Server, AProtocolErrorIsAnsweredAndTheConnectionClosed) {
  ServerBed bed;
  Client client(bed.listener.port());
  client.send("PING\r\n*1\r\n$x\r\nPING\r\n");
  EXPECT_EQ(client.read_to_end(), "+PONG\r\n-ERR Protocol error: invalid bulk length\r\n");
  EXPECT_EQ(bed.server->counters().protocol_errors, 1u);
}

// INFO counts a protocol error as an error reply of no command.
TEST(Server, AProtocolErrorIsCountedAsAnErrorOfNoCommand) {
  ServerBed bed;
  Client broken(bed.listener.port());
  broken.send("*1\r\n$x\r\n");
  EXPECT_EQ(broken.read_to_end(), "-ERR Protocol error: invalid bulk length\r\n");
  Client client(bed.listener.port());
  client.send("INFO commandstats errorstats stats\r\nQUIT\r\n");
  const std::string info = client.read_to_end();
  EXPECT_NE(info.find("errorstat_ERR:count=1\r\n"), std::string::npos) << info;
  EXPECT_NE(info.find("total_error_replies:1\r\n"), std::string::npos) << info;
  EXPECT_EQ(info.find("cmdstat_"), std::string::npos) << info;
}

// A pipeline's run of writes to one key (m4-write-rate 3.3) is answered in
// the pipeline's order, and what follows the run runs after it.
TEST(Server, APipelinedRunOfWritesIsAnsweredInOrder) {
  ServerBed bed;
  Client client(bed.listener.port());
  std::string sent;
  std::string want;
  for (int i = 1; i <= 64; ++i) {
    sent += "INCR n\r\n";
    want += ":" + std::to_string(i) + "\r\n";
  }
  sent += "GET n\r\nINCR m\r\nINCR n\r\nINCR n\r\n";
  want += "$2\r\n64\r\n:1\r\n:65\r\n:66\r\n";
  client.send(sent);
  EXPECT_EQ(client.read(want.size()), want);
  EXPECT_EQ(bed.server->counters().commands, 68u);
}

// A protocol error behind a run is answered after the run's replies.
TEST(Server, AProtocolErrorBehindARunIsAnsweredAfterIt) {
  ServerBed bed;
  Client client(bed.listener.port());
  client.send("INCR n\r\nINCR n\r\nINCR n\r\n*1\r\n$x\r\nPING\r\n");
  EXPECT_EQ(client.read_to_end(), ":1\r\n:2\r\n:3\r\n-ERR Protocol error: invalid bulk length\r\n");
}

TEST(Server, QuitClosesAfterItsReplyAndIgnoresWhatFollows) {
  ServerBed bed;
  Client client(bed.listener.port());
  client.send("PING\r\nQUIT\r\nPING\r\n");
  EXPECT_EQ(client.read_to_end(), "+PONG\r\n+OK\r\n");
}

TEST(Server, ABlockedClientIsWokenByAnotherAndItsPipelineWaitsBehindIt) {
  ServerBed bed;
  Client waiting(bed.listener.port());
  Client pushing(bed.listener.port());
  // The PING behind the BLPOP is answered only after the BLPOP is.
  waiting.send("BLPOP jobs 0\r\nPING\r\n");
  // Wait for the BLPOP to be parked: an event, not a time.
  for (int i = 0; i < 100000 && bed.database.waiting() == 0; ++i) std::this_thread::yield();
  ASSERT_EQ(bed.database.waiting(), 1u);
  pushing.send("RPUSH jobs work\r\n");
  EXPECT_EQ(pushing.read(4), ":1\r\n");
  const std::string expected = "*2\r\n$4\r\njobs\r\n$4\r\nwork\r\n+PONG\r\n";
  EXPECT_EQ(waiting.read(expected.size()), expected);
}

TEST(Server, AClientThatLeavesWhileBlockedTakesNothing) {
  ServerBed bed;
  {
    Client gone(bed.listener.port());
    gone.send("BLPOP jobs 0\r\n");
    for (int i = 0; i < 100000 && bed.database.waiting() == 0; ++i) std::this_thread::yield();
    ASSERT_EQ(bed.database.waiting(), 1u);
  }
  // The close is seen and the wait withdrawn: an event, waited on.
  for (int i = 0; i < 1000000 && bed.database.waiting() != 0; ++i) std::this_thread::yield();
  ASSERT_EQ(bed.database.waiting(), 0u);
  Client pushing(bed.listener.port());
  pushing.send("RPUSH jobs work\r\nLLEN jobs\r\n");
  EXPECT_EQ(pushing.read(8), ":1\r\n:1\r\n");
}

TEST(Server, ASubscriberHearsItsConfirmationThenEveryMessageInOrder) {
  ServerBed bed;
  Client subscriber(bed.listener.port());
  Client publisher(bed.listener.port());
  // A reply already owed goes before the confirmation behind it.
  subscriber.send("PING\r\nSUBSCRIBE news\r\n");
  const std::string confirmed = "+PONG\r\n*3\r\n$9\r\nsubscribe\r\n$4\r\nnews\r\n:1\r\n";
  EXPECT_EQ(subscriber.read(confirmed.size()), confirmed);
  publisher.send("PUBLISH news one\r\nPUBLISH news two\r\n");
  EXPECT_EQ(publisher.read(8), ":1\r\n:1\r\n");
  const std::string messages = "*3\r\n$7\r\nmessage\r\n$4\r\nnews\r\n$3\r\none\r\n*3\r\n$7\r\nmessage\r\n$4\r\nnews\r\n$3\r\ntwo\r\n";
  EXPECT_EQ(subscriber.read(messages.size()), messages);
}

// A connection lives while its stream is unfinished; shutdown closes them all,
// so none outlives the executor (found by LeakSanitizer in hosted CI: three
// connections left open at a test's end were never freed).
TEST(Server, CloseAllFinishesEveryConnection) {
  ServerBed bed;
  Client a(bed.listener.port());
  Client b(bed.listener.port());
  a.send("PING\r\n");
  b.send("PING\r\n");
  EXPECT_EQ(a.read(7), "+PONG\r\n");
  EXPECT_EQ(b.read(7), "+PONG\r\n");
  EXPECT_EQ(bed.server->counters().open, 2u);
  bed.server->close_all();
  EXPECT_TRUE(ServerBed::wait_until([&] { return bed.server->counters().open == 0; }));
  EXPECT_EQ(a.read_to_end(), "");
  EXPECT_EQ(b.read_to_end(), "");
}

TEST(Server, ConnectionsShareOneKeyspaceAndHaveTheirOwnIds) {
  ServerBed bed;
  Client a(bed.listener.port());
  Client b(bed.listener.port());
  a.send("SET shared 1\r\nCLIENT ID\r\n");
  const std::string first = a.read(5 + 4);
  b.send("GET shared\r\nCLIENT ID\r\n");
  const std::string second = b.read(7 + 4);
  EXPECT_EQ(second.substr(0, 7), "$1\r\n1\r\n");
  EXPECT_NE(first.substr(5), second.substr(7));
}

// MIGRATE between two nodes, as Valkey 8.1.1 answers it (probed): the key
// moves with its life, a target's refusal is relayed, the connection waits
// with its pipeline behind it, and the source is held by none of it.
TEST(Server, MigrateMovesKeysToAnotherServer) {
  ServerBed source;
  ServerBed target;
  const std::string port = std::to_string(target.listener.port());
  Client s(source.listener.port());
  Client t(target.listener.port());
  const auto ask = [](Client& c, const std::string& line, const std::string& reply) {
    c.send(line + "\r\n");
    EXPECT_EQ(c.read(reply.size()), reply) << line;
  };
  ask(s, "SET k v PX 100000", "+OK\r\n");
  // The pipeline after MIGRATE waits for it, and is answered after it.
  ask(s, "MIGRATE 127.0.0.1 " + port + " k 0 1000\r\nEXISTS k", "+OK\r\n:0\r\n");
  ask(t, "GET k", "$1\r\nv\r\n");
  // Its whole life: both nodes' clocks are stepped, and have not moved.
  ask(t, "PTTL k", ":100000\r\n");
  ask(s, "MIGRATE 127.0.0.1 " + port + " k 0 1000", "+NOKEY\r\n");
  ask(s, "SET k w", "+OK\r\n");
  ask(s, "MIGRATE 127.0.0.1 " + port + " k 0 1000", "-ERR Target instance replied with error: BUSYKEY Target key name already exists.\r\n");
  ask(s, "EXISTS k", ":1\r\n");
  ask(s, "MIGRATE 127.0.0.1 " + port + " k 0 1000 COPY REPLACE", "+OK\r\n");
  ask(s, "EXISTS k", ":1\r\n");
  ask(t, "GET k", "$1\r\nw\r\n");
  ask(s, "RPUSH l a b", ":2\r\n");
  ask(s, "MIGRATE 127.0.0.1 " + port + " \"\" 0 1000 REPLACE KEYS l k nosuch", "+OK\r\n");
  ask(s, "EXISTS l k", ":0\r\n");
  ask(t, "LRANGE l 0 -1", "*2\r\n$1\r\na\r\n$1\r\nb\r\n");
  ask(s, "SET k x", "+OK\r\n");
  ask(s, "MIGRATE 127.0.0.1 " + port + " k 16 1000", "-ERR Target instance replied with error: ERR DB index is out of range\r\n");
  ask(s, "EXISTS k", ":1\r\n");
}

// CLIENT REPLY SKIP drops the reply of the next command, though MIGRATE's
// comes only once its target has answered, and drops no other.
TEST(Server, ASkippedMigrateIsNotAnswered) {
  ServerBed source;
  ServerBed target;
  Client s(source.listener.port());
  s.send("SET k v\r\nCLIENT REPLY SKIP\r\nMIGRATE 127.0.0.1 " + std::to_string(target.listener.port()) + " k 0 1000\r\nEXISTS k\r\n");
  EXPECT_EQ(s.read(9), "+OK\r\n:0\r\n");
}

TEST(Server, MigrateToNoServerIsAnIoError) {
  ServerBed source;
  Client s(source.listener.port());
  s.send("SET k v\r\n");
  EXPECT_EQ(s.read(5), "+OK\r\n");
  // Port 1 on loopback refuses.
  s.send("MIGRATE 127.0.0.1 1 k 0 500\r\nEXISTS k\r\n");
  const std::string expected = "-IOERR error or timeout writing to target instance\r\n:1\r\n";
  EXPECT_EQ(s.read(expected.size()), expected);
  s.send("MIGRATE 127.0.0.1 notaport k 0 500\r\n");
  const std::string bad = "-IOERR error or timeout writing to target instance\r\n";
  EXPECT_EQ(s.read(bad.size()), bad);
  // In a transaction it cannot wait for its target.
  s.send("MULTI\r\nMIGRATE 127.0.0.1 1 k 0 500\r\nEXEC\r\n");
  const std::string transaction = "+OK\r\n+QUEUED\r\n*1\r\n-ERR MIGRATE cannot run inside a transaction or a script on Mimir\r\n";
  EXPECT_EQ(s.read(transaction.size()), transaction);
}

// A target that answers `answer` to whatever it is sent, then closes at once
// or holds the connection until the source closes it.
struct FakeTarget {
  asio::io_context io;
  asio::ip::tcp::acceptor acceptor{io, asio::ip::tcp::endpoint(asio::ip::make_address("127.0.0.1"), 0)};
  std::thread thread;

  FakeTarget(std::string answer, bool close) {
    thread = std::thread([this, answer = std::move(answer), close] {
      asio::ip::tcp::socket socket(io);
      acceptor.accept(socket);
      boost::system::error_code error;
      if (!answer.empty()) asio::write(socket, asio::buffer(answer), error);
      if (close) return;
      char chunk[4096];
      while (!error) socket.read_some(asio::buffer(chunk), error);
    });
  }
  ~FakeTarget() { thread.join(); }
  std::string port() const { return std::to_string(acceptor.local_endpoint().port()); }
};

// A target that closes, says nothing in time, or answers what is not RESP:
// the read failed, and the key stays here.
TEST(Server, MigrateWhoseTargetCannotBeReadKeepsTheKey) {
  ServerBed source;
  Client s(source.listener.port());
  s.send("SET k v\r\n");
  EXPECT_EQ(s.read(5), "+OK\r\n");
  const std::string failed = "-IOERR error or timeout reading to target instance\r\n:1\r\n";
  for (const auto& [answer, close] : std::vector<std::pair<std::string, bool>>{{"", true}, {"", false}, {"?what\r\n", false}}) {
    FakeTarget target(answer, close);
    s.send("MIGRATE 127.0.0.1 " + target.port() + " k 0 200\r\nEXISTS k\r\n");
    EXPECT_EQ(s.read(failed.size()), failed) << "answer '" << answer << "' close " << close;
  }
}

// MIGRATE's AUTH and AUTH2 go first, and a target that refuses them is
// relayed: this one takes no password in clear (ruling 28).
TEST(Server, MigrateAuthenticatesFirst) {
  ServerBed source;
  ServerBed target;
  const std::string port = std::to_string(target.listener.port());
  Client s(source.listener.port());
  s.send("SET k v\r\n");
  EXPECT_EQ(s.read(5), "+OK\r\n");
  const std::string refused =
      "-ERR Target instance replied with error: ERR AUTH needs a TLS connection on this server: a password is never taken in clear (auth.plaintext is "
      "off)\r\n:1\r\n";
  s.send("MIGRATE 127.0.0.1 " + port + " k 0 1000 AUTH secret\r\nEXISTS k\r\n");
  EXPECT_EQ(s.read(refused.size()), refused);
  s.send("MIGRATE 127.0.0.1 " + port + " k 0 1000 AUTH2 default secret\r\nEXISTS k\r\n");
  EXPECT_EQ(s.read(refused.size()), refused);
}

// A blocking command whose time runs out gets the timeout's reply, then its
// pipeline runs.
TEST(Server, ABlockedClientWhoseTimeRunsOutIsAnsweredNull) {
  ServerBed bed;
  Client waiting(bed.listener.port());
  waiting.send("BLPOP jobs 0.05\r\nPING\r\n");
  ASSERT_TRUE(bed.time.watched(1));
  bed.stepped.advance(std::chrono::milliseconds(50));
  EXPECT_EQ(waiting.read(12), "*-1\r\n+PONG\r\n");
}

// A blocking form, its timeout given as the command takes it.
struct Blocking {
  std::string name;
  // Its timeout is in milliseconds (the streams' BLOCK), not seconds.
  bool in_ms = false;
  // Asked of a node that is catching up.
  bool catching_up = false;
  std::string setup, setup_reply;
  std::function<std::string(const std::string& timeout)> block;
  std::string wake, wake_reply;
};

std::vector<Blocking> blocking_forms() {
  return {
      {"BLPOP", false, false, "", "", [](const std::string& t) { return "BLPOP jobs " + t + "\r\n"; }, "RPUSH jobs x\r\n", ":1\r\n"},
      {"XREADGROUP", true, false, "XGROUP CREATE s g $ MKSTREAM\r\n", "+OK\r\n",
       [](const std::string& t) { return "XREADGROUP GROUP g c BLOCK " + t + " STREAMS s >\r\n"; }, "XADD s 1-1 f v\r\n", "$3\r\n1-1\r\n"},
      {"XREAD", true, true, "", "", [](const std::string& t) { return "XREAD BLOCK " + t + " STREAMS s $\r\n"; }, "XADD s 1-1 f v\r\n", "$3\r\n1-1\r\n"},
  };
}

// Whether a client parked by `form` for `timeout` is still parked once `step`
// of time has passed: a write it waits on then wakes it with what it waited
// for, where one whose time ran out was answered null. `armed` says whether
// the timeout is one the clock can reach, so the test steps only once its
// watch has begun.
void parked_after(const Blocking& form, const std::string& timeout, bool armed, std::chrono::steady_clock::duration step, bool still_parked) {
  ServerBed bed;
  bed.agreements->votes = !form.catching_up;
  Client waiting(bed.listener.port());
  Client writing(bed.listener.port());
  if (!form.setup.empty()) {
    writing.send(form.setup);
    ASSERT_EQ(writing.read(form.setup_reply.size()), form.setup_reply);
  }
  waiting.send(form.block(timeout));
  // park() reads the clock once the wait is parked, and an armed timeout then
  // watches it.
  ASSERT_TRUE(armed ? bed.time.watched(1) : bed.time.read(1));
  ASSERT_EQ(bed.stepped.watchers(), armed ? 1u : 0u);
  bed.stepped.advance(step);
  if (!still_parked) {
    EXPECT_EQ(waiting.line(), "*-1\r\n");
    return;
  }
  writing.send(form.wake);
  EXPECT_EQ(writing.read(form.wake_reply.size()), form.wake_reply);
  const std::string first = waiting.line();
  EXPECT_TRUE(first == "*1\r\n" || first == "*2\r\n") << "answered " << first << " when it should still have been waiting";
}

constexpr auto a_day = std::chrono::hours(24);

// A timeout as large as Valkey accepts, or past what the steady clock can
// count from now, never runs out; one just inside it is counted, and is still
// far off a year later.
TEST(Server, ATimeoutPastWhatTheClockCanCountNeverRunsOut) {
  for (const auto& form : blocking_forms()) {
    SCOPED_TRACE(form.name);
    {
      SCOPED_TRACE("the largest timeout accepted");
      parked_after(form, form.in_ms ? "9223372036854775807" : "9223372036854775", false, 365 * a_day, true);
    }
    // The bed's clock reads as the steady clock does, so its reach is about
    // the same in every bed; a second's slack keeps each case on its side.
    dannan::test::SteppedTime probe;
    const auto reach = std::chrono::duration_cast<std::chrono::seconds>(dannan::contract::TimePoint::max() - probe.now()).count();
    const auto as_given = [&](long long seconds) { return std::to_string(form.in_ms ? seconds * 1000 : seconds); };
    {
      SCOPED_TRACE("at the clock's reach");
      parked_after(form, as_given(reach), false, 365 * a_day, true);
    }
    {
      SCOPED_TRACE("just inside the clock's reach");
      parked_after(form, as_given(reach - 2), true, 365 * a_day, true);
    }
  }
}

// A long timeout is counted in full: 400 days wait 400 days.
TEST(Server, ALongTimeoutRunsItsFullLength) {
  const auto days = std::to_string(400LL * 86400);
  for (const auto& form : blocking_forms()) {
    SCOPED_TRACE(form.name);
    const std::string timeout = form.in_ms ? days + "000" : days;
    parked_after(form, timeout, true, 399 * a_day, true);
    parked_after(form, timeout, true, 401 * a_day, false);
  }
}

// CLIENT REPLY SKIP is not spent on a command CLIENT PAUSE holds: its reply
// is dropped when it runs, and the next one's is not.
TEST(Server, ASkippedWriteHeldByAPauseIsNotAnswered) {
  ServerBed bed;
  Client pausing(bed.listener.port());
  Client writer(bed.listener.port());
  const auto held = [&] { return ServerBed::wait_until([&] { return bed.database.waiting() == 1; }); };
  // Alone, then first of a run of writes to one key.
  for (const auto& [writes, replies] :
       std::vector<std::pair<std::string, std::string>>{{"SET k a\r\n", "$1\r\na\r\n"}, {"SET k b\r\nSET k c\r\n", "+OK\r\n$1\r\nc\r\n"}}) {
    SCOPED_TRACE(writes);
    pausing.send("CLIENT PAUSE 100000 WRITE\r\n");
    ASSERT_EQ(pausing.read(5), "+OK\r\n");
    writer.send("CLIENT REPLY SKIP\r\n" + writes + "GET k\r\n");
    ASSERT_TRUE(held());
    pausing.send("CLIENT UNPAUSE\r\n");
    ASSERT_EQ(pausing.read(5), "+OK\r\n");
    EXPECT_EQ(writer.read(replies.size()), replies);
  }
}

// A write CLIENT PAUSE holds runs when the pause ends, its pipeline after it.
TEST(Server, AWriteHeldByAPauseRunsWhenItEnds) {
  ServerBed bed;
  Client pausing(bed.listener.port());
  Client writing(bed.listener.port());
  pausing.send("CLIENT PAUSE 100000 WRITE\r\n");
  EXPECT_EQ(pausing.read(5), "+OK\r\n");
  writing.send("SET k v\r\nPING\r\n");
  for (int i = 0; i < 100000 && bed.database.waiting() == 0; ++i) std::this_thread::yield();
  ASSERT_EQ(bed.database.waiting(), 1u);
  pausing.send("CLIENT UNPAUSE\r\n");
  EXPECT_EQ(pausing.read(5), "+OK\r\n");
  EXPECT_EQ(writing.read(12), "+OK\r\n+PONG\r\n");
  pausing.send("GET k\r\n");
  EXPECT_EQ(pausing.read(7), "$1\r\nv\r\n");
}

// CLIENT KILL closes another connection's socket.
TEST(Server, ClientKillClosesTheOtherConnection) {
  ServerBed bed;
  Client victim(bed.listener.port());
  Client killer(bed.listener.port());
  victim.send("CLIENT ID\r\n");
  const std::string id = victim.line();
  ASSERT_EQ(id.front(), ':');
  killer.send("CLIENT KILL ID " + id.substr(1, id.size() - 3) + "\r\n");
  EXPECT_EQ(killer.read(4), ":1\r\n");
  EXPECT_EQ(victim.read_to_end(), "");
  // The old form names the address, and answers OK.
  Client old(bed.listener.port());
  old.send("CLIENT INFO\r\n");
  const std::string size = old.line();
  ASSERT_EQ(size.front(), '$');
  const std::string info = old.read(std::stoul(size.substr(1)) + 2);
  const size_t at = info.find("addr=") + 5;
  killer.send("CLIENT KILL " + info.substr(at, info.find(' ', at) - at) + "\r\n");
  EXPECT_EQ(killer.read(5), "+OK\r\n");
  EXPECT_EQ(old.read_to_end(), "");
}

// COMMANDLOG's large-request and large-reply, as Valkey 8.1.1 counts them
// (probed): bytes on the wire, so asked over the wire.
using Words = std::vector<std::string>;

std::string wire(const Words& args) {
  std::string out = "*" + std::to_string(args.size()) + "\r\n";
  for (const auto& arg : args) out += "$" + std::to_string(arg.size()) + "\r\n" + arg + "\r\n";
  return out;
}

// One whole reply's bytes, whatever it nests.
std::string whole(Client& client) {
  std::string out = client.line();
  if (out.size() < 3) return out;
  const std::string rest = out.substr(1, out.size() - 3);
  if (out[0] == '$' || out[0] == '=') {
    if (rest != "-1") out += client.read(std::stoul(rest) + 2);
  } else if (out[0] == '*' || out[0] == '>' || out[0] == '%') {
    const long count = std::stol(rest) * (out[0] == '%' ? 2 : 1);
    for (long i = 0; i < count; ++i) out += whole(client);
  }
  return out;
}

std::string ask(Client& client, const Words& args) {
  client.send(wire(args));
  return whole(client);
}

struct Logged {
  uint64_t value;
  Words args;
  bool operator==(const Logged&) const = default;
};

void PrintTo(const Logged& logged, std::ostream* out) {
  *out << logged.value << ":";
  for (const auto& arg : logged.args) *out << " '" << arg.substr(0, 60) << "'";
}

// A bed whose every request and reply is logged, and a second connection that
// reads the logs; what that one ran itself is left out by its name.
struct LogBed {
  ServerBed bed;
  Client reader{bed.listener.port()};

  LogBed() {
    ask(reader, {"CLIENT", "SETNAME", "reader"});
    EXPECT_EQ(ask(reader, {"CONFIG", "SET", "commandlog-request-larger-than", "0", "commandlog-reply-larger-than", "0", "slowlog-log-slower-than", "-1"}),
              "+OK\r\n");
    EXPECT_EQ(ask(reader, {"SET", "text", std::string(40, 'v')}), "+OK\r\n");
    reset();
  }

  void reset() {
    EXPECT_EQ(ask(reader, {"COMMANDLOG", "RESET", "large-request"}), "+OK\r\n");
    EXPECT_EQ(ask(reader, {"COMMANDLOG", "RESET", "large-reply"}), "+OK\r\n");
  }

  std::string bulk() {
    const std::string size = reader.line();
    std::string text = reader.read(std::stoul(size.substr(1)) + 2);
    text.resize(text.size() - 2);
    return text;
  }

  // The log's entries, the oldest first.
  std::vector<Logged> log(const std::string& type) {
    reader.send(wire({"COMMANDLOG", "GET", "-1", type}));
    std::vector<Logged> out;
    const size_t count = std::stoul(reader.line().substr(1));
    for (size_t i = 0; i < count; ++i) {
      EXPECT_EQ(reader.line(), "*6\r\n");
      reader.line();
      reader.line();
      Logged entry{std::stoull(reader.line().substr(1)), {}};
      const size_t words = std::stoul(reader.line().substr(1));
      for (size_t w = 0; w < words; ++w) entry.args.push_back(bulk());
      bulk();
      if (bulk() != "reader") out.insert(out.begin(), std::move(entry));
    }
    return out;
  }
  std::vector<Logged> requests() { return log("large-request"); }
  std::vector<Logged> replies() { return log("large-reply"); }
};

TEST(ServerCommandLog, CountsARequestsAndAReplysBytesOnTheWire) {
  LogBed logs;
  Client client(logs.bed.listener.port());
  const std::string value(100, 'v');
  EXPECT_EQ(ask(client, {"SET", "k", value}), "+OK\r\n");
  EXPECT_EQ(ask(client, {"GET", "k"}).size(), 108u);
  EXPECT_EQ(ask(client, {"GET", "none"}), "$-1\r\n");
  EXPECT_EQ(logs.requests(), (std::vector<Logged>{{128, {"SET", "k", value}}, {20, {"GET", "k"}}, {23, {"GET", "none"}}}));
  EXPECT_EQ(logs.replies(), (std::vector<Logged>{{5, {"SET", "k", value}}, {108, {"GET", "k"}}, {5, {"GET", "none"}}}));
}

// Each of a pipeline has its own size, a run of writes to one key and what is
// read ahead of it included.
TEST(ServerCommandLog, CountsEachOfAPipelineApart) {
  LogBed logs;
  Client client(logs.bed.listener.port());
  client.send(wire({"SET", "k", "1"}) + wire({"SET", "k", "1000"}) + wire({"INCR", "k"}) + wire({"GET", "text"}) + wire({"INCR", "other"}));
  EXPECT_EQ(client.read(68), "+OK\r\n+OK\r\n:1001\r\n$40\r\n" + std::string(40, 'v') + "\r\n:1\r\n");
  EXPECT_EQ(logs.requests(), (std::vector<Logged>{{wire({"SET", "k", "1"}).size(), {"SET", "k", "1"}},
                                                  {wire({"SET", "k", "1000"}).size(), {"SET", "k", "1000"}},
                                                  {21, {"INCR", "k"}},
                                                  {23, {"GET", "text"}},
                                                  {25, {"INCR", "other"}}}));
  EXPECT_EQ(logs.replies(),
            (std::vector<Logged>{{5, {"SET", "k", "1"}}, {5, {"SET", "k", "1000"}}, {7, {"INCR", "k"}}, {47, {"GET", "text"}}, {4, {"INCR", "other"}}}));
}

TEST(ServerCommandLog, CountsARequestThatCameInPieces) {
  LogBed logs;
  Client client(logs.bed.listener.port());
  const std::string request = wire({"SET", "k", std::string(200000, 'v')});
  for (size_t at = 0; at < request.size(); at += 50000) client.send(request.substr(at, 50000));
  EXPECT_EQ(whole(client), "+OK\r\n");
  const auto requests = logs.requests();
  ASSERT_EQ(requests.size(), 1u);
  EXPECT_EQ(requests[0].value, 200031u);
}

// An inline command counts its words, one byte between each two and two for
// the line's end, however it was spaced or ended.
TEST(ServerCommandLog, CountsAnInlineCommandByItsWords) {
  LogBed logs;
  Client client(logs.bed.listener.port());
  client.send("GET text\r\n  GET   text  \r\nPING\n");
  EXPECT_EQ(client.read(101).size(), 101u);
  EXPECT_EQ(logs.requests(), (std::vector<Logged>{{10, {"GET", "text"}}, {10, {"GET", "text"}}, {6, {"PING"}}}));
}

TEST(ServerCommandLog, ARefusedCommandIsNotLoggedAndAFailedOneIs) {
  LogBed logs;
  Client client(logs.bed.listener.port());
  for (const Words& refused : {Words{"NOSUCH", "a"}, Words{"GET"}, Words{"CONFIG", "BOGUS"}, Words{"CONFIG", "GET"}, Words{"CONFIG"}})
    EXPECT_EQ(ask(client, refused).front(), '-');
  const std::string failed = ask(client, {"INCR", "text"});
  const std::string wrong = ask(client, {"LPUSH", "text", "a"});
  EXPECT_EQ(failed.front(), '-');
  EXPECT_EQ(logs.requests(), (std::vector<Logged>{{24, {"INCR", "text"}}, {32, {"LPUSH", "text", "a"}}}));
  EXPECT_EQ(logs.replies(), (std::vector<Logged>{{failed.size(), {"INCR", "text"}}, {wrong.size(), {"LPUSH", "text", "a"}}}));
}

// Inside EXEC each command has EXEC's request, and as its reply all EXEC has
// answered so far; EXEC itself is not logged.
TEST(ServerCommandLog, ATransactionsCommandsAreLoggedAsExecAnswersThem) {
  LogBed logs;
  Client client(logs.bed.listener.port());
  const std::string value(100, 'v');
  // By agreement, and one that only reads.
  for (const Words& queued : {Words{"MULTI"}, Words{"SET", "k", value}, Words{"GET", "k"}, Words{"INCR", "k"}}) ask(client, queued);
  const std::string wrote = ask(client, {"EXEC"});
  for (const Words& queued : {Words{"MULTI"}, Words{"GET", "text"}, Words{"GET", "none"}}) ask(client, queued);
  EXPECT_EQ(ask(client, {"EXEC"}).size(), 56u);
  for (const Words& queued : {Words{"MULTI"}, Words{"GET", "text"}, Words{"DISCARD"}}) ask(client, queued);
  EXPECT_EQ(logs.requests(), (std::vector<Logged>{{15, {"MULTI"}},
                                                  {14, {"SET", "k", value}},
                                                  {14, {"GET", "k"}},
                                                  {14, {"INCR", "k"}},
                                                  {15, {"MULTI"}},
                                                  {14, {"GET", "text"}},
                                                  {14, {"GET", "none"}},
                                                  {15, {"MULTI"}},
                                                  {17, {"DISCARD"}}}));
  EXPECT_EQ(logs.replies(), (std::vector<Logged>{{5, {"MULTI"}},
                                                 {9, {"SET", "k", value}},
                                                 {117, {"GET", "k"}},
                                                 {wrote.size(), {"INCR", "k"}},
                                                 {5, {"MULTI"}},
                                                 {51, {"GET", "text"}},
                                                 {56, {"GET", "none"}},
                                                 {5, {"MULTI"}},
                                                 {5, {"DISCARD"}}}));
}

// A script's calls have the script's request, and as their reply what the
// client had been answered before it.
TEST(ServerCommandLog, AScriptsCallsAreLoggedWithTheScriptsRequest) {
  LogBed logs;
  Client client(logs.bed.listener.port());
  const Words writes{"EVAL", "redis.call('set',KEYS[1],'abc') return redis.call('get',KEYS[1])", "1", "k"};
  const Words reads{"EVAL", "return redis.call('get','text')", "0"};
  EXPECT_EQ(ask(client, writes), "$3\r\nabc\r\n");
  EXPECT_EQ(ask(client, reads).size(), 47u);
  ask(client, {"MULTI"});
  ask(client, reads);
  EXPECT_EQ(ask(client, {"EXEC"}).size(), 51u);
  EXPECT_EQ(logs.requests(), (std::vector<Logged>{{wire(writes).size(), {"set", "k", "abc"}},
                                                  {wire(writes).size(), {"get", "k"}},
                                                  {wire(writes).size(), writes},
                                                  {59, {"get", "text"}},
                                                  {59, reads},
                                                  {15, {"MULTI"}},
                                                  {14, {"get", "text"}},
                                                  {14, reads}}));
  EXPECT_EQ(
      logs.replies(),
      (std::vector<Logged>{
          {0, {"set", "k", "abc"}}, {0, {"get", "k"}}, {9, writes}, {0, {"get", "text"}}, {47, reads}, {5, {"MULTI"}}, {4, {"get", "text"}}, {51, reads}}));
}

TEST(ServerCommandLog, SecretsAreRedacted) {
  LogBed logs;
  Client client(logs.bed.listener.port());
  EXPECT_EQ(ask(client, {"ACL", "SETUSER", "bob", "on", ">pw"}), "+OK\r\n");
  EXPECT_EQ(ask(client, {"HELLO", "2", "AUTH", "bob", "no"}).front(), '-');
  const Words user{"ACL", "SETUSER", "(redacted)", "(redacted)", "(redacted)"};
  const Words hello{"HELLO", "2", "AUTH", "(redacted)", "(redacted)"};
  EXPECT_EQ(logs.requests(), (std::vector<Logged>{{52, user}, {49, hello}}));
  const auto replies = logs.replies();
  ASSERT_EQ(replies.size(), 2u);
  EXPECT_EQ(replies[0], (Logged{5, user}));
  EXPECT_EQ(replies[1].args, hello);
}

// What a command pushes to its own connection is its reply too; an
// invalidation is not.
TEST(ServerCommandLog, CountsWhatACommandPushesToItsOwnConnection) {
  LogBed logs;
  Client client(logs.bed.listener.port());
  ask(client, {"HELLO", "3"});
  logs.reset();
  EXPECT_EQ(ask(client, {"HSET", "h", "a", "1", "b", "2"}), ":2\r\n");
  EXPECT_EQ(ask(client, {"HGETALL", "h"}).size(), 32u);
  EXPECT_EQ(ask(client, {"SUBSCRIBE", "ch"}).size(), 31u);
  const std::string text(50, 'm');
  client.send(wire({"PUBLISH", "ch", text}));
  EXPECT_EQ(whole(client).size() + whole(client).size(), 86u);
  const std::string left = ask(client, {"UNSUBSCRIBE", "ch"});
  EXPECT_EQ(logs.replies(), (std::vector<Logged>{{4, {"HSET", "h", "a", "1", "b", "2"}},
                                                 {32, {"HGETALL", "h"}},
                                                 {31, {"SUBSCRIBE", "ch"}},
                                                 {86, {"PUBLISH", "ch", text}},
                                                 {left.size(), {"UNSUBSCRIBE", "ch"}}}));
  ask(client, {"CLIENT", "TRACKING", "ON"});
  ask(client, {"GET", "text"});
  logs.reset();
  EXPECT_EQ(ask(client, {"SET", "text", "w"}), "+OK\r\n");
  whole(client);
  EXPECT_EQ(logs.replies(), (std::vector<Logged>{{5, {"SET", "text", "w"}}}));
}

// A command that waited is logged once, when it is answered, with its own
// sizes.
TEST(ServerCommandLog, ABlockedOrPausedCommandIsLoggedOnceWhenAnswered) {
  LogBed logs;
  Client client(logs.bed.listener.port());
  const auto parked = [&] { return ServerBed::wait_until([&] { return logs.bed.database.waiting() == 1; }); };
  client.send(wire({"BLPOP", "list", "0"}) + wire({"PING"}));
  ASSERT_TRUE(parked());
  EXPECT_TRUE(logs.requests().empty());
  EXPECT_EQ(ask(logs.reader, {"RPUSH", "list", std::string(30, 'e')}), ":1\r\n");
  EXPECT_EQ(whole(client).size(), 51u);
  EXPECT_EQ(whole(client), "+PONG\r\n");
  EXPECT_EQ(ask(logs.reader, {"CLIENT", "PAUSE", "100000", "WRITE"}), "+OK\r\n");
  client.send(wire({"SET", "k", "v"}));
  ASSERT_TRUE(parked());
  EXPECT_EQ(ask(logs.reader, {"CLIENT", "UNPAUSE"}), "+OK\r\n");
  EXPECT_EQ(whole(client), "+OK\r\n");
  EXPECT_EQ(logs.requests(), (std::vector<Logged>{{32, {"BLPOP", "list", "0"}}, {14, {"PING"}}, {27, {"SET", "k", "v"}}}));
  EXPECT_EQ(logs.replies(), (std::vector<Logged>{{51, {"BLPOP", "list", "0"}}, {7, {"PING"}}, {5, {"SET", "k", "v"}}}));
}

TEST(ServerCommandLog, AReplyNotSentCountsNothing) {
  LogBed logs;
  Client client(logs.bed.listener.port());
  client.send(wire({"CLIENT", "REPLY", "OFF"}) + wire({"GET", "text"}) + wire({"SET", "k", "v"}) + wire({"CLIENT", "REPLY", "ON"}));
  EXPECT_EQ(whole(client), "+OK\r\n");
  client.send(wire({"CLIENT", "REPLY", "SKIP"}) + wire({"SET", "k", "w"}) + wire({"PING"}));
  EXPECT_EQ(whole(client), "+PONG\r\n");
  EXPECT_EQ(logs.replies(), (std::vector<Logged>{{0, {"CLIENT", "REPLY", "OFF"}},
                                                 {0, {"GET", "text"}},
                                                 {0, {"SET", "k", "v"}},
                                                 {5, {"CLIENT", "REPLY", "ON"}},
                                                 {0, {"CLIENT", "REPLY", "SKIP"}},
                                                 {0, {"SET", "k", "w"}},
                                                 {7, {"PING"}}}));
  EXPECT_EQ(logs.requests().size(), 7u);
}

// At the threshold is logged, below it not, and -1 logs nothing; each log has
// its own threshold and length.
TEST(ServerCommandLog, KeepsToItsThresholdAndLength) {
  LogBed logs;
  Client client(logs.bed.listener.port());
  const auto set = [&](const std::string& name, const std::string& value) { EXPECT_EQ(ask(logs.reader, {"CONFIG", "SET", name, value}), "+OK\r\n"); };
  const std::vector<Logged> one{{23, {"GET", "text"}}};
  set("commandlog-request-larger-than", "23");
  ask(client, {"GET", "text"});
  EXPECT_EQ(logs.requests(), one);
  for (const std::string over : {"24", "-1"}) {
    set("commandlog-request-larger-than", over);
    ask(client, {"GET", "text"});
    EXPECT_EQ(logs.requests(), one);
  }
  EXPECT_EQ(logs.replies().size(), 3u);
  set("commandlog-large-request-max-len", "0");
  set("commandlog-request-larger-than", "0");
  ask(client, {"PING"});
  EXPECT_EQ(logs.requests(), one);
  set("commandlog-large-request-max-len", "1");
  ask(client, {"PING"});
  EXPECT_EQ(ask(logs.reader, {"COMMANDLOG", "LEN", "large-request"}), ":1\r\n");
  EXPECT_NE(ask(logs.reader, {"COMMANDLOG", "LEN", "large-reply"}), ":1\r\n");
}

}  // namespace
}  // namespace mimir::server
