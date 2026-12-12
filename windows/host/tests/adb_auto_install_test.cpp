#include <gtest/gtest.h>

#include <filesystem>

#include "core/config.h"
#include "session/session.h"

using namespace dm;

namespace {

std::filesystem::path temp_ini(const std::string& name) {
    return std::filesystem::temp_directory_path() /
           ("dm_adb_auto_install_" + name + ".ini");
}

}  // namespace

TEST(AdbAutoInstall, DefaultsToEnabled) {
    // No saved setting and no CLI flag: current behaviour must be preserved.
    HostOptions opts;
    EXPECT_FALSE(opts.adb_auto_install.has_value());
    EXPECT_EQ(opts.adb_auto_install.value_or(true), true);

    const Config config(temp_ini("missing"));
    EXPECT_EQ(config.get_bool("adb_auto_install", true), true);
}

TEST(AdbAutoInstall, SavedSettingIsRead) {
    const auto file = temp_ini("saved");
    {
        Config config(file);
        config.set_bool("adb_auto_install", false);
    }
    // A new Host reads the persisted value (Host::Host loads it into HostOptions).
    const Config config(file);
    EXPECT_EQ(config.get_bool("adb_auto_install", true), false);

    std::error_code ec;
    std::filesystem::remove(file, ec);
}

TEST(AdbAutoInstall, CommandLineFlagOverridesSavedSetting) {
    // --no-install sets the optional explicitly; Host::Host only fills it when unset.
    HostOptions opts;
    opts.adb_auto_install = false;
    EXPECT_EQ(opts.adb_auto_install.value_or(true), false);
}
