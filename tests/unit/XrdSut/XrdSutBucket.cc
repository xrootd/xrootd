#include "XrdSut/XrdSutBucket.hh"
#include "XrdSut/XrdSutAux.hh"
#include "XrdOuc/XrdOucString.hh"

#include <cstring>
#include <string>

#include <gtest/gtest.h>

namespace {

char *NewCopy(const char *data, int size)
{
  char *copy = new char[size];
  std::memcpy(copy, data, size);
  return copy;
}

std::string Content(const XrdSutBucket &bucket)
{
  return std::string(bucket.buffer, bucket.size);
}

std::string DumpOutput(XrdSutBucket &bucket, int opt)
{
  XrdSutSetTrace(sutTRACE_ALL);
  testing::internal::CaptureStderr();
  bucket.Dump(opt);
  std::string output = testing::internal::GetCapturedStderr();
  XrdSutSetTrace(0);
  return output;
}

} // namespace

TEST(BucketTest, DefaultConstructorGivesEmptyBucket)
{
  XrdSutBucket bucket;
  EXPECT_EQ(bucket.buffer, nullptr);
  EXPECT_EQ(bucket.size, 0);
  EXPECT_EQ(bucket.type, 0);
}

TEST(BucketTest, ConstructorTakesOwnershipOfMemory)
{
  XrdSutBucket bucket(NewCopy("abc", 3), 3, kXRS_main);
  EXPECT_EQ(Content(bucket), "abc");
  EXPECT_EQ(bucket.type, kXRS_main);
}

TEST(BucketTest, ConstructorFromStringCopiesTheString)
{
  XrdOucString text("hello");
  XrdSutBucket bucket(text, kXRS_user);
  EXPECT_EQ(Content(bucket), "hello");
  EXPECT_EQ(bucket.type, kXRS_user);
  EXPECT_NE(bucket.buffer, text.c_str());
}

TEST(BucketTest, ConstructorFromEmptyStringGivesEmptyBucket)
{
  XrdOucString text;
  XrdSutBucket bucket(text, kXRS_user);
  EXPECT_EQ(bucket.buffer, nullptr);
  EXPECT_EQ(bucket.size, 0);
  EXPECT_EQ(bucket.type, kXRS_user);
}

TEST(BucketTest, CopyConstructorCopiesTheContent)
{
  XrdSutBucket bucket(NewCopy("abc", 3), 3, kXRS_main);
  XrdSutBucket copy(bucket);
  EXPECT_EQ(Content(copy), "abc");
  EXPECT_EQ(copy.type, kXRS_main);
  EXPECT_NE(copy.buffer, bucket.buffer);
}

TEST(BucketTest, CopyConstructorCopiesEmptyBucket)
{
  XrdSutBucket bucket(nullptr, 0, kXRS_main);
  XrdSutBucket copy(bucket);
  EXPECT_EQ(copy.size, 0);
  EXPECT_EQ(copy.type, kXRS_main);
}

TEST(BucketTest, UpdateReplacesContentAndKeepsTypeWhenZero)
{
  XrdSutBucket bucket(NewCopy("abc", 3), 3, kXRS_main);
  bucket.Update(NewCopy("defgh", 5), 5);
  EXPECT_EQ(Content(bucket), "defgh");
  EXPECT_EQ(bucket.type, kXRS_main);
}

TEST(BucketTest, UpdateChangesTypeWhenNotZero)
{
  XrdSutBucket bucket(NewCopy("abc", 3), 3, kXRS_main);
  bucket.Update(NewCopy("x", 1), 1, kXRS_user);
  EXPECT_EQ(bucket.type, kXRS_user);
}

TEST(BucketTest, UpdateFromStringCopiesTheString)
{
  XrdSutBucket bucket(NewCopy("abc", 3), 3, kXRS_main);
  XrdOucString text("hello");
  EXPECT_EQ(bucket.Update(text, kXRS_user), 0);
  EXPECT_EQ(Content(bucket), "hello");
  EXPECT_EQ(bucket.type, kXRS_user);
}

TEST(BucketTest, UpdateFromEmptyStringGivesEmptyBucket)
{
  XrdSutBucket bucket(NewCopy("abc", 3), 3, kXRS_main);
  XrdOucString text;
  EXPECT_EQ(bucket.Update(text), -1);
  EXPECT_EQ(bucket.buffer, nullptr);
  EXPECT_EQ(bucket.size, 0);
}

TEST(BucketTest, ToStringAfterUpdateFromEmptyStringGivesEmptyString)
{
  XrdSutBucket bucket(NewCopy("abc", 3), 3, kXRS_main);
  XrdOucString text;
  bucket.Update(text);
  XrdOucString out("old");
  bucket.ToString(out);
  EXPECT_EQ(out.length(), 0);
}

TEST(BucketTest, SetBufCopiesTheData)
{
  const char data[] = "abc";
  XrdSutBucket bucket;
  EXPECT_EQ(bucket.SetBuf(data, 3), 0);
  EXPECT_EQ(Content(bucket), "abc");
  EXPECT_NE(bucket.buffer, data);
}

TEST(BucketTest, SetBufWithoutDataGivesEmptyBucket)
{
  XrdSutBucket bucket(NewCopy("abc", 3), 3, kXRS_main);
  EXPECT_EQ(bucket.SetBuf(nullptr, 0), -1);
  EXPECT_EQ(bucket.buffer, nullptr);
  EXPECT_EQ(bucket.size, 0);
}

TEST(BucketTest, ToStringGivesTheContentAsString)
{
  XrdSutBucket bucket(NewCopy("abc", 3), 3, kXRS_main);
  XrdOucString out;
  bucket.ToString(out);
  EXPECT_STREQ(out.c_str(), "abc");
}

TEST(BucketTest, EqualBucketsHaveTheSameContent)
{
  XrdSutBucket a(NewCopy("abc", 3), 3, kXRS_main);
  XrdSutBucket b(NewCopy("abc", 3), 3, kXRS_user);
  EXPECT_TRUE(a == b);
  EXPECT_FALSE(a != b);
}

TEST(BucketTest, BucketsWithDifferentContentAreNotEqual)
{
  XrdSutBucket a(NewCopy("abc", 3), 3, kXRS_main);
  XrdSutBucket b(NewCopy("abd", 3), 3, kXRS_main);
  XrdSutBucket c(NewCopy("ab", 2), 2, kXRS_main);
  EXPECT_TRUE(a != b);
  EXPECT_TRUE(a != c);
}

TEST(BucketTest, DumpPrintsTypeSizeAndContent)
{
  XrdSutBucket bucket(NewCopy("abc", 3), 3, kXRS_main);
  std::string output = DumpOutput(bucket, 1);
  EXPECT_NE(output.find("XrdSutBucket DUMP"), std::string::npos) << output;
  EXPECT_NE(output.find("type: 3001 (kXRS_main)"), std::string::npos) << output;
  EXPECT_NE(output.find("size: 3 bytes"), std::string::npos) << output;
  EXPECT_NE(output.find("0x61 0x62 0x63"), std::string::npos) << output;
}

TEST(BucketTest, DumpWithoutHeaderPrintsOnlyContent)
{
  XrdSutBucket bucket(NewCopy("abc", 3), 3, kXRS_main);
  std::string output = DumpOutput(bucket, 0);
  EXPECT_EQ(output.find("XrdSutBucket DUMP"), std::string::npos) << output;
  EXPECT_NE(output.find("0x61 0x62 0x63"), std::string::npos) << output;
}

TEST(BucketTest, DumpPrintsPrintableCharactersAsTheyAre)
{
  // A full line of 8 characters, which includes the characters at the start
  // of each block of 32 characters of the character mask
  XrdSutBucket bucket(NewCopy(" @`a~Z0!", 8), 8, kXRS_main);
  std::string output = DumpOutput(bucket, 0);
  EXPECT_NE(output.find("     @`a~Z0!"), std::string::npos) << output;
}

TEST(BucketTest, DumpPrintsOtherCharactersAsDots)
{
  XrdSutBucket bucket(NewCopy("\x01\x1f\x7f\x80\xff" "abc", 8), 8, kXRS_main);
  std::string output = DumpOutput(bucket, 0);
  EXPECT_NE(output.find(" 0x01 0x1f 0x7f 0x80 0xff 0x61 0x62 0x63    .....abc"),
            std::string::npos) << output;
}
