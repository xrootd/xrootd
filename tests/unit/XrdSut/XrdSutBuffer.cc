#include "XrdSut/XrdSutBuffer.hh"
#include "XrdSut/XrdSutAux.hh"
#include "XrdOuc/XrdOucString.hh"

#include <arpa/inet.h>

#include <cerrno>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>

#include <gtest/gtest.h>

namespace {

// The wire format of a buffer: the protocol name and its null byte, the step,
// and the buckets, each with its type, its length and its content. A bucket
// of type kXRS_none ends the list.
std::string Int32(int32_t value)
{
  uint32_t net = htonl(static_cast<uint32_t>(value));
  return std::string(reinterpret_cast<const char *>(&net), sizeof(net));
}

std::string Bucket(int32_t type, int32_t length, const std::string &data)
{
  return Int32(type) + Int32(length) + data;
}

std::string Header(const std::string &protocol, int32_t step)
{
  return protocol + std::string(1, '\0') + Int32(step);
}

std::string End()
{
  return Int32(kXRS_none);
}

// Copy the data to a heap block of the same size, so that AddressSanitizer
// and Valgrind find each read outside of the data.
class WireData {
public:
  explicit WireData(const std::string &data)
    : size(static_cast<int>(data.size())), bytes(new char[data.size()])
  {
    std::memcpy(bytes.get(), data.data(), data.size());
  }

  const char *Data() const { return bytes.get(); }
  int Size() const { return size; }

private:
  int size;
  std::unique_ptr<char[]> bytes;
};

// Give a copy in memory of new[], which a bucket deletes
char *NewCopy(const char *data, int size)
{
  char *copy = new char[size];
  std::memcpy(copy, data, size);
  return copy;
}

std::string Content(const XrdSutBucket *bucket)
{
  return std::string(bucket->buffer, bucket->size);
}

} // namespace

TEST(BufferTest, ConstructorWithProtocolSetsNameAndOptions)
{
  XrdSutBuffer buffer("gsi", "v:10400");
  EXPECT_STREQ(buffer.GetProtocol(), "gsi");
  EXPECT_STREQ(buffer.GetOptions(), "v:10400");
  EXPECT_EQ(buffer.GetStep(), 0);
  EXPECT_EQ(buffer.GetNBuckets(), 0);
}

TEST(BufferTest, ParsesProtocolAndOptionsOfInitialFormat)
{
  WireData wire("&P=gsi,v:10400,c:ssl,ca:abcd1234");
  XrdSutBuffer buffer(wire.Data(), wire.Size());
  EXPECT_STREQ(buffer.GetProtocol(), "gsi");
  EXPECT_STREQ(buffer.GetOptions(), "v:10400,c:ssl,ca:abcd1234");
  EXPECT_EQ(buffer.GetNBuckets(), 0);
}

TEST(BufferTest, ParsesInitialFormatWithoutOptions)
{
  WireData wire("&P=pwd");
  XrdSutBuffer buffer(wire.Data(), wire.Size());
  EXPECT_STREQ(buffer.GetProtocol(), "pwd");
  EXPECT_STREQ(buffer.GetOptions(), "");
}

TEST(BufferTest, InitialFormatWithoutProtocolGivesEmptyBuffer)
{
  WireData wire("&P=,v:1");
  XrdSutBuffer buffer(wire.Data(), wire.Size());
  EXPECT_STREQ(buffer.GetProtocol(), "");
  EXPECT_STREQ(buffer.GetOptions(), "");
}

TEST(BufferTest, InitialFormatStopsAtTheLength)
{
  // Only the first 6 bytes belong to the buffer
  WireData wire("&P=gsi,v:10400");
  XrdSutBuffer buffer(wire.Data(), 9);
  EXPECT_STREQ(buffer.GetProtocol(), "gsi");
  EXPECT_STREQ(buffer.GetOptions(), "v:");
}

TEST(BufferTest, ShortInitialFormatIsNotReadPastItsEnd)
{
  WireData wire("&P");
  XrdSutBuffer buffer(wire.Data(), wire.Size());
  EXPECT_STREQ(buffer.GetProtocol(), "");
}

TEST(BufferTest, ParsesBucketsOfExchangeFormat)
{
  WireData wire(Header("gsi", 1000) + Bucket(kXRS_cryptomod, 3, "ssl") +
                Bucket(kXRS_version, 4, Int32(10400)) + End());
  XrdSutBuffer buffer(wire.Data(), wire.Size());

  EXPECT_STREQ(buffer.GetProtocol(), "gsi");
  EXPECT_EQ(buffer.GetStep(), 1000);
  ASSERT_EQ(buffer.GetNBuckets(), 2);
  ASSERT_NE(buffer.GetBucket(kXRS_cryptomod), nullptr);
  EXPECT_EQ(Content(buffer.GetBucket(kXRS_cryptomod)), "ssl");

  kXR_int32 version = 0;
  EXPECT_EQ(buffer.UnmarshalBucket(kXRS_version, version), 0);
  EXPECT_EQ(version, 10400);
}

TEST(BufferTest, SkipsInactiveBuckets)
{
  WireData wire(Header("gsi", 1000) + Bucket(kXRS_inactive, 3, "xyz") +
                Bucket(kXRS_main, 3, "abc") + End());
  XrdSutBuffer buffer(wire.Data(), wire.Size());
  ASSERT_EQ(buffer.GetNBuckets(), 1);
  EXPECT_EQ(Content(buffer.GetBucket(kXRS_main)), "abc");
}

TEST(BufferTest, AcceptsBucketOfZeroLength)
{
  WireData wire(Header("gsi", 1000) + Bucket(kXRS_main, 0, "") + End());
  XrdSutBuffer buffer(wire.Data(), wire.Size());
  ASSERT_EQ(buffer.GetNBuckets(), 1);
  EXPECT_EQ(buffer.GetBucket(kXRS_main)->size, 0);
}

TEST(BufferTest, ProtocolNameWithoutNullByteGivesEmptyBuffer)
{
  WireData wire("gsix");
  XrdSutBuffer buffer(wire.Data(), wire.Size());
  EXPECT_STREQ(buffer.GetProtocol(), "");
  EXPECT_EQ(buffer.GetNBuckets(), 0);
}

TEST(BufferTest, TooLongProtocolNameGivesEmptyBuffer)
{
  WireData wire(Header("abcdefgh", 1000) + End());
  XrdSutBuffer buffer(wire.Data(), wire.Size());
  EXPECT_STREQ(buffer.GetProtocol(), "");
  EXPECT_EQ(buffer.GetNBuckets(), 0);
}

TEST(BufferTest, EmptyBufferGivesEmptyBuffer)
{
  WireData wire(std::string(1, '\0'));
  XrdSutBuffer buffer(wire.Data(), 0);
  EXPECT_STREQ(buffer.GetProtocol(), "");
  EXPECT_EQ(buffer.GetNBuckets(), 0);
}

TEST(BufferTest, BufferWithoutStepIsNotReadPastItsEnd)
{
  WireData wire(std::string("gsi", 4));
  XrdSutBuffer buffer(wire.Data(), wire.Size());
  EXPECT_EQ(buffer.GetStep(), 0);
  EXPECT_EQ(buffer.GetNBuckets(), 0);
}

TEST(BufferTest, BufferWithoutEndIsNotReadPastItsEnd)
{
  WireData wire(Header("gsi", 1000) + Bucket(kXRS_main, 3, "abc"));
  XrdSutBuffer buffer(wire.Data(), wire.Size());
  ASSERT_EQ(buffer.GetNBuckets(), 1);
  EXPECT_EQ(Content(buffer.GetBucket(kXRS_main)), "abc");
}

TEST(BufferTest, TruncatedBucketHeaderIsNotReadPastItsEnd)
{
  WireData wire(Header("gsi", 1000) + Int32(kXRS_main) + "ab");
  XrdSutBuffer buffer(wire.Data(), wire.Size());
  EXPECT_EQ(buffer.GetNBuckets(), 0);
}

TEST(BufferTest, RejectsBucketLongerThanTheBuffer)
{
  WireData wire(Header("gsi", 1000) + Bucket(kXRS_main, 4, "abc"));
  XrdSutBuffer buffer(wire.Data(), wire.Size());
  EXPECT_EQ(buffer.GetNBuckets(), 0);
}

// The cases of the proof of concept of GHSA-qq5f-2rv9-wxx4. Before the fix,
// the constructor read 2 GB past the buffer, threw std::bad_alloc, read
// before the buffer, or looped forever.

TEST(BufferTest, RejectsBucketOfMaximumLength)
{
  WireData wire(Header("gsi", 1000) + Bucket(kXRS_main, 0x7fffffff, "") + End());
  XrdSutBuffer buffer(wire.Data(), wire.Size());
  EXPECT_EQ(buffer.GetNBuckets(), 0);
}

TEST(BufferTest, RejectsActiveBucketOfNegativeLength)
{
  WireData wire(Header("gsi", 1000) + Bucket(kXRS_main, -16, "") + End());
  XrdSutBuffer buffer(wire.Data(), wire.Size());
  EXPECT_EQ(buffer.GetNBuckets(), 0);
}

TEST(BufferTest, RejectsInactiveBucketThatPointsToItself)
{
  WireData wire(Header("gsi", 1000) + Bucket(kXRS_inactive, -8, "") + End());
  XrdSutBuffer buffer(wire.Data(), wire.Size());
  EXPECT_EQ(buffer.GetNBuckets(), 0);
}

TEST(BufferTest, RejectsInactiveBucketThatPointsBeforeTheBuffer)
{
  WireData wire(Header("gsi", 1000) + Bucket(kXRS_inactive, -24, "") + End());
  XrdSutBuffer buffer(wire.Data(), wire.Size());
  EXPECT_EQ(buffer.GetNBuckets(), 0);
}

TEST(BufferTest, RejectsInactiveBucketThatPointsFarBeforeTheBuffer)
{
  WireData wire(Header("gsi", 1000) + Bucket(kXRS_inactive, -0x40000000, "") +
                End());
  XrdSutBuffer buffer(wire.Data(), wire.Size());
  EXPECT_EQ(buffer.GetNBuckets(), 0);
}

TEST(BufferTest, KeepsBucketsBeforeAnInvalidBucket)
{
  WireData wire(Header("gsi", 1000) + Bucket(kXRS_main, 3, "abc") +
                Bucket(kXRS_user, -1, "") + End());
  XrdSutBuffer buffer(wire.Data(), wire.Size());
  ASSERT_EQ(buffer.GetNBuckets(), 1);
  EXPECT_EQ(Content(buffer.GetBucket(kXRS_main)), "abc");
}

TEST(BufferTest, SerializedBufferParsesToTheSameBuckets)
{
  XrdSutBuffer buffer("pwd");
  buffer.SetStep(2001);
  buffer.AddBucket(XrdOucString("alice"), kXRS_user);
  buffer.AddBucket(XrdOucString("host.example.org"), kXRS_host);

  char *serial = nullptr;
  int length = buffer.Serialized(&serial);
  ASSERT_GT(length, 0);
  WireData wire(std::string(serial, length));
  delete[] serial;

  XrdSutBuffer parsed(wire.Data(), wire.Size());
  EXPECT_STREQ(parsed.GetProtocol(), "pwd");
  EXPECT_EQ(parsed.GetStep(), 2001);
  ASSERT_EQ(parsed.GetNBuckets(), 2);
  EXPECT_EQ(Content(parsed.GetBucket(kXRS_user)), "alice");
  EXPECT_EQ(Content(parsed.GetBucket(kXRS_host)), "host.example.org");
}

TEST(BufferTest, SerializedGivesTheWireFormat)
{
  XrdSutBuffer buffer("gsi");
  buffer.SetStep(1000);
  buffer.AddBucket(XrdOucString("ssl"), kXRS_cryptomod);

  char *serial = nullptr;
  int length = buffer.Serialized(&serial);
  std::string data(serial, length);
  delete[] serial;
  EXPECT_EQ(data, Header("gsi", 1000) + Bucket(kXRS_cryptomod, 3, "ssl") + End());
}

TEST(BufferTest, SerializedWithMallocOptionUsesMalloc)
{
  XrdSutBuffer buffer("gsi");
  char *serial = nullptr;
  int length = buffer.Serialized(&serial, 'm');
  std::string data(serial, length);
  free(serial);
  EXPECT_EQ(data, Header("gsi", 0) + End());
}

TEST(BufferTest, SerializedLeavesOutInactiveBuckets)
{
  XrdSutBuffer buffer("gsi");
  buffer.AddBucket(XrdOucString("abc"), kXRS_main);
  buffer.AddBucket(XrdOucString("def"), kXRS_user);
  buffer.Deactivate(kXRS_main);

  char *serial = nullptr;
  int length = buffer.Serialized(&serial);
  std::string data(serial, length);
  delete[] serial;
  EXPECT_EQ(data, Header("gsi", 0) + Bucket(kXRS_user, 3, "def") + End());
}

TEST(BufferTest, SerializedRejectsNullOutput)
{
  XrdSutBuffer buffer("gsi");
  errno = 0;
  EXPECT_EQ(buffer.Serialized(nullptr), -1);
  EXPECT_EQ(errno, EINVAL);
}

TEST(BufferTest, AddBucketRejectsNullBucket)
{
  XrdSutBuffer buffer("gsi");
  EXPECT_EQ(buffer.AddBucket(static_cast<XrdSutBucket *>(nullptr)), -1);
  EXPECT_EQ(buffer.GetNBuckets(), 0);
}

TEST(BufferTest, AddBucketTakesOwnershipOfMemory)
{
  XrdSutBuffer buffer("gsi");
  EXPECT_EQ(buffer.AddBucket(NewCopy("abc", 3), 3, kXRS_main), 0);
  EXPECT_EQ(Content(buffer.GetBucket(kXRS_main)), "abc");
}

TEST(BufferTest, UpdateBucketAddsMissingBucket)
{
  XrdSutBuffer buffer("gsi");
  EXPECT_EQ(buffer.UpdateBucket("abc", 3, kXRS_main), 0);
  ASSERT_EQ(buffer.GetNBuckets(), 1);
  EXPECT_EQ(Content(buffer.GetBucket(kXRS_main)), "abc");
}

TEST(BufferTest, UpdateBucketReplacesContentOfExistingBucket)
{
  XrdSutBuffer buffer("gsi");
  buffer.AddBucket(XrdOucString("abc"), kXRS_main);
  EXPECT_EQ(buffer.UpdateBucket(XrdOucString("defgh"), kXRS_main), 0);
  ASSERT_EQ(buffer.GetNBuckets(), 1);
  EXPECT_EQ(Content(buffer.GetBucket(kXRS_main)), "defgh");
}

TEST(BufferTest, MarshalBucketStoresCodeInNetworkOrder)
{
  XrdSutBuffer buffer("gsi");
  EXPECT_EQ(buffer.MarshalBucket(kXRS_status, 0x01020304), 0);
  EXPECT_EQ(Content(buffer.GetBucket(kXRS_status)), std::string("\1\2\3\4", 4));
}

TEST(BufferTest, MarshalBucketReplacesExistingCode)
{
  XrdSutBuffer buffer("gsi");
  buffer.MarshalBucket(kXRS_status, 1);
  buffer.MarshalBucket(kXRS_status, 2);
  kXR_int32 code = 0;
  EXPECT_EQ(buffer.UnmarshalBucket(kXRS_status, code), 0);
  EXPECT_EQ(code, 2);
  EXPECT_EQ(buffer.GetNBuckets(), 1);
}

TEST(BufferTest, UnmarshalBucketFailsForMissingBucket)
{
  XrdSutBuffer buffer("gsi");
  kXR_int32 code = 5;
  errno = 0;
  EXPECT_EQ(buffer.UnmarshalBucket(kXRS_status, code), -1);
  EXPECT_EQ(code, 0);
  EXPECT_EQ(errno, ENOENT);
}

TEST(BufferTest, UnmarshalBucketFailsForBucketOfWrongSize)
{
  XrdSutBuffer buffer("gsi");
  buffer.AddBucket(XrdOucString("abc"), kXRS_status);
  kXR_int32 code = 5;
  errno = 0;
  EXPECT_EQ(buffer.UnmarshalBucket(kXRS_status, code), -2);
  EXPECT_EQ(errno, EINVAL);
}

TEST(BufferTest, GetBucketWithTagFindsBucketThatStartsWithTag)
{
  XrdSutBuffer buffer("gsi");
  buffer.AddBucket(XrdOucString("other"), kXRS_main);
  buffer.AddBucket(new XrdSutBucket(NewCopy("tag\0rest", 8), 8, kXRS_main));
  XrdSutBucket *bucket = buffer.GetBucket(kXRS_main, "tag");
  ASSERT_NE(bucket, nullptr);
  EXPECT_EQ(Content(bucket), std::string("tag\0rest", 8));
}

TEST(BufferTest, GetBucketWithTagIgnoresTagWithoutNullByte)
{
  XrdSutBuffer buffer("gsi");
  buffer.AddBucket(XrdOucString("tagrest"), kXRS_main);
  EXPECT_EQ(buffer.GetBucket(kXRS_main, "tag"), nullptr);
}

TEST(BufferTest, GetBucketGivesNullForMissingType)
{
  XrdSutBuffer buffer("gsi");
  buffer.AddBucket(XrdOucString("abc"), kXRS_main);
  EXPECT_EQ(buffer.GetBucket(kXRS_user), nullptr);
}

TEST(BufferTest, DeactivateChangesOnlyFirstBucketOfType)
{
  XrdSutBuffer buffer("gsi");
  buffer.AddBucket(XrdOucString("a"), kXRS_main);
  buffer.AddBucket(XrdOucString("b"), kXRS_main);
  buffer.Deactivate(kXRS_main);
  ASSERT_NE(buffer.GetBucket(kXRS_main), nullptr);
  EXPECT_EQ(Content(buffer.GetBucket(kXRS_main)), "b");
}

TEST(BufferTest, DeactivateAllMakesAllBucketsInactive)
{
  XrdSutBuffer buffer("gsi");
  buffer.AddBucket(XrdOucString("a"), kXRS_main);
  buffer.AddBucket(XrdOucString("b"), kXRS_user);
  buffer.Deactivate(-1);
  EXPECT_EQ(buffer.GetBucket(kXRS_main), nullptr);
  EXPECT_EQ(buffer.GetBucket(kXRS_user), nullptr);
  EXPECT_EQ(buffer.GetNBuckets(), 2);
}

TEST(BufferTest, RemoveLeavesBucketToTheCaller)
{
  XrdSutBuffer buffer("gsi");
  XrdOucString text("abc");
  auto *bucket = new XrdSutBucket(text, kXRS_main);
  buffer.AddBucket(bucket);
  buffer.Remove(bucket);
  EXPECT_EQ(buffer.GetNBuckets(), 0);
  EXPECT_EQ(Content(bucket), "abc");
  delete bucket;
}

TEST(BufferTest, IncrementStepAddsOne)
{
  XrdSutBuffer buffer("gsi");
  buffer.SetStep(7);
  buffer.IncrementStep();
  EXPECT_EQ(buffer.GetStep(), 8);
}

TEST(BufferTest, GetBuckListGivesTheBuckets)
{
  XrdSutBuffer buffer("gsi");
  buffer.AddBucket(XrdOucString("abc"), kXRS_main);
  ASSERT_NE(buffer.GetBuckList(), nullptr);
  EXPECT_EQ(buffer.GetBuckList()->Size(), 1);
}

TEST(BufferTest, MessagePrintsMessageBucketsAfterPrefix)
{
  XrdSutBuffer buffer("gsi");
  buffer.AddBucket(XrdOucString("first"), kXRS_message);
  buffer.AddBucket(XrdOucString("other"), kXRS_main);
  buffer.AddBucket(XrdOucString("second"), kXRS_message);

  testing::internal::CaptureStderr();
  buffer.Message("prefix");
  EXPECT_EQ(testing::internal::GetCapturedStderr(), "prefix\nfirst\nsecond\n");
}

TEST(BufferTest, MessageWithoutMessageBucketsPrintsNothing)
{
  XrdSutBuffer buffer("gsi");
  buffer.AddBucket(XrdOucString("other"), kXRS_main);

  testing::internal::CaptureStderr();
  buffer.Message("prefix");
  EXPECT_EQ(testing::internal::GetCapturedStderr(), "");
}

TEST(BufferTest, DumpPrintsProtocolAndBucketsWithTrace)
{
  XrdSutBuffer buffer("gsi", "opts");
  buffer.AddBucket(XrdOucString("abc"), kXRS_main);
  buffer.AddBucket(XrdOucString("off"), kXRS_user);
  buffer.Deactivate(kXRS_user);

  XrdSutSetTrace(sutTRACE_ALL);
  testing::internal::CaptureStderr();
  buffer.Dump("step");
  buffer.Dump(nullptr, true);
  std::string output = testing::internal::GetCapturedStderr();
  XrdSutSetTrace(0);

  EXPECT_NE(output.find("Proto         : gsi"), std::string::npos) << output;
  EXPECT_NE(output.find("Options       : opts"), std::string::npos) << output;
  EXPECT_NE(output.find("Step          : step"), std::string::npos) << output;
  EXPECT_NE(output.find("# active buckets found: 1"), std::string::npos) << output;
  EXPECT_NE(output.find("# of buckets  : 2"), std::string::npos) << output;
  EXPECT_NE(output.find("0x61 0x62 0x63"), std::string::npos) << output;
}
