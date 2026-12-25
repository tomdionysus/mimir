//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

#pragma once

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "dannan/test/fixtures/child_process.h"

namespace mimir::test {

// openssl's own command, as an operator and a third-party client use it.
inline constexpr const char* openssl = "/usr/bin/openssl";

inline std::string text_of(const std::filesystem::path& path) {
  std::ifstream in(path);
  return std::string(std::istreambuf_iterator<char>(in), {});
}

struct Pair {
  std::string chain;
  std::string key;
};

// A self-signed certificate for 127.0.0.1 and its key in `dir`, as an operator
// makes them: "ML-DSA-65", or "EC" for ECDSA over P-256.
inline Pair self_signed(const std::filesystem::path& dir, const std::string& name, const std::string& type) {
  Pair out{(dir / (name + ".pem")).string(), (dir / (name + ".key")).string()};
  std::vector<std::string> argv{openssl, "req",     "-x509",   "-noenc", "-days",   "1", "-subj", "/CN=" + name, "-addext", "subjectAltName=IP:127.0.0.1",
                                "-out",  out.chain, "-keyout", out.key,  "-newkey", type};
  if (type == "EC") argv.insert(argv.end(), {"-pkeyopt", "ec_paramgen_curve:P-256"});
  const auto log = dir / "req.log";
  dannan::test::ChildProcess made(argv, log);
  if (made.wait(std::chrono::steady_clock::now() + std::chrono::seconds(10)) != 0) throw std::runtime_error("openssl req failed: " + text_of(log));
  return out;
}

// openssl's client to 127.0.0.1:`port`, trusting `own` alone; it stays until
// the server closes.
inline std::vector<std::string> tls_client(uint16_t port, const Pair& own, const std::vector<std::string>& more) {
  std::vector<std::string> argv{openssl,    "s_client",   "-connect", "127.0.0.1:" + std::to_string(port), "-CAfile", own.chain, "-verify_return_error",
                                "-ign_eof", "-nocommands"};
  argv.insert(argv.end(), more.begin(), more.end());
  return argv;
}

struct Talked {
  bool answered = false;
  std::string said;  // openssl's account of the connection
};

// One command by that client, answered once a line ends with `reply`.
inline Talked ask_tls(const std::filesystem::path& dir, uint16_t port, const Pair& own, const std::vector<std::string>& more, const std::string& command,
                      const std::string& reply) {
  dannan::test::ChildOptions options;
  options.input = command + "\r\n";
  const auto log = dir / "client.log";
  Talked out;
  dannan::test::ChildProcess client(tls_client(port, own, more), log, std::move(options));
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
  while (const auto line = client.line(deadline)) {
    out.said += *line + "\n";
    // openssl writes what it receives past its own buffered account, so the
    // reply can land in the middle of one of its lines.
    if (!line->ends_with(reply) && !line->ends_with(reply + "\r")) continue;
    out.answered = true;
    break;
  }
  out.said += text_of(log);
  return out;
}

}  // namespace mimir::test
