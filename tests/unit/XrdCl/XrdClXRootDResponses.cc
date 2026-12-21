#include "XrdCl/XrdClXRootDResponses.hh"

#include <gtest/gtest.h>

using XrdCl::StatInfo;

TEST(StatInfoTest, GetModTimeAsStringPrintsUtc)
{
  StatInfo info( "id", 0, 0, 1724238173 );
  EXPECT_EQ( info.GetModTimeAsString(), "2024-08-21 11:02:53" );
}

TEST(StatInfoTest, GetModTimeAsStringPrintsTheSecondsOfATimeAfterTheLastYear)
{
  // the year of this time does not fit in the int of struct tm
  StatInfo info( "id", 0, 0, 4611686018427387904ULL );
  EXPECT_EQ( info.GetModTimeAsString(), "4611686018427387904" );
}

TEST(StatInfoTest, GetModTimeAsStringPrintsATimeBefore1970)
{
  // the server sends the time as a signed number
  StatInfo info;
  ASSERT_TRUE( info.ParseServerResponse( "id 0 0 -1" ) );
  EXPECT_EQ( info.GetModTimeAsString(), "1969-12-31 23:59:59" );
}

TEST(StatInfoTest, GetModTimeAsStringPrintsTheSecondsOfATimeBeforeTheFirstYear)
{
  StatInfo info;
  ASSERT_TRUE( info.ParseServerResponse( "id 0 0 -4611686018427387904" ) );
  EXPECT_EQ( info.GetModTimeAsString(), "-4611686018427387904" );
}

TEST(StatInfoTest, GetModTimeAsStringDoesNotTruncateATimeAfter2038)
{
  // 2100-01-01 does not fit in a 32-bit time_t, which would give 1964
  StatInfo info( "id", 0, 0, 4102444800ULL );
  if( sizeof( time_t ) < sizeof( int64_t ) )
    EXPECT_EQ( info.GetModTimeAsString(), "4102444800" );
  else
    EXPECT_EQ( info.GetModTimeAsString(), "2100-01-01 00:00:00" );
}
