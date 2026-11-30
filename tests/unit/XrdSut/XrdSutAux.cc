#include "XrdSut/XrdSutAux.hh"
#include "XrdSut/XrdSutTrace.hh"
#include "XrdOuc/XrdOucString.hh"

#include "Helpers.hh"

#include <fcntl.h>
#include <pwd.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <climits>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>

#include <gtest/gtest.h>

namespace fs = std::filesystem;

namespace {

// Give std::cin a fixed input for the life of the object
class ScopedInput {
public:
  explicit ScopedInput(const std::string &text) : input(text)
  {
    saved = std::cin.rdbuf(input.rdbuf());
  }

  ~ScopedInput() { std::cin.rdbuf(saved); }

private:
  std::istringstream input;
  std::streambuf *saved;
};

using AuxDirTest = TempDirTest;

} // namespace

TEST(AuxTest, BuckStrGivesNameOfType)
{
  EXPECT_STREQ(XrdSutBuckStr(kXRS_none), "kXRS_none");
  EXPECT_STREQ(XrdSutBuckStr(kXRS_inactive), "kXRS_inactive");
  EXPECT_STREQ(XrdSutBuckStr(kXRS_cryptomod), "kXRS_cryptomod");
  EXPECT_STREQ(XrdSutBuckStr(kXRS_x509), "kXRS_x509");
  EXPECT_STREQ(XrdSutBuckStr(kXRS_reserved), "kXRS_reserved");
}

TEST(AuxTest, BuckStrGivesUnknownForOtherTypes)
{
  EXPECT_STREQ(XrdSutBuckStr(-1), "Unknown");
  EXPECT_STREQ(XrdSutBuckStr(2), "Unknown");
  EXPECT_STREQ(XrdSutBuckStr(5), "Unknown");
  EXPECT_STREQ(XrdSutBuckStr(kXRS_cryptomod - 1), "Unknown");
  EXPECT_STREQ(XrdSutBuckStr(kXRS_reserved + 1), "Unknown");
}

TEST(AuxTest, SetTraceSetsTheLevels)
{
  XrdSutSetTrace(sutTRACE_Notify);
  ASSERT_NE(sutTrace, nullptr);
  EXPECT_EQ(sutTrace->What, sutTRACE_Notify);
  XrdSutSetTrace(sutTRACE_Debug);
  EXPECT_EQ(sutTrace->What, sutTRACE_Notify | sutTRACE_Debug);
  XrdSutSetTrace(sutTRACE_Dump);
  EXPECT_EQ(sutTrace->What, sutTRACE_ALL);
  XrdSutSetTrace(0);
  EXPECT_EQ(sutTrace->What, 0);
}

TEST(AuxTest, MemSetFillsTheBuffer)
{
  char buffer[4] = {'a', 'b', 'c', 'd'};
  XrdSutMemSet(buffer, 'x', 3);
  EXPECT_EQ(std::string(buffer, 4), "xxxd");
}

TEST(AuxTest, ToHexGivesTwoDigitsForEachByte)
{
  const char in[] = {'\x00', '\x0f', '\x7f', '\x80', '\xff'};
  char out[11];
  EXPECT_EQ(XrdSutToHex(in, 5, out), 0);
  EXPECT_STREQ(out, "000f7f80ff");
}

TEST(AuxTest, ToHexOfNoBytesGivesEmptyString)
{
  char out[1] = {'x'};
  EXPECT_EQ(XrdSutToHex("", 0, out), 0);
  EXPECT_STREQ(out, "");
}

TEST(AuxTest, ToHexRejectsNullArguments)
{
  char out[3];
  errno = 0;
  EXPECT_EQ(XrdSutToHex(nullptr, 1, out), -1);
  EXPECT_EQ(errno, EINVAL);
  EXPECT_EQ(XrdSutToHex("a", 1, nullptr), -1);
}

TEST(AuxTest, FromHexGivesTheBytes)
{
  char out[5];
  int len = 0;
  EXPECT_EQ(XrdSutFromHex("000f7F80ff", out, len), 0);
  EXPECT_EQ(std::string(out, len), std::string("\x00\x0f\x7f\x80\xff", 5));
}

TEST(AuxTest, FromHexReadsLastDigitOfOddLengthAlone)
{
  char out[2];
  int len = 0;
  EXPECT_EQ(XrdSutFromHex("abc", out, len), 0);
  EXPECT_EQ(std::string(out, len), std::string("\xab\x0c", 2));
}

TEST(AuxTest, FromHexRejectsOtherCharacters)
{
  char out[2];
  int len = 0;
  errno = 0;
  EXPECT_EQ(XrdSutFromHex("zz", out, len), -1);
  EXPECT_EQ(errno, EINVAL);
}

TEST(AuxTest, FromHexRejectsNullArguments)
{
  char out[2];
  int len = 7;
  EXPECT_EQ(XrdSutFromHex(nullptr, out, len), -1);
  EXPECT_EQ(len, 0);
  EXPECT_EQ(XrdSutFromHex("00", nullptr, len), -1);
}

TEST(AuxTest, TimeStringGivesLengthOfBufferForMinusOne)
{
  EXPECT_EQ(XrdSutTimeString(-1, nullptr), 19);
}

TEST(AuxTest, TimeStringRejectsInvalidArguments)
{
  char st[20];
  EXPECT_EQ(XrdSutTimeString(-2, st), -1);
  EXPECT_EQ(XrdSutTimeString(0, nullptr), -1);
}

TEST(AuxTest, TimeStringGivesDateAndTime)
{
  ScopedEnv tz("TZ", "UTC");
  char st[20];
  EXPECT_EQ(XrdSutTimeString(1145869823, st), 0);
  EXPECT_STREQ(st, "24Apr2006:09:10:23");
}

TEST(AuxTest, TimeStringPadsWithZeros)
{
  ScopedEnv tz("TZ", "UTC");
  char st[20];
  EXPECT_EQ(XrdSutTimeString(1144198923, st), 0);
  EXPECT_STREQ(st, "05Apr2006:01:02:03");
}

TEST(AuxTest, TimeStringWithOptionOneGivesCompactForm)
{
  ScopedEnv tz("TZ", "UTC");
  char st[20];
  EXPECT_EQ(XrdSutTimeString(1144198923, st, 1), 0);
  EXPECT_STREQ(st, "05Apr2006-010203");
}

TEST(AuxTest, ExpandKeepsAbsolutePath)
{
  XrdOucString path("/a/b");
  EXPECT_EQ(XrdSutExpand(path), 0);
  EXPECT_STREQ(path.c_str(), "/a/b");
}

TEST(AuxTest, ExpandRejectsEmptyPath)
{
  XrdOucString path;
  EXPECT_EQ(XrdSutExpand(path), -EINVAL);
}

TEST(AuxTest, ExpandAddsWorkingDirectoryToRelativePath)
{
  ScopedEnv pwd("PWD", "/work/dir");
  XrdOucString path("a/b");
  EXPECT_EQ(XrdSutExpand(path), 0);
  EXPECT_STREQ(path.c_str(), "/work/dir/a/b");
}

TEST(AuxTest, ExpandFailsForRelativePathWithoutWorkingDirectory)
{
  ScopedEnv pwd("PWD", nullptr);
  XrdOucString path("a/b");
  EXPECT_EQ(XrdSutExpand(path), -ENOENT);
}

TEST(AuxTest, ExpandReplacesTildeWithHomeDirectory)
{
  XrdOucString path("~/a");
  EXPECT_EQ(XrdSutExpand(path), 0);
  EXPECT_EQ(std::string(path.c_str()), std::string(XrdSutHome()) + "/a");
}

TEST(AuxTest, ExpandReplacesLoneTildeWithHomeDirectory)
{
  XrdOucString path("~");
  EXPECT_EQ(XrdSutExpand(path), 0);
  EXPECT_EQ(std::string(path.c_str()), std::string(XrdSutHome()) + "/");
}

TEST(AuxTest, ExpandReplacesTildeUserWithHomeDirectoryOfUser)
{
  struct passwd *pw = getpwuid(getuid());
  ASSERT_NE(pw, nullptr);
  XrdOucString path("~");
  path += pw->pw_name;
  path += "/a";
  EXPECT_EQ(XrdSutExpand(path), 0);
  EXPECT_EQ(std::string(path.c_str()), std::string(pw->pw_dir) + "/a");
}

TEST(AuxTest, ExpandFailsForUnknownUser)
{
  XrdOucString path("~no-such-user-xrdsut/a");
  EXPECT_LT(XrdSutExpand(path), 0);
  EXPECT_STREQ(path.c_str(), "~no-such-user-xrdsut/a");
}

TEST(AuxTest, ResolveReplacesTemplates)
{
  XrdOucString path("/d/<host>/<vo>/<group>/<user>");
  EXPECT_EQ(XrdSutResolve(path, "h", "v", "g", "u"), 0);
  EXPECT_STREQ(path.c_str(), "/d/h/v/g/u");
}

TEST(AuxTest, ResolveKeepsTemplatesWithoutValue)
{
  XrdOucString path("/d/<host>/<user>");
  EXPECT_EQ(XrdSutResolve(path, nullptr, nullptr, nullptr, ""), 0);
  EXPECT_STREQ(path.c_str(), "/d/<host>/<user>");
}

TEST(AuxTest, ResolveReplacesRandomTagWithSixHexDigits)
{
  XrdOucString path("/d/<rtag>");
  EXPECT_EQ(XrdSutResolve(path, nullptr, nullptr, nullptr, nullptr), 0);
  std::string result(path.c_str());
  ASSERT_EQ(result.size(), 9u) << result;
  EXPECT_EQ(result.find_first_not_of("0123456789abcdefABCDEF", 3),
            std::string::npos) << result;
}

TEST(AuxTest, ResolveRejectsEmptyPath)
{
  XrdOucString path;
  EXPECT_EQ(XrdSutResolve(path, "h", "v", "g", "u"), -EINVAL);
}

TEST(AuxTest, HomeIsNotEmpty)
{
  ASSERT_NE(XrdSutHome(), nullptr);
  EXPECT_GT(strlen(XrdSutHome()), 0u);
}

TEST(AuxTest, ParseTimeAddsTheUnits)
{
  EXPECT_EQ(XrdSutParseTime("1d:2h:3m:4s"), 93784);
  EXPECT_EQ(XrdSutParseTime("2y"), 63072000);
  EXPECT_EQ(XrdSutParseTime("90s"), 90);
}

TEST(AuxTest, ParseTimeIgnoresUnknownUnitsAndBareNumbers)
{
  EXPECT_EQ(XrdSutParseTime("5x:1m"), 60);
  EXPECT_EQ(XrdSutParseTime("5"), 0);
}

TEST(AuxTest, ParseTimeOfEmptyStringIsZero)
{
  EXPECT_EQ(XrdSutParseTime(""), 0);
  EXPECT_EQ(XrdSutParseTime(nullptr), 0);
}

TEST(AuxTest, ParseTimeWithOptionOneReadsHoursMinutesSeconds)
{
  EXPECT_EQ(XrdSutParseTime("12:24:35", 1), 44675);
  EXPECT_EQ(XrdSutParseTime("2", 1), 7200);
}

TEST(AuxTest, ParseTimeLimitsResultToMaximumInteger)
{
  EXPECT_EQ(XrdSutParseTime("100y"), INT_MAX);
  EXPECT_EQ(XrdSutParseTime("60y:60y"), INT_MAX);
  EXPECT_EQ(XrdSutParseTime("1000000:0", 1), INT_MAX);
}

TEST(AuxTest, GetLineReadsOneLine)
{
  ScopedInput input("first line\nsecond\n");
  XrdOucString line;
  testing::internal::CaptureStdout();
  EXPECT_EQ(XrdSutGetLine(line, "prompt> "), 10);
  EXPECT_EQ(testing::internal::GetCapturedStdout(), "prompt> ");
  EXPECT_STREQ(line.c_str(), "first line");
}

TEST(AuxTest, AskConfirmGivesDefaultForEmptyAnswer)
{
  ScopedInput input("\n\n");
  testing::internal::CaptureStdout();
  EXPECT_TRUE(XrdSutAskConfirm("Continue?", true));
  EXPECT_FALSE(XrdSutAskConfirm("Continue?", false));
  EXPECT_EQ(testing::internal::GetCapturedStdout(),
            "Continue? [y]: Continue? [n]: ");
}

TEST(AuxTest, AskConfirmAcceptsOtherAnswer)
{
  ScopedInput input("No\nYES\ny\n");
  testing::internal::CaptureStdout();
  EXPECT_FALSE(XrdSutAskConfirm("Continue?", true, "Message\n"));
  EXPECT_TRUE(XrdSutAskConfirm("Continue?", false));
  EXPECT_TRUE(XrdSutAskConfirm(nullptr, false));
  EXPECT_EQ(testing::internal::GetCapturedStdout(),
            "Message\nContinue? [y]: Continue? [n]:  [n]: ");
}

TEST(AuxTest, AskConfirmIgnoresUnknownAnswer)
{
  ScopedInput input("maybe\n");
  testing::internal::CaptureStdout();
  EXPECT_TRUE(XrdSutAskConfirm("Continue?", true));
  testing::internal::GetCapturedStdout();
}

TEST_F(AuxDirTest, MkdirMakesParentDirectories)
{
  fs::path target = dir / "a" / "b" / "c";
  EXPECT_EQ(XrdSutMkdir(target.c_str(), 0755), 0);
  EXPECT_TRUE(fs::is_directory(target));
}

TEST_F(AuxDirTest, MkdirSucceedsForExistingDirectory)
{
  EXPECT_EQ(XrdSutMkdir(dir.c_str(), 0755), 0);
}

TEST_F(AuxDirTest, MkdirWithoutParentsOptionMakesOneDirectory)
{
  EXPECT_EQ(XrdSutMkdir((dir / "a").c_str(), 0755, ""), 0);
  EXPECT_TRUE(fs::is_directory(dir / "a"));
  EXPECT_EQ(XrdSutMkdir((dir / "b" / "c").c_str(), 0755, ""), -1);
}

TEST_F(AuxDirTest, MkdirFailsWhenFileIsInTheWay)
{
  { std::ofstream file(dir / "f"); }
  EXPECT_EQ(XrdSutMkdir((dir / "f" / "a").c_str(), 0755), -1);
}

// Change the working directory for the life of the object
class ScopedCwd {
public:
  explicit ScopedCwd(const fs::path &dir) : saved(fs::current_path())
  {
    fs::current_path(dir);
  }

  ~ScopedCwd() { fs::current_path(saved); }

private:
  fs::path saved;
};

// A daemon which systemd starts has no PWD in its environment
TEST_F(AuxDirTest, MkdirMakesRelativePathInWorkingDirectoryWithoutPwd)
{
  ScopedCwd cwd(dir);
  ScopedEnv pwd("PWD", nullptr);
  EXPECT_EQ(XrdSutMkdir("a/b", 0755), 0);
  EXPECT_TRUE(fs::is_directory(dir / "a" / "b"));
}

TEST_F(AuxDirTest, MkdirFailsForUnknownUser)
{
  ScopedCwd cwd(dir);
  EXPECT_EQ(XrdSutMkdir("~no-such-user-xrdsut/a", 0755), -1);
  EXPECT_TRUE(fs::is_empty(dir));
}

TEST(AuxTest, MkdirRejectsNullOrEmptyPath)
{
  errno = 0;
  EXPECT_EQ(XrdSutMkdir(nullptr), -1);
  EXPECT_EQ(errno, EINVAL);
  errno = 0;
  EXPECT_EQ(XrdSutMkdir(""), -1);
  EXPECT_EQ(errno, EINVAL);
}

TEST_F(AuxDirTest, FileLockerLocksAndUnlocksTheFile)
{
  int fd = open((dir / "lock").c_str(), O_CREAT | O_RDWR, 0600);
  ASSERT_GE(fd, 0);
  {
    XrdSutFileLocker shared(fd, XrdSutFileLocker::kShared);
    EXPECT_TRUE(shared.IsValid());
  }
  {
    XrdSutFileLocker exclusive(fd, XrdSutFileLocker::kExcl);
    EXPECT_TRUE(exclusive.IsValid());
  }
  close(fd);
}

TEST(AuxTest, FileLockerIsNotValidForBadDescriptor)
{
  XrdSutFileLocker locker(-1, XrdSutFileLocker::kExcl);
  EXPECT_FALSE(locker.IsValid());
}
