#include "XrdSut/XrdSutPFEntry.hh"

#include "Helpers.hh"

#include <cstdlib>
#include <cstring>
#include <ctime>
#include <string>

#include <gtest/gtest.h>

namespace {

std::string Content(const XrdSutPFBuf &b)
{
  return std::string(b.buf, b.len);
}

} // namespace

TEST(PFEntryTest, ConstructorSetsTheFields)
{
  XrdSutPFEntry entry("name", kPFE_ok, 3, 1000);
  EXPECT_STREQ(entry.name, "name");
  EXPECT_EQ(entry.status, kPFE_ok);
  EXPECT_EQ(entry.cnt, 3);
  EXPECT_EQ(entry.mtime, 1000);
  EXPECT_EQ(entry.buf1.buf, nullptr);
  EXPECT_EQ(entry.buf1.len, 0);
}

TEST(PFEntryTest, ConstructorWithoutTimeUsesCurrentTime)
{
  kXR_int32 before = time(nullptr);
  XrdSutPFEntry entry;
  EXPECT_EQ(entry.name, nullptr);
  EXPECT_GE(entry.mtime, before);
  EXPECT_LE(entry.mtime, time(nullptr));
}

TEST(PFEntryTest, CopyConstructorCopiesNameAndBuffers)
{
  XrdSutPFEntry entry("name", kPFE_ok, 3, 1000);
  entry.buf1.SetBuf("abc", 3);
  entry.buf4.SetBuf("d", 1);
  XrdSutPFEntry copy(entry);
  EXPECT_STREQ(copy.name, "name");
  EXPECT_NE(copy.name, entry.name);
  EXPECT_EQ(copy.status, kPFE_ok);
  EXPECT_EQ(copy.cnt, 3);
  EXPECT_EQ(copy.mtime, 1000);
  EXPECT_EQ(Content(copy.buf1), "abc");
  EXPECT_NE(copy.buf1.buf, entry.buf1.buf);
  EXPECT_EQ(copy.buf2.len, 0);
  EXPECT_EQ(Content(copy.buf4), "d");
}

TEST(PFEntryTest, AssignmentCopiesNameAndBuffers)
{
  XrdSutPFEntry entry("name", kPFE_ok, 3, 1000);
  entry.buf1.SetBuf("abc", 3);
  entry.buf2.SetBuf("de", 2);
  XrdSutPFEntry other("other", kPFE_disabled, 1, 2000);
  other.buf3.SetBuf("xyz", 3);

  other = entry;
  EXPECT_STREQ(other.name, "name");
  EXPECT_EQ(other.status, kPFE_ok);
  EXPECT_EQ(other.cnt, 3);
  EXPECT_EQ(other.mtime, 1000);
  EXPECT_EQ(Content(other.buf1), "abc");
  EXPECT_EQ(Content(other.buf2), "de");
  EXPECT_EQ(other.buf3.len, 0);
}

TEST(PFEntryTest, SelfAssignmentKeepsTheEntry)
{
  XrdSutPFEntry entry("name", kPFE_ok, 3, 1000);
  entry.buf1.SetBuf("abc", 3);
  XrdSutPFEntry &self = entry;
  entry = self;
  EXPECT_STREQ(entry.name, "name");
  EXPECT_EQ(Content(entry.buf1), "abc");
}

TEST(PFEntryTest, ResetClearsTheEntry)
{
  XrdSutPFEntry entry("name", kPFE_ok, 3, 1000);
  entry.buf1.SetBuf("abc", 3);
  entry.Reset();
  EXPECT_EQ(entry.name, nullptr);
  EXPECT_EQ(entry.status, 0);
  EXPECT_EQ(entry.cnt, 0);
  EXPECT_GT(entry.mtime, 1000);
  EXPECT_EQ(entry.buf1.buf, nullptr);
  EXPECT_EQ(entry.buf1.len, 0);
}

TEST(PFEntryTest, SetNameReplacesTheName)
{
  XrdSutPFEntry entry("name");
  entry.SetName("other");
  EXPECT_STREQ(entry.name, "other");
  entry.SetName(nullptr);
  EXPECT_EQ(entry.name, nullptr);
}

TEST(PFEntryTest, LengthCountsBuffersAndFields)
{
  XrdSutPFEntry entry("name");
  EXPECT_EQ(entry.Length(), 24);
  entry.buf1.SetBuf("abc", 3);
  entry.buf3.SetBuf("de", 2);
  EXPECT_EQ(entry.Length(), 29);
}

TEST(PFEntryTest, AsStringDescribesTheEntry)
{
  ScopedEnv tz("TZ", "UTC");
  XrdSutPFEntry entry("name", kPFE_ok, 3, 1145869823);
  entry.buf1.SetBuf("abc", 3);
  EXPECT_STREQ(entry.AsString(),
               "st:1 cn:3  buf:3,0,0,0 modified:24Apr2006:09:10:23 name:name");
}

TEST(PFEntryTest, AsStringOfEntryWithoutName)
{
  XrdSutPFEntry entry(nullptr, kPFE_ok, 3, 1000);
  std::string s(entry.AsString());
  EXPECT_EQ(s.substr(s.size() - 6), " name:") << s;
}

TEST(PFEntryTest, AsStringOfEntryWithLongNameIsTruncated)
{
  std::string name(4000, 'n');
  XrdSutPFEntry entry(name.c_str(), kPFE_ok, 3, 1000);
  std::string s(entry.AsString());
  EXPECT_EQ(s.size(), 2047u);
}

TEST(PFBufTest, ConstructorTakesOwnershipOfMemory)
{
  char *data = new char[3];
  memcpy(data, "abc", 3);
  XrdSutPFBuf b(data, 3);
  EXPECT_EQ(b.buf, data);
  EXPECT_EQ(b.len, 3);
}

TEST(PFBufTest, SetBufCopiesTheData)
{
  XrdSutPFBuf b;
  const char data[] = "abc";
  b.SetBuf(data, 3);
  EXPECT_EQ(Content(b), "abc");
  EXPECT_NE(b.buf, data);
  b.SetBuf();
  EXPECT_EQ(b.buf, nullptr);
  EXPECT_EQ(b.len, 0);
}

TEST(PFBufTest, CopyOfBufferOfLengthZeroIsEmpty)
{
  // A buffer of length zero is a pointer to an object of the owner
  char object = 0;
  XrdSutPFBuf b(&object, 0);
  XrdSutPFBuf copy(b);
  EXPECT_EQ(copy.buf, nullptr);
  EXPECT_EQ(copy.len, 0);
}

TEST(PFBufTest, DestructorKeepsObjectOfLengthZero)
{
  // gsi keeps pointers to objects in the buffers, with length zero, and it
  // deletes the objects itself
  char object = 'x';
  {
    XrdSutPFBuf b(&object, 0);
  }
  EXPECT_EQ(object, 'x');
}

