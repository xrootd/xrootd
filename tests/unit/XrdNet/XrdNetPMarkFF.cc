//------------------------------------------------------------------------------
// Unit tests for the ongoing fireflies. They set the interval to one second,
// which the configuration does not allow, so that they do not wait a minute.
//------------------------------------------------------------------------------

#include "Xrd/XrdScheduler.hh"
#include "XrdNet/XrdNetAddr.hh"
#include "XrdNet/XrdNetMsg.hh"
#include "XrdNet/XrdNetPMarkFF.hh"
#include "XrdOuc/XrdOucJson.hh"
#include "XrdSys/XrdSysError.hh"
#include "XrdSys/XrdSysLogger.hh"

#include <gtest/gtest.h>

#include <arpa/inet.h>
#include <memory>
#include <netinet/in.h>
#include <poll.h>
#include <string>
#include <sys/socket.h>
#include <unistd.h>
#include <utility>

namespace XrdNetPMarkConfig
{
extern XrdSysError  *eDest;
extern XrdNetMsg    *netMsg;
extern XrdScheduler *Sched;
extern int           ffEcho;
}

namespace {

using json = nlohmann::json;

// Bind a socket to a free port of the loopback interface.
int Bind(int type, sockaddr_in &addr)
{
  int fd = socket(AF_INET, type, 0);
  socklen_t len = sizeof(addr);
  addr = sockaddr_in{};
  addr.sin_family = AF_INET;
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  EXPECT_EQ(bind(fd, (sockaddr *)&addr, len), 0);
  EXPECT_EQ(getsockname(fd, (sockaddr *)&addr, &len), 0);
  return fd;
}

class PMarkFFTest : public ::testing::Test
{
protected:
  void SetUp() override
  {
    static XrdSysLogger logger(STDERR_FILENO, 0);
    static XrdSysError  eDest(&logger, "pmark_");
    static XrdScheduler *sched = nullptr;
    if (!sched) {
      sched = new XrdScheduler;
      sched->Start();
    }

    sockaddr_in addr;
    collector = Bind(SOCK_DGRAM, addr);
    std::string dest = "127.0.0.1:" + std::to_string(ntohs(addr.sin_port));
    bool aOK = false;
    netMsg.reset(new XrdNetMsg(&eDest, dest.c_str(), &aOK));
    ASSERT_TRUE(aOK);

    int listener = Bind(SOCK_STREAM, addr);
    ASSERT_EQ(listen(listener, 1), 0);
    client = socket(AF_INET, SOCK_STREAM, 0);
    ASSERT_EQ(connect(client, (sockaddr *)&addr, sizeof(addr)), 0);
    server = accept(listener, nullptr, nullptr);
    ASSERT_GE(server, 0);
    close(listener);
    ASSERT_EQ(peer.Set(server), nullptr);

    XrdNetPMarkConfig::eDest  = &eDest;
    XrdNetPMarkConfig::netMsg = netMsg.get();
    XrdNetPMarkConfig::Sched  = sched;
    XrdNetPMarkConfig::ffEcho = 1;
  }

  void TearDown() override
  {
    XrdNetPMarkConfig::netMsg = nullptr;
    close(client);
    close(server);
    close(collector);
  }

  // The next firefly, or null when none arrives in the given time.
  json Next(int seconds = 5)
  {
    char   buff[2048];
    pollfd pfd = {collector, POLLIN, 0};
    if (poll(&pfd, 1, seconds * 1000) != 1) return nullptr;
    ssize_t n = recv(collector, buff, sizeof(buff), 0);
    std::string text(buff, n > 0 ? n : 0);
    return json::parse(text.substr(text.find('{')));
  }

  void Expect(const json &event, const char *state, long long sent)
  {
    ASSERT_FALSE(event.is_null()) << "no firefly, expected " << state;
    EXPECT_EQ(event["flow-lifecycle"]["state"], state);
    EXPECT_EQ(event["flow-lifecycle"].contains("end-time"),
              std::string(state) == "end");
    EXPECT_EQ(event["usage"]["sent"], sent);
  }

  int collector = -1, client = -1, server = -1;
  XrdNetAddr peer;
  std::unique_ptr<XrdNetMsg> netMsg;
  XrdNetPMark::Handle mark{"test", 2, 16};
  XrdNetPMarkCfg::Usage usage;
};

} // namespace

TEST_F(PMarkFFTest, OngoingReportsTheCurrentUsage)
{
  auto flow = std::make_unique<XrdNetPMarkFF>(mark, "test", usage, false);
  ASSERT_TRUE(flow->Start(peer));
  Expect(Next(), "start", 0);
  usage.sent = 1000;
  Expect(Next(), "ongoing", 1000);
  usage.sent = 3000;
  Expect(Next(), "ongoing", 3000);
  flow.reset();
  Expect(Next(), "end", 3000);
  EXPECT_TRUE(Next(3).is_null()) << "firefly after the end";
}

TEST_F(PMarkFFTest, AFlowWithoutOpenFilesIsNotOngoing)
{
  XrdNetPMarkFF flow(mark, "test", usage, false);
  usage.endTime = 1;
  ASSERT_TRUE(flow.Start(peer));
  Expect(Next(), "start", 0);
  EXPECT_TRUE(Next(4).is_null());
  usage.endTime = 0;
  Expect(Next(), "ongoing", 0);
}

TEST_F(PMarkFFTest, EachFlowIsOngoing)
{
  XrdNetPMarkCfg::Usage usage2;
  XrdNetPMarkFF flow1(mark, "test", usage, false);
  XrdNetPMarkFF flow2(mark, "test", usage2, false);
  ASSERT_TRUE(flow1.Start(peer));
  ASSERT_TRUE(flow2.Start(peer));
  Expect(Next(), "start", 0);
  Expect(Next(), "start", 0);
  // Different values, as two fireflies can also be of the same flow
  usage.sent  = 5;
  usage2.sent = 7;
  json first = Next(), second = Next();
  ASSERT_FALSE(first.is_null());
  if (first["usage"]["sent"] == 7) std::swap(first, second);
  Expect(first, "ongoing", 5);
  Expect(second, "ongoing", 7);
}

// HTTP TPC does not count the data, so the usage comes from the socket.
TEST_F(PMarkFFTest, OngoingWithTheUsageOfTheSocket)
{
  XrdNetPMark::Handle put("http-put", 2, 16);
  XrdNetPMarkFF flow(put, "test");
  ASSERT_TRUE(flow.Start(peer));
  Expect(Next(), "start", 0);
  ASSERT_EQ(write(client, "12345", 5), 5);
#ifdef __linux__
  Expect(Next(), "ongoing", 5);
#else
  Expect(Next(), "ongoing", 0);
#endif
}

TEST_F(PMarkFFTest, NoIntervalNoOngoing)
{
  XrdNetPMarkConfig::ffEcho = 0;
  XrdNetPMarkFF flow(mark, "test", usage, false);
  ASSERT_TRUE(flow.Start(peer));
  Expect(Next(), "start", 0);
  EXPECT_TRUE(Next(3).is_null());
}
