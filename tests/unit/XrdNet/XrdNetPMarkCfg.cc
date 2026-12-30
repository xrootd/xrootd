//------------------------------------------------------------------------------
// Unit tests for the mark of a client that names no scitag.flow: the VO selects
// the experiment, and the user or the role selects the activity. A client can
// have several VOs and roles, as lists with the same order. The first one counts.
//------------------------------------------------------------------------------

#include "XrdNet/XrdNetPMarkCfg.hh"
#include "XrdOuc/XrdOucStream.hh"
#include "XrdSec/XrdSecEntity.hh"
#include "XrdSys/XrdSysError.hh"
#include "XrdSys/XrdSysLogger.hh"

#include <gtest/gtest.h>

#include <cstdlib>
#include <fcntl.h>
#include <string>
#include <unistd.h>

namespace XrdNetPMarkConfig {extern int ffEcho;}

namespace {

const char *defs = R"({
  "modified": "test",
  "experiments": [
    {"expName": "atlas", "expId": 2, "activities": [
      {"activityName": "production", "activityId": 14},
      {"activityName": "analysis",   "activityId": 9},
      {"activityName": "transfers",  "activityId": 16}]},
    {"expName": "cms", "expId": 3, "activities": [
      {"activityName": "production", "activityId": 14}]}
  ]
})";

const char *directives =
  "pmark use firefly scitag\n"
  "pmark ffdest origin\n"
  "pmark domain any\n"
  "pmark map2exp vo atlas atlas\n"
  "pmark map2exp vo cms cms\n"
  "pmark map2act atlas default transfers\n"
  "pmark map2act atlas role production production\n"
  "pmark map2act atlas user alice analysis\n"
  "pmark defsfile ";

// Write a temporary file and return its path. It is empty after an error.
std::string WriteFile(const std::string &text)
{
  char path[] = "/tmp/pmark-test-XXXXXX";
  int  fd = mkstemp(path);
  if (fd < 0) return "";
  bool isOK = write(fd, text.data(), text.size()) == (ssize_t)text.size();
  close(fd);
  return isOK ? path : "";
}

XrdSysLogger logger(STDERR_FILENO, 0);
XrdSysError  eDest(&logger, "pmark_");

// Parse the text of a configuration file.
bool Parse(const std::string &text)
{
  std::string cfgPath = WriteFile(text);
  int         fd = open(cfgPath.c_str(), O_RDONLY);
  bool        isOK = fd >= 0;

  if (isOK) {
    XrdOucStream config(&eDest);
    config.Attach(fd);
    while (config.GetMyFirstWord())
      if (XrdNetPMarkCfg::Parse(&eDest, config)) isOK = false;
  }
  unlink(cfgPath.c_str());
  return isOK;
}

XrdNetPMark *Configure()
{
  std::string defsPath = WriteFile(defs);
  bool        isOK = Parse(directives + defsPath + "\n"), fatal = false;

  XrdNetPMark *pMark = XrdNetPMarkCfg::Config(&eDest, nullptr, nullptr, fatal);
  unlink(defsPath.c_str());
  return isOK && !fatal ? pMark : nullptr;
}

class PMarkCfgTest : public ::testing::Test
{
protected:
  // The configuration is global, so it is made once.
  void SetUp() override
  {
    static XrdNetPMark *configured = Configure();
    ASSERT_NE(configured, nullptr);
  }

  void Expect(const char *vorg, const char *role, const char *name,
              int experiment, int activity)
  {
    XrdSecEntity client("test");
    std::string  vorgs(vorg), roles(role), names(name);
    client.vorg = &vorgs[0];
    client.role = &roles[0];
    client.name = &names[0];

    int  eCode = -1, aCode = -1;
    bool marked = XrdNetPMarkCfg::getMark(client, "/file", nullptr, eCode, aCode);
    EXPECT_EQ(marked, experiment != 0);
    EXPECT_EQ(eCode, experiment);
    EXPECT_EQ(aCode, activity);
  }
};

} // namespace

TEST_F(PMarkCfgTest, TheVoAndTheRoleSelectTheMark)
{
  Expect("atlas", "production", "bob", 2, 14);
  Expect("atlas", "pilot", "bob", 2, 16);
}

TEST_F(PMarkCfgTest, TheUserHasPriorityOverTheRole)
{
  Expect("atlas", "production", "alice", 2, 9);
}

TEST_F(PMarkCfgTest, TheFirstOfSeveralVosCounts)
{
  Expect("atlas cms", "pilot pilot", "bob", 2, 16);
  Expect("cms atlas", "pilot pilot", "bob", 3, 1);
}

TEST_F(PMarkCfgTest, TheFirstOfSeveralRolesCounts)
{
  Expect("atlas atlas", "production pilot", "bob", 2, 14);
  Expect("atlas atlas", "pilot production", "bob", 2, 16);
}

TEST_F(PMarkCfgTest, AnUnknownVoIsNotMarked)
{
  Expect("dune", "production", "bob", 0, 0);
  Expect("dune atlas", "production production", "bob", 0, 0);
}

// The manual says that less than 30 seconds means none. The specification allows
// an ongoing firefly each 60 seconds or more.
TEST(PMarkEchoTest, TheIntervalIsNoneOrAtLeastAMinute)
{
  const struct {const char *text; int seconds;} cases[] = {
    {"0", 0}, {"10", 0}, {"29", 0}, {"30", 60}, {"59", 60}, {"60", 60},
    {"5m", 300}};

  for (const auto &c : cases) {
    ASSERT_TRUE(Parse(std::string("pmark ffecho ") + c.text + "\n"));
    EXPECT_EQ(XrdNetPMarkConfig::ffEcho, c.seconds) << c.text;
  }
}
