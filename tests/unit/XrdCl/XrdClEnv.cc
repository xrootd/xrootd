#undef NDEBUG

#include <XrdCl/XrdClConstants.hh>
#include <XrdCl/XrdClDefaultEnv.hh>
#include <XrdCl/XrdClEnv.hh>
#include <gtest/gtest.h>

#include <cstdlib>
#include <map>
#include <string>

using XrdCl::Env;

class EnvTest : public ::testing::Test {
protected:
  void SetUp() override {
    XrdCl::DefaultEnv::SetLogLevel("Dump");

    unsetenv("XRD_TEST_INVALID");

    setenv("XRD_TEST_INT", "42", 1);
    setenv("XRD_TEST_STRING", "XRootD", 1);
  }

  Env e;
};

TEST_F(EnvTest, StoresIntsAndKeepsTheValuesImportedFromTheEnvironment) {
  // get by default value
  int ParallelEvtLoop = 0;
  EXPECT_TRUE(e.GetDefaultIntValue("ParallelEvtLoop", ParallelEvtLoop));
  EXPECT_EQ(ParallelEvtLoop, XrdCl::DefaultParallelEvtLoop);

  // get/put by normalized name
  int test_int = 0;
  EXPECT_TRUE(e.PutInt("test_int", -1));
  EXPECT_TRUE(e.GetInt("test_int", test_int));
  EXPECT_EQ(test_int, -1);

  // get/put by environment name
  EXPECT_TRUE(e.PutInt("XRD_TEST_INT", 0));
  EXPECT_TRUE(e.GetInt("XRD_TEST_INT", test_int));
  EXPECT_EQ(test_int, 0);

  // imported value, should not be overriden
  EXPECT_TRUE(e.ImportInt("test_int", "XRD_TEST_INT"));
  EXPECT_FALSE(e.PutInt("XRD_TEST_INT", 1));
  EXPECT_TRUE(e.GetInt("XRD_TEST_INT", test_int));
  EXPECT_EQ(test_int, 42);

  // should return false if importing unset environment variable
  int test_invalid = 1729;
  EXPECT_FALSE(e.ImportInt("test_invalid", "XRD_TEST_INVALID"));
  EXPECT_FALSE(e.GetInt("XRD_TEST_INVALID", test_invalid));
  EXPECT_EQ(test_invalid, 1729); // unchanged

  // should return false if value imported is not an integer
  EXPECT_FALSE(e.ImportInt("test_string", "XRD_TEST_STRING"));
}

TEST_F(EnvTest, StoresStringsAndKeepsTheValuesImportedFromTheEnvironment) {
  std::string str;

  // get by default value
  EXPECT_FALSE(e.GetDefaultStringValue("DoesNotExist", str));
  EXPECT_TRUE(e.GetDefaultStringValue("XRD_CPRETRYPOLICY", str));
  EXPECT_EQ(str, XrdCl::DefaultCpRetryPolicy);

  // get/put by normalized name
  EXPECT_TRUE(e.PutString("test_string", "hello1"));
  EXPECT_TRUE(e.GetString("test_string", str));
  EXPECT_EQ(str, "hello1");

  EXPECT_TRUE(e.PutString("XRD_TEST_STRING", "hello2"));
  EXPECT_TRUE(e.GetString("test_string", str));
  EXPECT_EQ(str, "hello2");

  // get/put by environment name
  EXPECT_TRUE(e.PutString("XRD_TEST_STRING", "hello3"));
  EXPECT_TRUE(e.GetString("XRD_TEST_STRING", str));
  EXPECT_EQ(str, "hello3");

  EXPECT_TRUE(e.PutString("test_string", "hello4"));
  EXPECT_TRUE(e.GetString("XRD_TEST_STRING", str));
  EXPECT_EQ(str, "hello4");

  // imported value, should not be overriden
  EXPECT_TRUE(e.ImportString("test_string", "XRD_TEST_STRING"));
  EXPECT_FALSE(e.PutString("XRD_TEST_STRING", "hello5"));
  EXPECT_FALSE(e.PutString("test_string", "hello6"));
  EXPECT_TRUE(e.GetString("XRD_TEST_STRING", str));
  EXPECT_EQ(str, "XRootD");

  // should return false if importing unset environment variable
  str = "valid";
  EXPECT_FALSE(e.ImportString("test_invalid", "XRD_TEST_INVALID"));
  EXPECT_FALSE(e.GetString("XRD_TEST_INVALID", str));
  EXPECT_EQ(str, "valid");
}

TEST_F(EnvTest, GetPtrReturnsThePointerThatPutPtrStored) {
  void *ptr = nullptr;

  EXPECT_FALSE(e.GetPtr("XRD_TEST_INVALID", ptr));
  EXPECT_EQ(ptr, nullptr);

  EXPECT_TRUE(e.PutPtr("gStream", this));
  EXPECT_TRUE(e.GetPtr("gStream", ptr));
  EXPECT_EQ(ptr, this);
}

TEST_F(EnvTest, ImportIntRejectsANumberOutOfTheRangeOfInt) {
  int value = 1729;

  setenv("XRD_TEST_INT_BIG", "4294967304", 1);
  EXPECT_FALSE(e.ImportInt("test_int_big", "XRD_TEST_INT_BIG"));
  EXPECT_FALSE(e.GetInt("test_int_big", value));
  EXPECT_EQ(value, 1729);

  setenv("XRD_TEST_INT_BIG", "-2147483649", 1);
  EXPECT_FALSE(e.ImportInt("test_int_big", "XRD_TEST_INT_BIG"));
  unsetenv("XRD_TEST_INT_BIG");
}

TEST_F(EnvTest, UnifyKeyIgnoresTheCaseAndTheXrdPrefix) {
  EXPECT_EQ(Env::UnifyKey("XRD_HttpCertFile"), "httpcertfile");
  EXPECT_EQ(Env::UnifyKey("xrd_httpcertfile"), "httpcertfile");
  EXPECT_EQ(Env::UnifyKey("XRDCLS3_ENDPOINT"), "xrdcls3_endpoint");
  // Bytes of 0x80 and more stay as they are
  EXPECT_EQ(Env::UnifyKey("K\xC3\x89Y"), "k\xC3\x89y");
}

// The shell, then the plug-in file, then a value of the code, then the default
TEST_F(EnvTest, ResolveStringTakesTheFirstSourceWithAValue) {
  const Env::PluginConfigs files{{
      {"res_shell", "file"}, {"RES_FILE", "file"}}};
  std::string value;

  setenv("XRD_TEST_RES_SHELL", "shell", 1);
  e.PutString("res_shell", "code");
  EXPECT_TRUE(e.ResolveString("res_shell", "XRD_TEST_RES_SHELL", &files, value, "default"));
  EXPECT_EQ(value, "shell");
  unsetenv("XRD_TEST_RES_SHELL");

  e.PutString("res_file", "code");
  EXPECT_TRUE(e.ResolveString("res_file", "XRD_TEST_RES_FILE", &files, value, "default"));
  EXPECT_EQ(value, "file");
  EXPECT_TRUE(e.GetString("res_file", value));
  EXPECT_EQ(value, "file");

  e.PutString("res_code", "code");
  EXPECT_TRUE(e.ResolveString("res_code", "XRD_TEST_RES_CODE", &files, value, "default"));
  EXPECT_EQ(value, "code");

  EXPECT_FALSE(e.ResolveString("res_default", "XRD_TEST_RES_DEFAULT", &files, value, "default"));
  EXPECT_EQ(value, "default");
  EXPECT_TRUE(e.GetString("res_default", value));
  EXPECT_EQ(value, "default");

  EXPECT_FALSE(e.ResolveString("res_nofile", "", nullptr, value, "default"));
  EXPECT_EQ(value, "default");
}

TEST_F(EnvTest, ResolveIntTakesTheFirstSourceWithAValue) {
  const Env::PluginConfigs files{{
      {"res_int_shell", "2"}, {"res_int_file", "0x10"}, {"res_int_big", "4294967304"}}};
  int value = 0;

  setenv("XRD_TEST_RES_INT_SHELL", "1", 1);
  e.PutInt("res_int_shell", 3);
  EXPECT_TRUE(e.ResolveInt("res_int_shell", "XRD_TEST_RES_INT_SHELL", &files, value, 4));
  EXPECT_EQ(value, 1);
  unsetenv("XRD_TEST_RES_INT_SHELL");

  e.PutInt("res_int_file", 3);
  EXPECT_TRUE(e.ResolveInt("res_int_file", "XRD_TEST_RES_INT_FILE", &files, value, 4));
  EXPECT_EQ(value, 16);

  // A stored zero is a value
  e.PutInt("res_int_code", 0);
  EXPECT_TRUE(e.ResolveInt("res_int_code", "XRD_TEST_RES_INT_CODE", &files, value, 4));
  EXPECT_EQ(value, 0);

  EXPECT_FALSE(e.ResolveInt("res_int_default", "XRD_TEST_RES_INT_DEFAULT", &files, value, 4));
  EXPECT_EQ(value, 4);
  EXPECT_TRUE(e.GetInt("res_int_default", value));
  EXPECT_EQ(value, 4);

  // A number of the file out of the range of int is not used
  EXPECT_FALSE(e.ResolveInt("res_int_big", "XRD_TEST_RES_INT_BIG", &files, value, 4));
  EXPECT_EQ(value, 4);
}

TEST_F(EnvTest, ResolveFindsAPluginKeyByTheNameOfTheShellVariable) {
  const Env::PluginConfigs files{{
      {"XRDCLS3_TESTENDPOINT", "s3.example.org"}, {"xrd_TESTCASE", "any case"}}};
  std::string value;

  EXPECT_TRUE(e.ResolveString("XrdClS3TestEndpoint", "XRDCLS3_TESTENDPOINT", &files, value));
  EXPECT_EQ(value, "s3.example.org");

  EXPECT_TRUE(e.ResolveString("TestCase", "", &files, value));
  EXPECT_EQ(value, "any case");
}

// The first file decides, whatever name of the setting it uses
TEST_F(EnvTest, ResolveTakesTheFirstFileWhateverTheNameOfTheSetting) {
  const Env::PluginConfigs files{
      {{"XRD_TEST_RES_ORDER", "first"}, {"res_order_int", "1"}},
      {{"res_order", "second"}, {"XRD_TEST_RES_ORDER_INT", "2"}}};
  std::string value;
  int intValue = 0;

  EXPECT_TRUE(e.ResolveString("res_order", "XRD_TEST_RES_ORDER", &files, value));
  EXPECT_EQ(value, "first");
  EXPECT_TRUE(e.ResolveInt("res_order_int", "XRD_TEST_RES_ORDER_INT", &files, intValue));
  EXPECT_EQ(intValue, 1);
}

// An empty value counts as no value, as in the shell
TEST_F(EnvTest, ResolveSkipsAnEmptyValueOfAnEarlierFile) {
  const Env::PluginConfigs files{
      {{"res_empty", ""}}, {{"res_empty", "second"}}, {{"res_empty", "third"}}};
  std::string value;

  EXPECT_TRUE(e.ResolveString("res_empty", "XRD_TEST_RES_EMPTY", &files, value, "default"));
  EXPECT_EQ(value, "second");
}

// A file should give a setting once. For two names in one file, the first
// name in byte order wins: upper case comes before lower case.
TEST_F(EnvTest, ResolveTakesTheFirstNameInByteOrderInOneFile) {
  const Env::PluginConfigs files{
      {{"res_names", "lower"}, {"XRD_TEST_RES_NAMES", "shell name"}, {"Res_Names", "mixed"}},
      {{"res_names", "second"}}};
  std::string value;

  EXPECT_TRUE(e.ResolveString("res_names", "XRD_TEST_RES_NAMES", &files, value));
  EXPECT_EQ(value, "mixed");
}

// DefaultEnv stores the settings of the plug-ins in client.conf as strings
TEST_F(EnvTest, ResolveIntReadsAnIntegerStoredAsAString) {
  int value = 0;

  e.PutString("res_int_conf", "0x20");
  EXPECT_TRUE(e.ResolveInt("res_int_conf", "XRD_TEST_RES_INT_CONF", nullptr, value, 4));
  EXPECT_EQ(value, 32);

  e.PutString("res_int_conf_bad", "many");
  EXPECT_FALSE(e.ResolveInt("res_int_conf_bad", "XRD_TEST_RES_INT_CONF_BAD", nullptr, value, 4));
  EXPECT_EQ(value, 4);
}
