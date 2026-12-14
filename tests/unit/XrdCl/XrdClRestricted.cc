#include <gtest/gtest.h>

#include "XrdCl/XrdClDefaultEnv.hh"
#include "XrdCl/XrdClRestricted.hh"
#include "XrdCl/XrdClURL.hh"
#include "XrdNet/XrdNetAddr.hh"

#include <string>

using namespace XrdCl;

namespace
{
  // Set the restricted mode and the permission of local addresses, and
  // restore the defaults at the end of the test
  class RestrictedTest : public testing::Test
  {
  protected:
    void TearDown() override
    {
      DefaultEnv::GetEnv()->PutInt( "RestrictedMode", 0 );
      DefaultEnv::GetEnv()->PutInt( "RestrictedAllowLocal", 0 );
    }

    void SetMode( int mode, int allowLocal )
    {
      ASSERT_TRUE( DefaultEnv::GetEnv()->PutInt( "RestrictedMode", mode ) );
      ASSERT_TRUE( DefaultEnv::GetEnv()->PutInt( "RestrictedAllowLocal", allowLocal ) );
    }
  };

  bool IsLocal( const char *host )
  {
    XrdNetAddr addr;
    const char *err = addr.Set( host, 1094 );
    EXPECT_EQ( err, nullptr ) << host << ": " << err;
    return Restricted::IsLocalAddress( addr );
  }
}

TEST_F( RestrictedTest, IsOnFollowsTheEnvironment )
{
  SetMode( 1, 0 );
  EXPECT_TRUE( Restricted::IsOn() );
  SetMode( 0, 0 );
  EXPECT_FALSE( Restricted::IsOn() );
}

TEST_F( RestrictedTest, RefusesLocalOnlyInRestrictedModeWithoutPermission )
{
  SetMode( 1, 0 );
  EXPECT_TRUE( Restricted::RefusesLocal() );
  SetMode( 1, 1 );
  EXPECT_FALSE( Restricted::RefusesLocal() );
  SetMode( 0, 0 );
  EXPECT_FALSE( Restricted::RefusesLocal() );
}

TEST_F( RestrictedTest, IsRedirectAllowedAcceptsTheXrootProtocols )
{
  for( const char *url : { "root://host:1094//file", "xroot://host//file",
                           "roots://host//file", "xroots://host//file" } )
    EXPECT_TRUE( Restricted::IsRedirectAllowed( URL( url ) ) ) << url;
}

TEST_F( RestrictedTest, IsRedirectAllowedRefusesFileUrls )
{
  for( const char *url : { "file://localhost/etc/passwd", "file:///etc/passwd",
                           "file://remote/etc/passwd", "/etc/passwd" } )
    EXPECT_FALSE( Restricted::IsRedirectAllowed( URL( url ) ) ) << url;
}

TEST_F( RestrictedTest, IsRedirectAllowedRefusesTheLocalfileHost )
{
  for( const char *url : { "root://localfile//etc/passwd",
                           "xroots://LocalFile//etc/passwd" } )
    EXPECT_FALSE( Restricted::IsRedirectAllowed( URL( url ) ) ) << url;
}

TEST_F( RestrictedTest, IsRedirectAllowedRefusesOtherProtocols )
{
  for( const char *url : { "http://host//file", "https://host//file", "-" } )
    EXPECT_FALSE( Restricted::IsRedirectAllowed( URL( url ) ) ) << url;
}

TEST_F( RestrictedTest, IsLocalAddressGivesLoopbackLinkLocalAndUnspecified )
{
  for( const char *host : { "127.0.0.1", "127.0.0.2", "[::1]", "169.254.1.1",
                            "[fe80::1]", "0.0.0.0", "0.1.2.3", "[::]",
                            "[::ffff:127.0.0.1]", "[::ffff:0.0.0.0]" } )
    EXPECT_TRUE( IsLocal( host ) ) << host;
}

TEST_F( RestrictedTest, IsLocalAddressIsFalseForOtherAddresses )
{
  for( const char *host : { "192.0.2.1", "10.0.0.1", "[2001:db8::1]",
                            "[::ffff:192.0.2.1]" } )
    EXPECT_FALSE( IsLocal( host ) ) << host;
}
