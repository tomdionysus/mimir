//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

#pragma once

#include <boost/asio/executor_work_guard.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/post.hpp>
#include <boost/asio/write.hpp>
#include <boost/beast/core.hpp>
#include <boost/beast/http.hpp>
#include <chrono>
#include <functional>
#include <future>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "dannan/admin/api.h"
#include "dannan/http/server.h"
#include "dannan/json/json.h"
#include "dannan/listen/listener.h"
#include "dannan/status/log.h"
#include "dannan/test/fixtures/stepped_time.h"

namespace mimir::test {

inline std::string json_text(const dannan::json::value& from) {
  const auto bytes = dannan::json::to_bytes(from);
  return {bytes.begin(), bytes.end()};
}

// Credentials a test names, each with its scopes.
struct NamedVerifier final : dannan::admin::Verifier {
  std::map<std::string, dannan::admin::Verdict> known;

  // `acr` and when it signed on, for a credential that has stepped up.
  void allow(const std::string& credential, std::vector<std::string> scopes, const std::string& acr = {}, std::optional<uint64_t> auth_time_unix_ms = {}) {
    dannan::admin::Verdict verdict;
    verdict.kind = dannan::admin::Verdict::Kind::resolved;
    verdict.principal.subject = credential;
    verdict.principal.scopes = std::move(scopes);
    verdict.principal.acr = acr;
    verdict.principal.auth_time_unix_ms = auth_time_unix_ms;
    known[credential] = std::move(verdict);
  }
  void verify(std::string credential, boost::asio::any_io_executor executor, std::function<void(dannan::admin::Verdict)> done) override {
    dannan::admin::Verdict verdict;
    if (const auto found = known.find(credential); found != known.end()) verdict = found->second;
    boost::asio::post(executor, [done = std::move(done), verdict = std::move(verdict)] { done(verdict); });
  }
};

// The admin API with the routes `add` gives it, on a loopback server of its
// own without TLS. "reader" holds mimir:read; "other" every scope but it.
struct AdminBed {
  using Response = boost::beast::http::response<boost::beast::http::string_body>;

  explicit AdminBed(const std::function<void(dannan::admin::Api&)>& add) {
    verifier.allow("reader", {"mimir:read"});
    verifier.allow("other", {"mimir:clients.write", "mimir:acl.write", "mimir:config.write", "mimir:diagnostics.write", "mimir:data.read"});
    dannan::admin::ApiOptions options;
    options.service = "mimir";
    options.version = "0.0.0";
    api = std::make_unique<dannan::admin::Api>(options, verifier, time, wall, io.get_executor(), quiet("admin"));
    add(*api);
    dannan::http::Router router;
    api->install(router);
    dannan::http::ServerOptions server_options;
    server_options.time = &time;
    server_options.error_body = api->error_body();
    server = std::make_unique<dannan::http::Server>(io.get_executor(), std::move(server_options), std::move(router), nullptr, quiet("http"));
    server->serve(listener);
    thread = std::thread([this] { io.run(); });
  }
  ~AdminBed() {
    std::promise<void> stopped;
    server->stop([&stopped] { stopped.set_value(); });
    stopped.get_future().wait();
    listener.stop();
    work.reset();
    io.stop();
    thread.join();
  }

  Response ask(const std::string& method, const std::string& target, const std::string& credential = {}, const std::string& body = {},
               const std::string& if_match = {}) {
    boost::asio::io_context client;
    boost::asio::ip::tcp::socket socket(client);
    socket.connect({boost::asio::ip::make_address("127.0.0.1"), listener.port()});
    const std::string who = credential.empty() ? "" : "Authorization: Bearer " + credential + "\r\n";
    const std::string match = if_match.empty() ? "" : "If-Match: " + if_match + "\r\n";
    const std::string holds = body.empty() ? "" : "Content-Type: application/json\r\nContent-Length: " + std::to_string(body.size()) + "\r\n";
    boost::asio::write(socket,
                       boost::asio::buffer(method + " " + target + " HTTP/1.1\r\nHost: x\r\nConnection: close\r\n" + who + match + holds + "\r\n" + body));
    boost::beast::flat_buffer buffer;
    boost::beast::http::response_parser<boost::beast::http::string_body> parser;
    boost::beast::http::read(socket, buffer, parser);
    return parser.release();
  }

  // Moves the clock with the API's one thread held, so that everything the move
  // makes due is queued, in the order it was armed, before any of it runs.
  void advance_held(std::chrono::seconds by) {
    std::promise<void> held;
    std::promise<void> go;
    auto holding = held.get_future();
    boost::asio::post(io, [held = std::move(held), gone = go.get_future()]() mutable {
      held.set_value();
      gone.wait();
    });
    holding.wait();
    time.advance(by);
    go.set_value();
  }

  static dannan::status::ScopedLogger quiet(const std::string& scope) { return {std::make_shared<dannan::status::NullSink>(), scope}; }
  static dannan::listen::ListenerConfig loopback() {
    dannan::listen::ListenerConfig config;
    config.name = "admin";
    config.host = "127.0.0.1";
    return config;
  }

  boost::asio::io_context io;
  boost::asio::executor_work_guard<boost::asio::io_context::executor_type> work{io.get_executor()};
  dannan::test::SteppedTime time;
  dannan::test::SteppedWall wall{1'793'700'000'000};
  NamedVerifier verifier;
  std::unique_ptr<dannan::admin::Api> api;
  dannan::listen::StreamListener listener{io, loopback(), &time};
  std::unique_ptr<dannan::http::Server> server;
  std::thread thread;
};

}  // namespace mimir::test
