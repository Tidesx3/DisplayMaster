#include <gtest/gtest.h>

#include "core/version.h"

using dm::app_build;
using dm::compare_versions;

TEST(Version, ComparesNumbersNotText) {
    EXPECT_LT(compare_versions("0.7.9", "0.7.10"), 0);
    EXPECT_GT(compare_versions("0.10.0", "0.9.9"), 0);
    EXPECT_GT(compare_versions("1.0.0", "0.99.99"), 0);
    EXPECT_EQ(compare_versions("0.7.3", "0.7.3"), 0);
    EXPECT_EQ(compare_versions("0.8", "0.8.0"), 0);
}

TEST(Version, TextFromTheDeviceCantConfuseIt) {
    EXPECT_LT(compare_versions("", "0.1.0"), 0);  // apps before 0.7.1 don't say
    EXPECT_LT(compare_versions("abc", "0.1.0"), 0);
    EXPECT_EQ(compare_versions("0.7.3-dirty", "0.7.3"), 0);
    EXPECT_EQ(compare_versions("0.7.3.9", "0.7.3"), 0);
    EXPECT_GT(compare_versions("99999999999999999999.0.0", "1.0.0"), 0);
}

TEST(Version, BuildNumbersOfTheAndroidApp) {
    EXPECT_EQ(app_build("0.7.1"), 70'100);  // the same as in android/app/build.gradle.kts
    EXPECT_LT(app_build("0.7.9"), app_build("0.7.10"));
    EXPECT_LT(app_build("0.99.99"), app_build("1.0.0"));
    EXPECT_GT(app_build("0.7.1"), 707);  // replaces 0.7.0 (700) and the test builds after it
}
