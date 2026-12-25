//
// Mimir - The Distributed Database
//
// Copyright (C) 2026 Tom Cully <mail@tomcully.com>
// Licensed under the GNU GPLv3 - see <https://www.gnu.org/licenses/gpl-3.0.html>
//

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <optional>
#include <stdexcept>
#include <string>

#include "dannan/storage/file_system.h"
#include "dannan/test/fixtures/temp_dir.h"
#include "mimir/admin/screens.h"
#include "mimir/test/fixtures/admin_bed.h"

// The admin screens as a directory holds them: Tir Admin's manifest (contract
// 1: contract, version, entry) beside the module it names.

namespace {

struct Bed {
  dannan::test::TempDir directory;
  dannan::storage::PosixFileSystem files;

  void put(const std::string& name, const std::string& text) const { std::ofstream(directory.path() / name) << text; }
  std::optional<mimir::admin::Screens> read() { return mimir::admin::read_screens(directory.path(), files); }
  // The refusal's words; empty when it was not refused.
  std::string refusal(const std::string& manifest) {
    put("tir-admin.json", manifest);
    try {
      read();
    } catch (const std::runtime_error& e) {
      return e.what();
    }
    return "";
  }
};

bool says(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

}  // namespace

TEST(AdminScreens, AreTheManifestAndTheFilesBesideIt) {
  Bed bed;
  bed.put("tir-admin.json", R"({"contract":1,"version":"0.3.0","entry":"/admin/plugin-Ab12.js"})");
  bed.put("plugin-Ab12.js", "export default {}");
  const auto screens = bed.read();
  ASSERT_TRUE(screens);
  EXPECT_EQ(mimir::test::json_text(screens->manifest), R"({"contract":1,"version":"0.3.0","entry":"/admin/plugin-Ab12.js"})");
  EXPECT_EQ(screens->site.files(), 2u);
}

TEST(AdminScreens, AreNoneWithoutADirectoryOrAManifest) {
  Bed bed;
  EXPECT_FALSE(bed.read());
  EXPECT_FALSE(mimir::admin::read_screens(bed.directory.path() / "none", bed.files));
}

TEST(AdminScreens, AreRefusedForAManifestThatIsNotOfContractOne) {
  Bed bed;
  bed.put("plugin.js", "");
  for (const std::string manifest :
       {"", "[1]", "{", R"({"version":"1","entry":"/admin/plugin.js"})", R"({"contract":2,"version":"1","entry":"/admin/plugin.js"})",
        R"({"contract":"1","version":"1","entry":"/admin/plugin.js"})"}) {
    const auto why = bed.refusal(manifest);
    EXPECT_TRUE(says(why, "tir-admin.json") && says(why, "contract 1")) << manifest << ": " << why;
  }
  for (const std::string manifest : {R"({"contract":1,"entry":"/admin/plugin.js"})", R"({"contract":1,"version":"","entry":"/admin/plugin.js"})"})
    EXPECT_TRUE(says(bed.refusal(manifest), "version")) << manifest;
}

TEST(AdminScreens, AreRefusedForAModuleThatIsNotThere) {
  Bed bed;
  std::filesystem::create_directory(bed.directory.path() / "folder");
  for (const std::string entry :
       {"", "plugin.js", "/admin/", "/admin/none.js", "/admin/folder", "/other/plugin.js", "/admin/../tir-admin.json", "https://example.com/plugin.js"}) {
    const auto why = bed.refusal(R"({"contract":1,"version":"1","entry":")" + entry + R"("})");
    EXPECT_TRUE(says(why, "tir-admin.json") && says(why, "entry")) << entry << ": " << why;
  }
  EXPECT_TRUE(says(bed.refusal(R"({"contract":1,"version":"1"})"), "entry"));
}
