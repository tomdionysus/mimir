//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "dannan/admin/tokens.h"
#include "dannan/config/config.h"
#include "dannan/listen/certificates.h"

namespace mimir::admin {

// The classical certificate's relaxation on the admin listener, as the
// listener's warnings and refusals name it; its setting is
// tls.relaxations.<name>.refuse.
inline constexpr const char* classical_certificate = "mimir.admin.classical_certificate";

// The admin listener as the operator set it (admin.*), checked.
struct Settings {
  // An IP address. Off loopback only with the operator's own certificate.
  std::string address = "127.0.0.1";
  uint16_t port = 0;
  // The operator's own, or the pair the package made when none is named.
  dannan::listen::CertificatePaths certificates;
  // The packaged pair is ECDSA P-256 and its use is ruled (the maintainer,
  // 2026-12-23); the operator's own classical one is refused until allowed,
  // as on the RESP port.
  bool refuse_classical_certificate = true;
  // The console's origins, as a browser sends them.
  std::vector<std::string> cors_origins;
  std::vector<dannan::admin::Token> tokens;
  size_t page_ceiling = 1000;
  size_t page_default = 100;
  std::chrono::seconds stream_idle{60};
  // Event streams open at once, in all and for one subject.
  size_t streams = 1024;
  size_t streams_per_subject = 64;
  // Where the built screens are (mimir/admin/screens.h). A directory the
  // operator named has to hold them; the package's may not, as in a build
  // from source.
  std::filesystem::path plugin = "/usr/share/mimir/admin";
  bool plugin_named = false;
  // What a route that asks for step-up accepts: these acr values, from a
  // sign-on no older than the age. The password's is one factor, and can be
  // phished; an operator with Lugh narrows the list to Lugh's.
  std::vector<std::string> step_up_acr{"urn:lugh:acr:phr", "urn:dannan:acr:password"};
  std::chrono::seconds step_up_max_age{300};

  // False when the operator emptied the list: those routes then take any
  // credential with their scope, the age unasked, and the node warns at start.
  bool step_up() const noexcept { return !step_up_acr.empty(); }
};

// Declares admin.* and the relaxation's setting, the variables under `prefix`.
void add_settings(dannan::config::Reader& reader, const std::string& prefix);

// The listener's settings; none without admin.listen.port. `packaged` is the
// pair the package makes at install.
// Throws dannan::config::ConfigError naming the setting that cannot be used.
std::optional<Settings> read_settings(const dannan::config::Settings& given, const dannan::listen::CertificatePaths& packaged);

}  // namespace mimir::admin
