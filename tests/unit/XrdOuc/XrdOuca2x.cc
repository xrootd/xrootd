//------------------------------------------------------------------------------
// Unit tests for XrdOuca2x
//------------------------------------------------------------------------------

#include "XrdOuc/XrdOuca2x.hh"
#include "XrdSys/XrdSysError.hh"
#include "XrdSys/XrdSysLogger.hh"

#include <gtest/gtest.h>

namespace {

const long long refused = 1;

// The value for a percentage, which a2sp() returns as a negative number
long long Percent(const char *item, long long minv = -1, long long maxv = -1)
{
  XrdSysLogger logger;
  XrdSysError log(&logger, "a2x");
  long long val = 0;
  return XrdOuca2x::a2sp(log, "test", item, &val, minv, maxv) ? refused : val;
}

} // namespace

TEST(a2xTest, A2spNegatesAPercentageWithinTheLimits)
{
  EXPECT_EQ(Percent("0%"), 0);
  EXPECT_EQ(Percent("100%"), -100);
  EXPECT_EQ(Percent("1%", 1, 99), -1);
  EXPECT_EQ(Percent("99%", 1, 99), -99);
}

TEST(a2xTest, A2spRefusesAPercentageAboveTheMaximum)
{
  EXPECT_EQ(Percent("101%"), refused);
  EXPECT_EQ(Percent("100%", 1, 99), refused);
}

TEST(a2xTest, A2spRefusesAPercentageBelowTheMinimum)
{
  EXPECT_EQ(Percent("-5%"), refused);
  EXPECT_EQ(Percent("0%", 1, 99), refused);
}
