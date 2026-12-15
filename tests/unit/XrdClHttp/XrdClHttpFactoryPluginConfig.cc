//------------------------------------------------------------------------------
// Tests of the settings of the HTTP plug-in in the files of client.plugins.d.
// The plug-in reads its settings once in a process, at the first file or
// filesystem. Thus these tests have their own executable, which gives the
// files and makes a filesystem only once.
//------------------------------------------------------------------------------

#include "XrdClHttp/XrdClHttpFactory.hh"
#include "XrdClHttp/XrdClHttpUtil.hh"

#include "XrdCl/XrdClDefaultEnv.hh"
#include "XrdCl/XrdClEnv.hh"

#include <gtest/gtest.h>

#include <cstdlib>
#include <map>
#include <memory>
#include <mutex>
#include <string>

#include <stdlib.h>

extern "C" void *XrdClGetPlugIn(const void *arg);

using namespace XrdClHttp;

namespace {

class FactoryPluginConfigTest : public testing::Test {
protected:
    static void SetUpTestSuite()
    {
        static std::once_flag once;
        std::call_once(once, Configure);
    }

private:
    static void Configure()
    {
        // A shell variable supersedes the files
        static const char *shell[] = {
            "XRD_HTTPSTALLTIMEOUT", "XRD_HTTPNUMTHREADS", "XRD_HTTPCERTFILE",
            "XRD_HTTPCERTDIR", "XRD_HTTPSLOWRATEBYTESSEC", "XRD_HTTPHEADERS",
            "BEARER_TOKEN", "BEARER_TOKEN_FILE"};
        std::map<std::string, std::string> saved;
        for (auto name : shell) {
            if (auto value = getenv(name)) saved[name] = value;
            unsetenv(name);
        }

        // Values of the code: a file supersedes the stall timeout, and no
        // file gives the directory of the CA certificates. The headers of
        // the code, which xrdcp sets for --header, supersede the files.
        auto env = XrdCl::DefaultEnv::GetEnv();
        env->PutInt("HttpStallTimeout", 99);
        env->PutString("HttpCertDir", "/code/certificates");
        env->PutString("HttpHeaders", "X-Code: code");

        // The plug-in manager gives the file of the directory with the
        // highest priority first
        const std::map<std::string, std::string> first{
            {"url", "https://*"},
            {"lib", "libXrdClHttp.so"},
            {"enable", "true"},
            {"HttpStallTimeout", "42"},
            {"XRD_HTTPCERTFILE", "/first/ca-bundle.crt"},
            {"BEARER_TOKEN_FILE", "/first/token"},
            // An empty value counts as no value
            {"HttpSlowRateBytesSec", ""},
        };
        const std::map<std::string, std::string> second{
            {"url", "http://*;dav://*;davs://*"},
            {"lib", "libXrdClHttp.so"},
            {"enable", "true"},
            {"httpstalltimeout", "7"},
            {"HttpCertFile", "/second/ca-bundle.crt"},
            {"HttpNumThreads", "3"},
            {"BearerTokenFile", "/second/token"},
            {"bearertoken", "second-token"},
            {"HttpHeaders", "X-File: second"},
            {"HttpSlowRateBytesSec", "1000"},
        };

        std::unique_ptr<Factory> factory1(static_cast<Factory *>(XrdClGetPlugIn(&first)));
        std::unique_ptr<Factory> factory2(static_cast<Factory *>(XrdClGetPlugIn(&second)));
        ASSERT_NE(factory1, nullptr);
        ASSERT_NE(factory2, nullptr);
        std::unique_ptr<XrdCl::FileSystemPlugIn> fs(factory2->CreateFileSystem("https://example.com/"));
        ASSERT_NE(fs, nullptr);

        for (const auto &[name, value] : saved) setenv(name.c_str(), value.c_str(), 1);
    }
};

TEST_F(FactoryPluginConfigTest, KeepsTheFirstValueOfAKeyInSeveralFiles)
{
    // 42 from the first file, not 7 from the second or 99 from the code
    int stall_timeout = 0;
    ASSERT_TRUE(XrdCl::DefaultEnv::GetEnv()->GetInt("HttpStallTimeout", stall_timeout));
    EXPECT_EQ(stall_timeout, 42);

    // The first file names the setting by its shell variable
    std::string cert_file;
    ASSERT_TRUE(XrdCl::DefaultEnv::GetEnv()->GetString("HttpCertFile", cert_file));
    EXPECT_EQ(cert_file, "/first/ca-bundle.crt");
}

TEST_F(FactoryPluginConfigTest, TakesTheKeysThatOnlyALaterFileGives)
{
    int num_threads = 0;
    ASSERT_TRUE(XrdCl::DefaultEnv::GetEnv()->GetInt("HttpNumThreads", num_threads));
    EXPECT_EQ(num_threads, 3);
}

TEST_F(FactoryPluginConfigTest, KeepsAValueOfTheCodeThatNoFileGives)
{
    std::string cert_dir;
    ASSERT_TRUE(XrdCl::DefaultEnv::GetEnv()->GetString("HttpCertDir", cert_dir));
    EXPECT_EQ(cert_dir, "/code/certificates");
}

TEST_F(FactoryPluginConfigTest, TakesTheValueOfALaterFileForAnEmptyValue)
{
    int slow_rate = 0;
    ASSERT_TRUE(XrdCl::DefaultEnv::GetEnv()->GetInt("HttpSlowRateBytesSec", slow_rate));
    EXPECT_EQ(slow_rate, 1000);
}

TEST_F(FactoryPluginConfigTest, ReadsTheTokenSettingsFromTheFiles)
{
    std::string token_file;
    ASSERT_TRUE(XrdCl::DefaultEnv::GetEnv()->GetString("BearerTokenFile", token_file));
    EXPECT_EQ(token_file, "/first/token");

    // The token comes before the token file
    EXPECT_EQ(XrdClHttp::GetBearerToken(nullptr), "second-token");
}

TEST_F(FactoryPluginConfigTest, KeepsTheHeadersOfTheCode)
{
    std::string headers;
    ASSERT_TRUE(XrdCl::DefaultEnv::GetEnv()->GetString("HttpHeaders", headers));
    EXPECT_EQ(headers, "X-Code: code");
}

}
