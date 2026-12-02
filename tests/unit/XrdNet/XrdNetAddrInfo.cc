//------------------------------------------------------------------------------
// Unit tests for XrdNetAddrInfo
//------------------------------------------------------------------------------

#include "XrdNet/XrdNetAddr.hh"

#include <gtest/gtest.h>

namespace {

// isLocal() of the address of a numeric host
bool IsLocal(const char *host)
{
  XrdNetAddr addr;
  const char *err = addr.Set(host, 1094);
  EXPECT_EQ(err, nullptr) << host << ": " << err;
  return addr.isLocal();
}

TEST(AddrInfoTest, IsLocalForLoopbackAddresses)
{
  EXPECT_TRUE(IsLocal("127.0.0.1"));
  EXPECT_TRUE(IsLocal("127.1.2.3"));
  EXPECT_TRUE(IsLocal("[::1]"));
  EXPECT_TRUE(IsLocal("[::ffff:127.0.0.1]"));
}

TEST(AddrInfoTest, IsLocalForLinkLocalAddresses)
{
  EXPECT_TRUE(IsLocal("169.254.169.254"));
  EXPECT_TRUE(IsLocal("[fe80::1]"));
  EXPECT_TRUE(IsLocal("[::ffff:169.254.1.1]"));
}

// A connection to an unspecified address goes to the local host
TEST(AddrInfoTest, IsLocalForUnspecifiedAddresses)
{
  EXPECT_TRUE(IsLocal("0.0.0.0"));
  EXPECT_TRUE(IsLocal("[::]"));
  EXPECT_TRUE(IsLocal("[::ffff:0.0.0.0]"));
}

// 0.0.0.0/8 is "this network" (RFC 1122), not a remote network
TEST(AddrInfoTest, IsLocalForThisNetwork)
{
  EXPECT_TRUE(IsLocal("0.1.2.3"));
  EXPECT_TRUE(IsLocal("[::ffff:0.1.2.3]"));
}

TEST(AddrInfoTest, IsNotLocalForOtherAddresses)
{
  EXPECT_FALSE(IsLocal("192.0.2.1"));
  EXPECT_FALSE(IsLocal("10.0.0.1"));
  EXPECT_FALSE(IsLocal("1.0.0.0"));
  EXPECT_FALSE(IsLocal("[2001:db8::1]"));
  EXPECT_FALSE(IsLocal("[::ffff:192.0.2.1]"));
}

} // namespace
