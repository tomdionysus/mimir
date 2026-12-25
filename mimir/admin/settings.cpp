//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

#include "mimir/admin/settings.h"

#include <algorithm>
#include <boost/asio/ip/address.hpp>
#include <boost/system/error_code.hpp>
#include <cctype>
#include <filesystem>
#include <stdexcept>
#include <string_view>

namespace mimir::admin {

namespace {

using dannan::config::ConfigError;
using Given = dannan::config::Settings;

inline constexpr uint64_t most_items = 1'000'000;
inline constexpr uint64_t most_seconds = 1u << 30;

std::string relaxation_setting() { return std::string("tls.relaxations.") + classical_certificate + ".refuse"; }

// An origin as a browser writes one: a scheme, a host in lower case and maybe
// a port. Anything else would match no request, and the operator would not know.
bool is_origin(std::string_view text) {
  const auto at = text.find("://");
  if (at == std::string_view::npos) return false;
  const auto scheme = text.substr(0, at);
  if (scheme != "https" && scheme != "http") return false;
  const auto authority = text.substr(at + 3);
  if (authority.empty() || authority.front() == ':') return false;
  return std::all_of(authority.begin(), authority.end(),
                     [](unsigned char c) { return std::islower(c) || std::isdigit(c) || c == '.' || c == '-' || c == ':' || c == '[' || c == ']'; });
}

// Two settings that mean nothing apart.
void together(const Given& given, const std::string& one, const std::string& other) {
  if (given.path_of(one) && !given.path_of(other)) throw ConfigError(one + " needs " + other);
  if (given.path_of(other) && !given.path_of(one)) throw ConfigError(other + " needs " + one);
}

bool same_file(const std::filesystem::path& a, const std::filesystem::path& b) { return a.lexically_normal() == b.lexically_normal(); }

}  // namespace

void add_settings(dannan::config::Reader& reader, const std::string& prefix) {
  using dannan::config::Setting;
  const auto variable_of = [&](const std::string& key) {
    std::string out = prefix + "_" + key;
    for (auto& c : out) c = c == '.' ? '_' : static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return out;
  };
  // A flag and a variable made from the key, as every setting's are.
  const auto add = [&](const std::string& key, Setting::Kind kind, const std::string& what) {
    std::string flag = "--" + key;
    for (auto& c : flag)
      if (c == '.' || c == '_') c = '-';
    reader.settings.push_back(Setting{key, kind, flag, variable_of(key), what});
  };
  add("admin.listen.address", Setting::Kind::value, "an IP address for the admin API, 127.0.0.1 by default");
  add("admin.listen.port", Setting::Kind::value, "the admin API's port, 0 to 65535; none: no admin API");
  add("admin.tls.certificate", Setting::Kind::value, "a PEM chain's path for the admin API");
  add("admin.tls.key", Setting::Kind::value, "its PEM key's path");
  add("admin.tls.classical_certificate", Setting::Kind::value, "a second PEM chain's path, ECDSA, beside an ML-DSA one");
  add("admin.tls.classical_key", Setting::Kind::value, "its PEM key's path");
  add("admin.cors_origins", Setting::Kind::list, "a console's origin, as https://console.example.com");
  add("admin.page_ceiling", Setting::Kind::value, "the most items a page of a list holds");
  add("admin.page_default", Setting::Kind::value, "a list's page when none is asked for");
  add("admin.stream_idle", Setting::Kind::value, "seconds an event stream waits for a client that takes nothing");
  add("admin.streams", Setting::Kind::value, "the most event streams open at once");
  add("admin.streams_per_subject", Setting::Kind::value, "the most event streams one person or token may have open");
  add("admin.step_up.acr", Setting::Kind::list, "a sign-on's acr that a route asking for step-up accepts");
  add("admin.step_up.max_age", Setting::Kind::value, "the most seconds since that sign-on");
  add("admin.plugin", Setting::Kind::value, "the directory of the admin screens Tir Admin's console loads, /usr/share/mimir/admin by default");
  // Digests, so in the file or secrets.yaml alone.
  reader.settings.push_back(Setting{"admin.tokens", Setting::Kind::node, "", "", "bearer tokens for programs"});
  // No flag, as the RESP port's relaxations have none.
  reader.settings.push_back(Setting{relaxation_setting(), Setting::Kind::toggle, "", variable_of(relaxation_setting()),
                                    "whether to refuse a classical certificate of the admin API's own"});
}

std::optional<Settings> read_settings(const Given& given, const dannan::listen::CertificatePaths& packaged) {
  const auto port = given.number("admin.listen.port", 0, 65535);
  const auto address = given.text("admin.listen.address");
  if (!port) {
    if (address) throw ConfigError("admin.listen.address needs admin.listen.port");
    return std::nullopt;
  }
  Settings out;
  out.port = static_cast<uint16_t>(*port);
  if (address) out.address = *address;
  boost::system::error_code failed;
  const auto parsed = boost::asio::ip::make_address(out.address, failed);
  if (failed) throw given.refuse("admin.listen.address", "an IP address");

  together(given, "admin.tls.certificate", "admin.tls.key");
  together(given, "admin.tls.classical_certificate", "admin.tls.classical_key");
  const auto chain = given.path_of("admin.tls.certificate");
  const bool own = chain && !same_file(*chain, packaged.chain);
  if (!own && !parsed.is_loopback())
    throw ConfigError("admin.listen.address " + out.address +
                      " is not loopback, so the admin API needs a certificate of your own: set admin.tls.certificate and admin.tls.key");
  out.certificates.chain = chain ? std::filesystem::path(*chain) : packaged.chain;
  out.certificates.key = chain ? std::filesystem::path(*given.path_of("admin.tls.key")) : packaged.key;
  if (const auto second = given.path_of("admin.tls.classical_certificate")) {
    if (!own) throw ConfigError("admin.tls.classical_certificate stands beside an ML-DSA certificate of your own: set admin.tls.certificate and admin.tls.key");
    out.certificates.classical_chain = *second;
    out.certificates.classical_key = *given.path_of("admin.tls.classical_key");
  }
  out.refuse_classical_certificate = given.toggle(relaxation_setting()).value_or(own);

  out.cors_origins = given.list("admin.cors_origins");
  if (!std::all_of(out.cors_origins.begin(), out.cors_origins.end(), is_origin))
    throw given.refuse("admin.cors_origins", "a list of origins, each as https://console.example.com");
  try {
    out.tokens = dannan::admin::tokens_from(given.node("admin.tokens"));
  } catch (const std::invalid_argument& e) {
    const std::string what = e.what();
    throw ConfigError(what.find("admin.tokens") == std::string::npos ? "admin.tokens: " + what : what);
  }

  out.page_ceiling = given.number("admin.page_ceiling", 1, most_items).value_or(out.page_ceiling);
  out.page_default = given.number("admin.page_default", 1, out.page_ceiling).value_or(std::min(out.page_default, out.page_ceiling));
  if (const auto idle = given.number("admin.stream_idle", 1, most_seconds)) out.stream_idle = std::chrono::seconds(*idle);
  out.streams = given.number("admin.streams", 1, most_items).value_or(out.streams);
  out.streams_per_subject = given.number("admin.streams_per_subject", 1, most_items).value_or(out.streams_per_subject);
  if (given.find("admin.step_up.acr")) out.step_up_acr = given.list("admin.step_up.acr");
  if (std::any_of(out.step_up_acr.begin(), out.step_up_acr.end(), [](const std::string& acr) { return acr.empty(); }))
    throw given.refuse("admin.step_up.acr", "a list of acr values");
  if (const auto age = given.number("admin.step_up.max_age", 1, most_seconds)) out.step_up_max_age = std::chrono::seconds(*age);
  if (const auto plugin = given.path_of("admin.plugin")) {
    out.plugin = *plugin;
    out.plugin_named = true;
  }
  return out;
}

}  // namespace mimir::admin
