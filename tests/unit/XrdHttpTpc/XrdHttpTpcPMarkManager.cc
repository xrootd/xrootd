#undef NDEBUG

#include "XrdHttpTpc/XrdHttpTpcPMarkManager.hh"
#include "XrdHttpTpc/XrdHttpTpcTPC.hh"

#include <gtest/gtest.h>

#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <set>
#include <string>
#include <vector>

using XrdHttpTpc::PMarkManager;

namespace
{
// Records what the manager marks, and refuses the ports in the set
class FakePMark : public XrdNetPMark
{
public:
  class FakeHandle : public Handle
  {
  public:
    FakeHandle(FakePMark &owner, int port) : owner(owner), port(port) {}
    ~FakeHandle() override { owner.ended.push_back(port); }

  private:
    FakePMark &owner;
    int port;
  };

  Handle *Begin(XrdSecEntity &client, const char *path, const char *cgi,
                const char *) override
  {
    const int port = client.addrInfo->Port();
    tried.push_back(port);
    lastPath = path;
    lastCgi = cgi;
    if (client.vorg) lastUser = std::string(client.name) + " " + client.vorg + " " + client.role;
    if (refused.count(port)) return nullptr;
    begun.push_back(port);
    return new FakeHandle(*this, port);
  }

  // This one does not check the domain of the peer
  Handle *Begin(XrdNetAddrInfo &addr, Handle &, const char *) override
  {
    begun.push_back(addr.Port());
    return new FakeHandle(*this, addr.Port());
  }

  std::set<int> refused;
  std::vector<int> tried, begun, ended;
  std::string lastPath, lastCgi, lastUser;
};

// A server which accepts connections, as the kernel completes them
class Listener
{
public:
  Listener() : fd(socket(AF_INET, SOCK_STREAM, 0))
  {
    socklen_t len = sizeof(addr);
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(fd, Addr(), len) || listen(fd, 8) || getsockname(fd, Addr(), &len))
      ADD_FAILURE() << "unable to listen";
  }
  ~Listener() { close(fd); }

  sockaddr *Addr() { return reinterpret_cast<sockaddr *>(&addr); }
  int Port() const { return ntohs(addr.sin_port); }

private:
  int fd;
  sockaddr_in addr{};
};

using Ports = std::vector<int>;
}

class PMarkManagerTest : public testing::Test
{
protected:
  // Register a socket as the callback of libcurl does, then connect it
  int Connect(PMarkManager &manager, Listener &server)
  {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    manager.addFd(fd, server.Addr());
    EXPECT_EQ(0, connect(fd, server.Addr(), sizeof(sockaddr_in)));
    return fd;
  }

  // Close it the way the close callback does
  void Close(PMarkManager &manager, int fd)
  {
    manager.endPmark(fd);
    close(fd);
  }

  FakePMark pmark;
  XrdSecEntity user;
  Listener one, two;
};

TEST_F(PMarkManagerTest, MarksEachSocketOfTheTransfer)
{
  PMarkManager manager(&pmark, user, 144, "/file", TPC::TpcType::Pull);
  int probe = Connect(manager, one);
  manager.beginPMarks();
  EXPECT_EQ(pmark.begun, Ports{}); // This one is not for the transfer

  manager.startTransfer();
  int a = Connect(manager, one), b = Connect(manager, two);
  manager.beginPMarks();
  manager.beginPMarks();
  EXPECT_EQ(Ports({one.Port(), two.Port()}), pmark.begun);
  EXPECT_EQ("/file", pmark.lastPath);
  EXPECT_EQ("scitag.flow=144&pmark.appname=http-put", pmark.lastCgi);

  Close(manager, a);
  EXPECT_EQ(Ports{one.Port()}, pmark.ended);
  Close(manager, b);
  Close(manager, probe);
  EXPECT_EQ(Ports({one.Port(), two.Port()}), pmark.ended);
}

TEST_F(PMarkManagerTest, SkipsOnlyTheSocketThatIsRefused)
{
  // A redirector in the local domain and a data server outside of it
  PMarkManager manager(&pmark, user, 144, "/file", TPC::TpcType::Push);
  pmark.refused = {one.Port()};
  manager.startTransfer();
  int a = Connect(manager, one), b = Connect(manager, two);
  manager.beginPMarks();
  manager.beginPMarks();
  EXPECT_EQ(Ports({one.Port(), two.Port()}), pmark.tried);
  EXPECT_EQ(Ports{two.Port()}, pmark.begun);

  // The configuration also decides about a socket which comes later
  int c = Connect(manager, one);
  manager.beginPMarks();
  EXPECT_EQ(Ports{two.Port()}, pmark.begun);
  for (int fd : {a, b, c}) Close(manager, fd);
}

TEST_F(PMarkManagerTest, ForgetsASocketThatClosesBeforeItsMark)
{
  PMarkManager manager(&pmark, user, 144, "/file", TPC::TpcType::Pull);
  manager.startTransfer();
  int first = Connect(manager, one);
  Close(manager, first);
  int second = Connect(manager, two);
  ASSERT_EQ(first, second); // The kernel gives the lowest free descriptor
  manager.beginPMarks();
  EXPECT_EQ(Ports{two.Port()}, pmark.begun);
  Close(manager, second);
  EXPECT_EQ(Ports{two.Port()}, pmark.ended);
}

TEST_F(PMarkManagerTest, MarksNothingWithoutATag)
{
  PMarkManager manager(&pmark, user, -1, "/file", TPC::TpcType::Pull);
  EXPECT_FALSE(manager.isEnabled());
  EXPECT_FALSE(PMarkManager(nullptr, user, 144, "/file", TPC::TpcType::Pull).isEnabled());
  manager.startTransfer();
  manager.beginPMarks();
  EXPECT_EQ(Ports{}, pmark.begun);
}

TEST_F(PMarkManagerTest, WaitsUntilTheSocketIsConnected)
{
  PMarkManager manager(&pmark, user, 144, "/file", TPC::TpcType::Pull);
  manager.startTransfer();
  int slow = socket(AF_INET, SOCK_STREAM, 0);
  manager.addFd(slow, one.Addr());
  int fast = Connect(manager, two);
  manager.beginPMarks();
  EXPECT_EQ(Ports{two.Port()}, pmark.tried);

  ASSERT_EQ(0, connect(slow, one.Addr(), sizeof(sockaddr_in)));
  manager.beginPMarks();
  EXPECT_EQ(Ports({two.Port(), one.Port()}), pmark.begun);
  Close(manager, slow);
  Close(manager, fast);
}

TEST_F(PMarkManagerTest, PassesTheUserThatAskedForTheCopy)
{
  char name[] = "alice", vorg[] = "atlas", role[] = "production";
  user.name = name;
  user.vorg = vorg;
  user.role = role;
  PMarkManager manager(&pmark, user, 144, "/file", TPC::TpcType::Pull);
  manager.startTransfer();
  int fd = Connect(manager, one);
  manager.beginPMarks();
  EXPECT_EQ(Ports{one.Port()}, pmark.begun); // The address is that of the peer
  EXPECT_EQ("alice atlas production", pmark.lastUser);
  Close(manager, fd);
}
