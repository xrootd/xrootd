//------------------------------------------------------------------------------
// Unit tests for XrdNetPMark::getEA and Handle::Valid.
//
// getEA splits scitag.flow into a 9-bit experiment and a 6-bit activity. A
// missing key is not a tag. A value outside 65..65535 is reported as 0,0.
//------------------------------------------------------------------------------

#include "XrdNet/XrdNetPMark.hh"

#include <gtest/gtest.h>

namespace {

void ExpectFlow(const char *cgi, int experiment, int activity)
{
  int experimentId = -1, activityId = -1;

  if (!XrdNetPMark::getEA(cgi, experimentId, activityId)) {
    ADD_FAILURE() << cgi << ": getEA returned false";
    return;
  }
  EXPECT_EQ(experimentId, experiment) << cgi;
  EXPECT_EQ(activityId, activity) << cgi;
  EXPECT_TRUE(XrdNetPMark::Handle(nullptr, experimentId, activityId).Valid()) << cgi;
}

void ExpectZero(const char *cgi)
{
  int experimentId = -1, activityId = -1;

  if (!XrdNetPMark::getEA(cgi, experimentId, activityId)) {
    ADD_FAILURE() << cgi << ": getEA returned false";
    return;
  }
  EXPECT_EQ(experimentId, 0) << cgi;
  EXPECT_EQ(activityId, 0) << cgi;
  EXPECT_TRUE(XrdNetPMark::Handle(nullptr, experimentId, activityId).Valid()) << cgi;
}

} // namespace

// 144 is 2 << 6 | 16. The query form is what an open CGI carries.
TEST(PMarkTest, Flow144IsExperiment2Activity16)
{
  ExpectFlow("scitag.flow=144", 2, 16);
  ExpectFlow("scitag.flow=144&pmark.appname=http-get", 2, 16);
  ExpectFlow("scitag.flow=00144", 2, 16);
  ExpectFlow("scitag.flow=+144", 2, 16);
}

// 65535 is 1023 << 6 | 63, the top of the 16-bit range.
TEST(PMarkTest, Flow65535IsExperiment1023Activity63)
{
  ExpectFlow("scitag.flow=65535", 1023, 63);
}

// A present value outside 65..65535 is the 0,0 mark, which Valid accepts.
TEST(PMarkTest, IllegalFlowIsTheZeroMark)
{
  ExpectZero("scitag.flow=64");
  ExpectZero("scitag.flow=0");
  ExpectZero("scitag.flow=65536");
}

TEST(PMarkTest, MissingFlowIsNotATag)
{
  int experimentId = -1, activityId = -1;

  EXPECT_FALSE(XrdNetPMark::getEA(nullptr, experimentId, activityId));
  EXPECT_FALSE(XrdNetPMark::getEA("", experimentId, activityId));
  EXPECT_FALSE(XrdNetPMark::getEA("xrd.close=1", experimentId, activityId));
}
