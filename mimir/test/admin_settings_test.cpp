//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

#include <gtest/gtest.h>

#include <chrono>
#include <fstream>
#include <optional>
#include <string>
#include <vector>

#include "dannan/config/config.h"
#include "dannan/test/fixtures/environment.h"
#include "dannan/test/fixtures/temp_dir.h"
#include "mimir/admin/settings.h"

// The admin listener's settings (admin.*), from a file as an operator writes it.

namespace {

using namespace std::chrono_literals;

const dannan::listen::CertificatePaths packaged{"/packaged/certificate.pem", "/packaged/key.pem", {}};

struct Bed {
  dannan::test::TempDir directory;
  dannan::test::GivenEnvironment environment;

  std::optional<mimir::admin::Settings> read(const std::string& yaml, const std::vector<std::string>& flags = {}) {
    const auto path = (directory.path() / "config.yaml").string();
    std::ofstream(path) << yaml;
    dannan::config::Reader reader;
    reader.environment = &environment;
    mimir::admin::add_settings(reader, "MIMIR");
    std::vector<std::string> arguments{"--config", path};
    arguments.insert(arguments.end(), flags.begin(), flags.end());
    const auto settings = reader.read(arguments);
    EXPECT_TRUE(settings.warnings.empty()) << settings.warnings.front();
    return mimir::admin::read_settings(settings, packaged);
  }

  // The refusal's words; empty when it was not refused.
  std::string refusal(const std::string& yaml) {
    try {
      read(yaml);
    } catch (const dannan::config::ConfigError& e) {
      return e.what();
    }
    return "";
  }
};

bool says(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

}  // namespace

TEST(AdminSettings, WithoutAPortThereIsNoListener) {
  Bed bed;
  EXPECT_FALSE(bed.read(""));
  EXPECT_FALSE(bed.read("admin: {page_default: 5}"));
}

TEST(AdminSettings, AnAddressWithoutAPortIsRefused) {
  Bed bed;
  EXPECT_TRUE(says(bed.refusal("admin: {listen: {address: 127.0.0.1}}"), "admin.listen.address needs admin.listen.port"));
}

TEST(AdminSettings, APortAloneListensOnLoopbackWithThePackagedPair) {
  Bed bed;
  const auto settings = bed.read("admin: {listen: {port: 7000}}");
  ASSERT_TRUE(settings);
  EXPECT_EQ(settings->address, "127.0.0.1");
  EXPECT_EQ(settings->port, 7000);
  EXPECT_EQ(settings->certificates.chain, packaged.chain);
  EXPECT_EQ(settings->certificates.key, packaged.key);
  // The packaged pair is ECDSA P-256, and its use is ruled.
  EXPECT_FALSE(settings->refuse_classical_certificate);
  EXPECT_TRUE(settings->cors_origins.empty());
  EXPECT_TRUE(settings->tokens.empty());
  EXPECT_EQ(settings->page_ceiling, 1000u);
  EXPECT_EQ(settings->page_default, 100u);
  EXPECT_EQ(settings->stream_idle, 60s);
  EXPECT_EQ(settings->step_up_acr, (std::vector<std::string>{"urn:lugh:acr:phr", "urn:dannan:acr:password"}));
  EXPECT_EQ(settings->step_up_max_age, 300s);
  EXPECT_EQ(settings->plugin, "/usr/share/mimir/admin");
  EXPECT_FALSE(settings->plugin_named);
}

TEST(AdminSettings, TheScreensDirectoryIsTheOnePackagedUntilNamed) {
  Bed bed;
  const auto settings = bed.read("admin: {listen: {port: 7000}, plugin: /srv/screens}");
  ASSERT_TRUE(settings);
  EXPECT_EQ(settings->plugin, "/srv/screens");
  EXPECT_TRUE(settings->plugin_named);
}

TEST(AdminSettings, ThePortComesFromAFlagOrAVariableToo) {
  Bed bed;
  bed.environment.values["MIMIR_ADMIN_LISTEN_PORT"] = "7001";
  const auto variable = bed.read("");
  ASSERT_TRUE(variable);
  EXPECT_EQ(variable->port, 7001);
  const auto flag = bed.read("", {"--admin-listen-port", "7002"});
  ASSERT_TRUE(flag);
  EXPECT_EQ(flag->port, 7002);
}

TEST(AdminSettings, AnAddressOffLoopbackNeedsTheOperatorsOwnCertificate) {
  Bed bed;
  for (const std::string address : {"0.0.0.0", "192.0.2.1", "'::'", "'2001:db8::1'"}) {
    const auto listen = "listen: {address: " + address + ", port: 7000}";
    EXPECT_TRUE(says(bed.refusal("admin: {" + listen + "}"), "admin.tls.certificate")) << address;
    // Naming the package's own pair is not naming one's own.
    EXPECT_TRUE(says(bed.refusal("admin: {" + listen + ", tls: {certificate: /packaged/../packaged/certificate.pem, key: /packaged/key.pem}}"),
                     "admin.tls.certificate"))
        << address;
    const auto own = bed.read("admin: {" + listen + ", tls: {certificate: /own/chain.pem, key: /own/key.pem}}");
    ASSERT_TRUE(own) << address;
    EXPECT_EQ(own->certificates.chain, "/own/chain.pem");
    EXPECT_EQ(own->certificates.key, "/own/key.pem");
  }
  for (const std::string address : {"127.0.0.1", "127.0.0.2", "'::1'"})
    EXPECT_TRUE(bed.read("admin: {listen: {address: " + address + ", port: 7000}}")) << address;
}

TEST(AdminSettings, AnAddressIsANumberNotAName) {
  Bed bed;
  EXPECT_TRUE(says(bed.refusal("admin: {listen: {address: localhost, port: 7000}}"), "admin.listen.address is an IP address"));
}

TEST(AdminSettings, ACertificateAndItsKeyComeTogether) {
  Bed bed;
  const std::string listen = "admin: {listen: {port: 7000}, tls: ";
  EXPECT_TRUE(says(bed.refusal(listen + "{certificate: /own/chain.pem}}"), "admin.tls.certificate needs admin.tls.key"));
  EXPECT_TRUE(says(bed.refusal(listen + "{key: /own/key.pem}}"), "admin.tls.key needs admin.tls.certificate"));
  EXPECT_TRUE(says(bed.refusal(listen + "{certificate: /a, key: /b, classical_certificate: /c}}"), "admin.tls.classical_certificate needs"));
  EXPECT_TRUE(says(bed.refusal(listen + "{certificate: /a, key: /b, classical_key: /d}}"), "admin.tls.classical_key needs"));
  // The second pair stands beside the operator's own first one, never the package's.
  EXPECT_TRUE(says(bed.refusal(listen + "{classical_certificate: /c, classical_key: /d}}"), "set admin.tls.certificate"));
  const auto both = bed.read(listen + "{certificate: /a, key: /b, classical_certificate: /c, classical_key: /d}}");
  ASSERT_TRUE(both);
  EXPECT_EQ(both->certificates.classical_chain, "/c");
  EXPECT_EQ(both->certificates.classical_key, "/d");
}

TEST(AdminSettings, TheOperatorsOwnClassicalCertificateIsRefusedUntilAllowed) {
  Bed bed;
  const std::string own = "admin: {listen: {port: 7000}, tls: {certificate: /own/chain.pem, key: /own/key.pem}}\n";
  const std::string packaged_pair = "admin: {listen: {port: 7000}}\n";
  const auto refuse = [](const std::string& what) { return "tls: {relaxations: {mimir: {admin: {classical_certificate: {refuse: " + what + "}}}}}\n"; };
  EXPECT_TRUE(bed.read(own)->refuse_classical_certificate);
  EXPECT_FALSE(bed.read(own + refuse("false"))->refuse_classical_certificate);
  EXPECT_TRUE(bed.read(packaged_pair + refuse("true"))->refuse_classical_certificate);
}

TEST(AdminSettings, OriginsAreOrigins) {
  Bed bed;
  const auto with = [](const std::string& origin) { return "admin: {listen: {port: 7000}, cors_origins: ['" + origin + "']}"; };
  for (const std::string origin : {"https://console.example.com", "https://console.example.com:8443", "http://localhost:5173", "https://[::1]:8443"})
    EXPECT_EQ(bed.read(with(origin))->cors_origins, std::vector<std::string>{origin});
  // None of these is ever a browser's Origin, so each would silently match nothing.
  for (const std::string origin :
       {"*", "null", "", "https", "console.example.com", "https://", "https://console.example.com/", "https://console.example.com/app",
        "https://a@console.example.com", "https://console.example.com?x", "https://Console.example.com"})
    EXPECT_TRUE(says(bed.refusal(with(origin)), "admin.cors_origins")) << origin;
}

TEST(AdminSettings, TokensAreReadAndABadOneIsNamed) {
  Bed bed;
  const std::string digest(64, 'a');
  const auto settings =
      bed.read("admin:\n  listen: {port: 7000}\n  tokens:\n    - {subject: ci, name: Builds, sha3_256: " + digest + ", scopes: ['mimir:read']}\n");
  ASSERT_TRUE(settings);
  ASSERT_EQ(settings->tokens.size(), 1u);
  EXPECT_EQ(settings->tokens[0].subject, "ci");
  EXPECT_EQ(settings->tokens[0].digest.size(), 32u);
  EXPECT_EQ(settings->tokens[0].scopes, std::vector<std::string>{"mimir:read"});
  const auto refused = bed.refusal("admin:\n  listen: {port: 7000}\n  tokens:\n    - {subject: ci, sha3_256: abc, scopes: ['mimir:read']}\n");
  EXPECT_TRUE(says(refused, "admin.tokens")) << refused;
}

TEST(AdminSettings, AListsPageIsWithinItsCeiling) {
  Bed bed;
  const auto pages = [](const std::string& given) { return "admin: {listen: {port: 7000}, " + given + "}"; };
  const auto both = bed.read(pages("page_ceiling: 5000, page_default: 5000"));
  EXPECT_EQ(both->page_ceiling, 5000u);
  EXPECT_EQ(both->page_default, 5000u);
  // A ceiling under the usual page brings the page down with it.
  EXPECT_EQ(bed.read(pages("page_ceiling: 10"))->page_default, 10u);
  EXPECT_TRUE(says(bed.refusal(pages("page_ceiling: 10, page_default: 11")), "admin.page_default is a number, 1 to 10"));
  EXPECT_TRUE(says(bed.refusal(pages("page_ceiling: 0")), "admin.page_ceiling"));
  EXPECT_TRUE(says(bed.refusal(pages("page_default: 0")), "admin.page_default"));
}

TEST(AdminSettings, WhatStepUpAcceptsIsTheOperators) {
  Bed bed;
  const auto step_up = [](const std::string& given) { return "admin: {listen: {port: 7000}, step_up: {" + given + "}}"; };
  const auto narrowed = bed.read(step_up("acr: ['urn:lugh:acr:phr'], max_age: 60"));
  EXPECT_EQ(narrowed->step_up_acr, std::vector<std::string>{"urn:lugh:acr:phr"});
  EXPECT_EQ(narrowed->step_up_max_age, 60s);
  EXPECT_TRUE(narrowed->step_up());
  // An empty list is step-up off: any credential, however old its sign-on.
  const auto off = bed.read(step_up("acr: []"));
  EXPECT_TRUE(off->step_up_acr.empty());
  EXPECT_FALSE(off->step_up());
  EXPECT_TRUE(says(bed.refusal(step_up("acr: ['']")), "admin.step_up.acr"));
  EXPECT_TRUE(says(bed.refusal(step_up("max_age: 0")), "admin.step_up.max_age"));
}

TEST(AdminSettings, TheStreamsIdleBoundIsInSeconds) {
  Bed bed;
  EXPECT_EQ(bed.read("admin: {listen: {port: 7000}, stream_idle: 5}")->stream_idle, 5s);
  EXPECT_TRUE(says(bed.refusal("admin: {listen: {port: 7000}, stream_idle: 0}"), "admin.stream_idle"));
}

TEST(AdminSettings, HowManyStreamsMayBeOpen) {
  Bed bed;
  const auto usual = bed.read("admin: {listen: {port: 7000}}");
  EXPECT_EQ(usual->streams, 1024u);
  EXPECT_EQ(usual->streams_per_subject, 64u);
  const auto given = bed.read("admin: {listen: {port: 7000}, streams: 5000, streams_per_subject: 5000}");
  EXPECT_EQ(given->streams, 5000u);
  EXPECT_EQ(given->streams_per_subject, 5000u);
  EXPECT_TRUE(says(bed.refusal("admin: {listen: {port: 7000}, streams: 0}"), "admin.streams"));
  EXPECT_TRUE(says(bed.refusal("admin: {listen: {port: 7000}, streams_per_subject: 0}"), "admin.streams_per_subject"));
}
