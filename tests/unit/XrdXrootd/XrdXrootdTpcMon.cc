//------------------------------------------------------------------------------
// Tests of the record that XrdXrootdTpcMon sends on the g-stream for each
// third-party copy. The record goes to a loopback UDP socket, as JSON without
// a header, so the test reads what a collector receives.
//------------------------------------------------------------------------------

#include "XrdXrootdMonTestUtils.hh"

#include "XrdOuc/XrdOucJson.hh"
#include "XrdXrootd/XrdXrootdGSReal.hh"
#include "XrdXrootd/XrdXrootdTpcMon.hh"

using namespace XrdXrootdMonTest;
using json = nlohmann::json;

namespace
{

class TpcMonTest : public MonTest
{
protected:
  void SetUp() override
  {
    MonTest::SetUp();
    if (IsSkipped() || HasFatalFailure())
      return;

    ASSERT_TRUE(rcv.Open());
    snprintf(dest, sizeof(dest), "127.0.0.1:%d", rcv.port);

    // No header and no flush time: the datagram has only the records, and it
    // goes out when the test calls Flush().
    XrdXrootdGSReal::GSParms parms = {"Tpc", dest, XROOTD_MON_TPC, 0, 0,
                                      XROOTD_MON_GSTPC, 0,
                                      XrdXrootdGSReal::fmtJson,
                                      XrdXrootdGSReal::hdrNone};
    bool aOK = false;
    // The g-stream object is never deleted in the server either.
    gs = new XrdXrootdGSReal(parms, aOK);
    ASSERT_TRUE(aOK);
    // The monitor object is never deleted either: its destructor is private.
    mon = new XrdXrootdTpcMon("xroot", &env->logger, *gs);
  }

  // Report one copy, and return its record as the collector gets it
  json Report(XrdXrootdTpcMon::TpcInfo &info)
  {
    mon->Report(info);
    gs->Flush();
    std::vector<std::string> dgrams = rcv.Drain();
    EXPECT_EQ(dgrams.size(), 1u);
    if (dgrams.empty())
      return json();
    // the datagram ends with a null byte
    return json::parse(dgrams[0].c_str(), nullptr, false);
  }

  Receiver rcv;
  char dest[64];
  XrdXrootdGSReal *gs = nullptr;
  XrdXrootdTpcMon *mon = nullptr;
};

// A collector computes the duration of a copy from "Beg" and "End". The
// fraction of a second has 6 digits, so that 96952 microseconds is .096952
// and not .96952.
TEST_F(TpcMonTest, TimesHaveSixDigitsOfMicroseconds)
{
  XrdXrootdTpcMon::TpcInfo info;
  info.clID = "user.1:2@host";
  info.srcURL = "xroot://source.example.org:1094//file";
  info.dstURL = "xroot://dest.example.org:1094//file";
  info.begT = {1700000000, 96952};
  info.endT = {1700000000, 147867};

  json rec = Report(info);
  ASSERT_TRUE(rec.is_object()) << rec;
  EXPECT_EQ(rec["Xeq"]["Beg"], "2023-11-14T22:13:20.096952Z");
  EXPECT_EQ(rec["Xeq"]["End"], "2023-11-14T22:13:20.147867Z");
}

// The smallest and the largest fraction
TEST_F(TpcMonTest, TimesAtTheLimitsOfASecond)
{
  XrdXrootdTpcMon::TpcInfo info;
  info.clID = "user.1:2@host";
  info.srcURL = "xroot://source.example.org:1094//file";
  info.dstURL = "xroot://dest.example.org:1094//file";
  info.begT = {1700000000, 0};
  info.endT = {1700000001, 999999};

  json rec = Report(info);
  ASSERT_TRUE(rec.is_object()) << rec;
  EXPECT_EQ(rec["Xeq"]["Beg"], "2023-11-14T22:13:20.000000Z");
  EXPECT_EQ(rec["Xeq"]["End"], "2023-11-14T22:13:21.999999Z");
}

// The other fields of the record come through as given
TEST_F(TpcMonTest, RecordHasTheFieldsOfTheCopy)
{
  XrdXrootdTpcMon::TpcInfo info;
  info.clID = "user.1:2@host";
  info.srcURL = "xroot://source.example.org:1094//file";
  info.dstURL = "xroot://dest.example.org:1094//file";
  info.begT = {1700000000, 500000};
  info.endT = {1700000002, 500000};
  info.fSize = 268435456;
  info.endRC = 0;
  info.strm = 8;
  info.opts = XrdXrootdTpcMon::TpcInfo::isIPv4;

  json rec = Report(info);
  ASSERT_TRUE(rec.is_object()) << rec;
  EXPECT_EQ(rec["TPC"], "xroot");
  EXPECT_EQ(rec["Client"], "user.1:2@host");
  EXPECT_EQ(rec["Src"], "xroot://source.example.org:1094//file");
  EXPECT_EQ(rec["Dst"], "xroot://dest.example.org:1094//file");
  EXPECT_EQ(rec["Size"], 268435456);
  EXPECT_EQ(rec["Xeq"]["RC"], 0);
  EXPECT_EQ(rec["Xeq"]["Strm"], 8);
  EXPECT_EQ(rec["Xeq"]["Type"], "pull");
  EXPECT_EQ(rec["Xeq"]["IPv"], 4);
}

} // namespace

int main(int argc, char **argv)
{
  ::testing::InitGoogleTest(&argc, argv);
  MonConfig cfg;
  cfg.destMode = XROOTD_MON_FSTA | XROOTD_MON_FILE | XROOTD_MON_TPC;
  env = new MonEnv(cfg);
  ::testing::AddGlobalTestEnvironment(env);
  return RUN_ALL_TESTS();
}
