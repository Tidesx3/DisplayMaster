#include <gtest/gtest.h>

#include "core/win.h"
#include "transport/adb.h"
#include "transport/apk_server.h"

using namespace dm;

TEST(AdbInstall, FailuresTheUserCanFixHaveTheirOwnCode) {
    const auto code = [](const char* failure) {
        return std::string(classify_install_failure(1, "Performing Streamed Install\r\nadb: failed to install x.apk: Failure [" +
                                                           std::string(failure) + "]\r\n").code);
    };
    EXPECT_EQ(code("INSTALL_FAILED_UPDATE_INCOMPATIBLE: Existing package signatures do not match"), "other_key");
    EXPECT_EQ(code("INSTALL_FAILED_USER_RESTRICTED: Install canceled by user"), "blocked");
    EXPECT_EQ(code("INSTALL_FAILED_VERIFICATION_FAILURE: Install not allowed"), "blocked");
    EXPECT_EQ(code("INSTALL_FAILED_INSUFFICIENT_STORAGE"), "storage");
    EXPECT_EQ(code("INSTALL_FAILED_OLDER_SDK: Requires newer sdk version #24"), "old_android");
    EXPECT_EQ(code("INSTALL_FAILED_INTERNAL_ERROR"), "failed");
    EXPECT_STREQ(classify_install_failure(-1, "Performing Streamed Install\r\n").code, "no_answer");
}

TEST(AdbInstall, OnlyPassingProblemsAreTriedAgain) {
    EXPECT_TRUE(classify_install_failure(1, "cmd: Can't find service: package").retry);
    EXPECT_TRUE(classify_install_failure(1, "adb: device offline").retry);
    EXPECT_FALSE(classify_install_failure(1, "Failure [INSTALL_FAILED_USER_RESTRICTED]").retry);
    EXPECT_FALSE(classify_install_failure(-1, "").retry);  // the question on the device would pop up again
}

TEST(AdbInstall, DetailNamesNeitherTheDeviceNorThisPcsFolders) {
    const std::string apk = to_utf8(bundled_apk_path().wstring());
    EXPECT_EQ(install_failure_detail("Performing Streamed Install\r\nadb: failed to install " + apk +
                                         ": Failure [INSTALL_FAILED_INTERNAL_ERROR: x]\r\n", "R52R30ABCDE"),
              "Failure [INSTALL_FAILED_INTERNAL_ERROR: x]");
    EXPECT_EQ(install_failure_detail("adb: can't read " + apk + " for R52R30ABCDE\r\n\r\n", "R52R30ABCDE"),
              "adb: can't read DisplayMaster.apk for (device)");
    EXPECT_EQ(install_failure_detail("Performing Streamed Install\r\n", "R52R30ABCDE"), "no output from adb");
}

TEST(ApkDownload, TheLinkNamesTheVersion) {
    EXPECT_EQ(apk_url_path(), "/DisplayMaster-" DM_VERSION ".apk");
    EXPECT_EQ(classify_apk_request(apk_url_path()), ApkRequest::Current);
}

TEST(ApkDownload, OlderLinksAreSentOnToTheCurrentOne) {
    // Apps and QR codes up to 0.7.1, and an app that still holds the link of an earlier version.
    EXPECT_EQ(classify_apk_request("/DisplayMaster.apk"), ApkRequest::Moved);
    EXPECT_EQ(classify_apk_request("/DisplayMaster-0.0.1.apk"), ApkRequest::Moved);
    EXPECT_EQ(classify_apk_request("/DisplayMaster-0.0.1-test1.apk"), ApkRequest::Moved);
}

TEST(ApkDownload, AnythingElseIsUnknown) {
    for (const char* path : {"/", "", "/favicon.ico", "/DisplayMaster-.apk", "/DisplayMaster.apk?x=1",
                             "/displaymaster.apk", "/DisplayMaster-0.7.1.apk/x", "/x/DisplayMaster-0.7.1.apk"})
        EXPECT_EQ(classify_apk_request(path), ApkRequest::Unknown) << path;
}
