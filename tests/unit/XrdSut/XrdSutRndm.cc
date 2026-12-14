#include "XrdSut/XrdSutRndm.hh"
#include "XrdOuc/XrdOucString.hh"

#include <cerrno>
#include <memory>
#include <string>

#include <gtest/gtest.h>

namespace {

const char *letnumChars =
  "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789";
const char *hexChars = "0123456789ABCDEFabcdef";
const char *cryptChars =
  "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789./";

std::string Random(int opt, int len)
{
  XrdOucString s;
  EXPECT_EQ(XrdSutRndm::GetString(opt, len, s), 0);
  return s.c_str() ? s.c_str() : "";
}

} // namespace

TEST(RndmTest, InitSucceeds)
{
  EXPECT_TRUE(XrdSutRndm::Init());
  EXPECT_TRUE(XrdSutRndm::Init(true));
  XrdSutRndm rndm;
  EXPECT_TRUE(XrdSutRndm::fgInit);
}

TEST(RndmTest, GetStringGivesPrintableCharacters)
{
  std::string s = Random(0, 256);
  ASSERT_EQ(s.size(), 256u);
  for (char c : s)
    EXPECT_TRUE(c > 0x20 && c < 0x7f) << static_cast<int>(c);
}

TEST(RndmTest, GetStringGivesLettersAndNumbers)
{
  std::string s = Random(1, 256);
  ASSERT_EQ(s.size(), 256u);
  EXPECT_EQ(s.find_first_not_of(letnumChars), std::string::npos) << s;
}

TEST(RndmTest, GetStringGivesHexDigits)
{
  std::string s = Random(2, 256);
  ASSERT_EQ(s.size(), 256u);
  EXPECT_EQ(s.find_first_not_of(hexChars), std::string::npos) << s;
}

TEST(RndmTest, GetStringGivesCryptCharacters)
{
  std::string s = Random(3, 256);
  ASSERT_EQ(s.size(), 256u);
  EXPECT_EQ(s.find_first_not_of(cryptChars), std::string::npos) << s;
}

TEST(RndmTest, GetStringUsesAnyCharacterForUnknownOption)
{
  std::string s = Random(7, 64);
  EXPECT_EQ(s.size(), 64u);
}

TEST(RndmTest, GetStringAcceptsNameOfOption)
{
  XrdOucString s;
  EXPECT_EQ(XrdSutRndm::GetString("hex", 64, s), 0);
  EXPECT_EQ(std::string(s.c_str()).find_first_not_of(hexChars), std::string::npos);
  EXPECT_EQ(XrdSutRndm::GetString("LetNum", 64, s), 0);
  EXPECT_EQ(std::string(s.c_str()).find_first_not_of(letnumChars), std::string::npos);
  EXPECT_EQ(XrdSutRndm::GetString("crypt", 64, s), 0);
  EXPECT_EQ(std::string(s.c_str()).find_first_not_of(cryptChars), std::string::npos);
  EXPECT_EQ(XrdSutRndm::GetString("Any", 64, s), 0);
  EXPECT_EQ(s.length(), 64);
}

TEST(RndmTest, GetStringOfZeroLengthIsEmpty)
{
  XrdOucString s("old");
  EXPECT_EQ(XrdSutRndm::GetString(1, 0, s), 0);
  EXPECT_EQ(s.length(), 0);
}

TEST(RndmTest, GetStringRejectsNegativeLength)
{
  XrdOucString s;
  errno = 0;
  EXPECT_EQ(XrdSutRndm::GetString(1, -1, s), -1);
  EXPECT_EQ(errno, EINVAL);
}

TEST(RndmTest, GetBufferGivesBytesOfLength)
{
  std::unique_ptr<char[]> buffer(XrdSutRndm::GetBuffer(1000));
  ASSERT_NE(buffer, nullptr);
}

TEST(RndmTest, GetBufferWithOptionGivesHexDigits)
{
  std::unique_ptr<char[]> buffer(XrdSutRndm::GetBuffer(256, 2));
  ASSERT_NE(buffer, nullptr);
  std::string s(buffer.get(), 256);
  EXPECT_EQ(s.find_first_not_of(hexChars), std::string::npos) << s;
}

TEST(RndmTest, GetBufferWithOptionGivesCryptCharacters)
{
  std::unique_ptr<char[]> buffer(XrdSutRndm::GetBuffer(256, 3));
  ASSERT_NE(buffer, nullptr);
  std::string s(buffer.get(), 256);
  EXPECT_EQ(s.find_first_not_of(cryptChars), std::string::npos) << s;
}

TEST(RndmTest, GetBufferRejectsNegativeLength)
{
  errno = 0;
  EXPECT_EQ(XrdSutRndm::GetBuffer(-1), nullptr);
  EXPECT_EQ(errno, EINVAL);
}

TEST(RndmTest, GetRndmTagGivesEightCryptCharacters)
{
  XrdOucString tag;
  EXPECT_EQ(XrdSutRndm::GetRndmTag(tag), 0);
  std::string s(tag.c_str());
  EXPECT_EQ(s.size(), 8u);
  EXPECT_EQ(s.find_first_not_of(cryptChars), std::string::npos) << s;
}

TEST(RndmTest, GetUIntGivesDifferentValues)
{
  unsigned int first = XrdSutRndm::GetUInt();
  bool changed = false;
  for (int i = 0; i < 16 && !changed; i++)
    changed = XrdSutRndm::GetUInt() != first;
  EXPECT_TRUE(changed);
}
