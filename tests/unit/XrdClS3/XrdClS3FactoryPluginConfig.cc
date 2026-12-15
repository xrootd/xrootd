//------------------------------------------------------------------------------
// Tests of the settings of the S3 plug-in in the files of client.plugins.d.
// The plug-in reads its settings once in a process, at the first file or
// filesystem. Thus these tests have their own executable, which gives the
// files and makes a filesystem only once.
//------------------------------------------------------------------------------

#include "gtest/gtest.h"
#include "XrdClS3/XrdClS3Factory.hh"

#include "XrdCl/XrdClDefaultEnv.hh"
#include "XrdCl/XrdClEnv.hh"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <string>

#include <stdlib.h>

extern "C" void *XrdClGetPlugIn(const void *arg);

using namespace XrdClS3;

namespace {

class FactoryPluginConfigTest : public testing::Test {
protected:
    static void SetUpTestSuite()
    {
        static std::once_flag once;
        std::call_once(once, Configure);
    }

    // The keys of a bucket, as "<access>:<secret>", or "error"
    static std::string Keys(const std::string &bucket)
    {
        std::string err_msg;
        auto [access, secret, ok] = Factory::GetCredentialsForBucket(bucket, err_msg);
        return ok ? access + ":" + secret : "error";
    }

private:
    static void Configure()
    {
        auto dir = std::filesystem::temp_directory_path() / "factory_plugin_config.XXXXXX";
        tempdir = dir.string();
        ASSERT_NE(mkdtemp(tempdir.data()), nullptr);
        // The factory reads the key files when a test asks for the keys
        std::atexit([] { std::filesystem::remove_all(tempdir); });

        Write("access", "default_access");
        Write("secret", "default_secret");
        Write("access.a", "bucket_a_access");
        Write("secret.a", "bucket_a_secret");

        // A shell variable supersedes the files
        static const char *shell[] = {
            "XRDCLS3_MKDIRSENTINEL", "XRDCLS3_ENDPOINT", "XRDCLS3_URLSTYLE",
            "XRDCLS3_REGION", "XRDCLS3_ACCESSKEYLOCATION",
            "XRDCLS3_SECRETKEYLOCATION", "XRDCLS3_BUCKETCONFIGS"};
        std::map<std::string, std::string> saved;
        for (auto name : shell) {
            if (auto value = getenv(name)) saved[name] = value;
            unsetenv(name);
        }

        // Values of the code: a file supersedes the region, and no file
        // gives the mkdir sentinel
        auto env = XrdCl::DefaultEnv::GetEnv();
        env->PutString("XrdClS3Region", "code-region");
        env->PutString("XrdClS3MkdirSentinel", ".code-sentinel");

        // The plug-in manager gives the file of the directory with the
        // highest priority first
        const std::map<std::string, std::string> first{
            {"url", "s3://*"},
            {"lib", "libXrdClS3.so"},
            {"enable", "true"},
            {"xrdcls3urlstyle", "virtual"},
            {"XRDCLS3_ENDPOINT", "s3.example.org"},
            {"XrdClS3Region", "region-1"},
            {"XrdClS3BucketConfigs", "a, b"},
            {"XrdClS3aBucketName", "bucket-a"},
            {"XrdClS3aAccessKeyLocation", Path("access.a")},
            {"XrdClS3aSecretKeyLocation", Path("secret.a")},
            {"xrdcls3bbucketname", "bucket-b"},
            // An empty value counts as no value
            {"XrdClS3MkdirSentinel", ""},
        };
        const std::map<std::string, std::string> second{
            {"url", "s3://*"},
            {"lib", "libXrdClS3.so"},
            {"enable", "true"},
            {"XrdClS3UrlStyle", "path"},
            // The name of the setting, after its shell name in the first file
            {"XrdClS3Endpoint", "s3.other.org"},
            {"XrdClS3AccessKeyLocation", Path("access")},
            {"XrdClS3SecretKeyLocation", Path("secret")},
        };

        std::unique_ptr<Factory> factory1(static_cast<Factory *>(XrdClGetPlugIn(&first)));
        std::unique_ptr<Factory> factory2(static_cast<Factory *>(XrdClGetPlugIn(&second)));
        ASSERT_NE(factory1, nullptr);
        ASSERT_NE(factory2, nullptr);
        std::unique_ptr<XrdCl::FileSystemPlugIn> fs(factory2->CreateFileSystem("s3://mybucket/"));
        ASSERT_NE(fs, nullptr);

        for (const auto &[name, value] : saved) setenv(name.c_str(), value.c_str(), 1);
    }

    static std::string Path(const std::string &name)
    {
        return (std::filesystem::path(tempdir) / name).string();
    }

    static void Write(const std::string &name, const std::string &contents)
    {
        std::ofstream(Path(name)) << contents;
    }

    static inline std::string tempdir;
};

TEST_F(FactoryPluginConfigTest, KeepsTheFirstValueOfAKeyInSeveralFiles)
{
    // virtual from the first file, not path from the second, and the
    // endpoint of the first file under the name of its shell variable, not
    // the endpoint of the second file under the name of the setting
    std::string https_url;
    auto st = Factory::GenerateHttpUrl("s3://mybucket/key", https_url, nullptr);
    ASSERT_TRUE(st.IsOK()) << st.ToStr();
    EXPECT_EQ(https_url, "https://mybucket.region-1.s3.example.org/key");
}

TEST_F(FactoryPluginConfigTest, TakesTheKeysThatOnlyALaterFileGives)
{
    EXPECT_EQ(Keys("other-bucket"), "default_access:default_secret");
}

TEST_F(FactoryPluginConfigTest, ReadsAListOfBucketsSeparatedByCommas)
{
    EXPECT_EQ(Keys("bucket-a"), "bucket_a_access:bucket_a_secret");
    EXPECT_EQ(Keys("bucket-b"), ":");
}

// The first file gives the sentinel with an empty value
TEST_F(FactoryPluginConfigTest, KeepsAValueOfTheCodeThatNoFileGives)
{
    EXPECT_EQ(Factory::GetMkdirSentinel(), ".code-sentinel");
}

}
