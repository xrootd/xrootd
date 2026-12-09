//------------------------------------------------------------------------------
// Tests of the timeout ticks of XrdCl::Channel
//------------------------------------------------------------------------------

#include "XrdCl/XrdClDefaultEnv.hh"
#include "XrdCl/XrdClMessage.hh"
#include "XrdCl/XrdClPostMaster.hh"
#include "XrdCl/XrdClPostMasterInterfaces.hh"
#include "XrdCl/XrdClURL.hh"
#include "XrdCl/XrdClXRootDTransport.hh"
#include "XProtocol/XProtocol.hh"

#include <gtest/gtest.h>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <future>
#include <string>
#include <thread>

using namespace std::chrono_literals;

// The TickGeneratorTask of a channel runs on the thread of the task manager
// and calls Channel::Tick(). The tick reports the expired requests of the
// outgoing queues to their handlers on that same thread. If the last
// reference to the channel goes while the tick runs, the channel is destroyed
// on the thread of the task manager, from within TickGeneratorTask::Run().
// The channel must survive until the tick ends, and its destruction must not
// wait for the tick, which would be a deadlock.
//
// Here the handler of an expired request forces the disconnection of the
// channel, which takes the channel out of the map of the post master. This
// drops the last reference to the channel. No connection holds a reference:
// the server address refuses connections, so the stream waits for its next
// connection attempt with the request in its outgoing queue.
//
// The scenario runs in a child process. After a deadlock no cleanup is
// possible, and the child ends with _exit(), which runs no destructors. The
// parent limits the time of the child.
namespace
{
  [[noreturn]] void Fail( const char *defect )
  {
    std::fprintf( stderr, "%s\n", defect );
    _exit( 1 );
  }

  // Handler of a request which no server answers. When the request expires,
  // it forces the disconnection of its channel.
  class DisconnectOnExpiry : public XrdCl::MsgHandler
  {
    public:
      DisconnectOnExpiry( const XrdCl::URL &url, time_t expires ) :
        url( url ), expires( expires ) {}

      uint16_t Examine( std::shared_ptr<XrdCl::Message>& ) override
      {
        return Ignore;
      }

      uint16_t InspectStatusRsp() override { return Action::None; }

      uint16_t GetSid() const override { return 0; }

      uint8_t OnStreamEvent( StreamEvent, XrdCl::XRootDStatus ) override
      {
        return 0;
      }

      void OnStatusReady( const XrdCl::Message*,
                          XrdCl::XRootDStatus status ) override
      {
        if( reported.exchange( true ) ) return;
        if( status.code != XrdCl::errOperationExpired )
          Fail( "the request failed, but it did not expire" );

        // Drops the last reference to the channel, on the thread of the tick
        XrdCl::DefaultEnv::GetPostMaster()->ForceDisconnect( url );
        disconnected.set_value();
      }

      time_t GetExpiration() override { return expires; }

      std::future<void> Disconnected() { return disconnected.get_future(); }

    private:
      XrdCl::URL         url;
      time_t             expires;
      std::atomic<bool>  reported{ false };
      std::promise<void> disconnected;
  };

  [[noreturn]] void DestroyTheChannelInItsTick()
  {
    XrdCl::Env *env = XrdCl::DefaultEnv::GetEnv();
    env->PutInt( "TimeoutResolution", 1 );
    env->PutInt( "ConnectionWindow", 60 );
    env->PutInt( "ConnectionRetry", 5 );

    // A bound socket without listen() refuses connections to its port
    int fd = socket( AF_INET, SOCK_STREAM, 0 );
    if( fd < 0 ) Fail( "socket() failed" );
    sockaddr_in addr{};
    addr.sin_family      = AF_INET;
    addr.sin_addr.s_addr = htonl( INADDR_LOOPBACK );
    addr.sin_port        = 0;
    socklen_t len = sizeof( addr );
    if( bind( fd, (sockaddr*)&addr, sizeof( addr ) ) != 0 ||
        getsockname( fd, (sockaddr*)&addr, &len ) != 0 )
      Fail( "the socket could not be bound" );

    XrdCl::URL url( "root://127.0.0.1:" + std::to_string( ntohs( addr.sin_port ) ) );

    XrdCl::Message *msg = new XrdCl::Message();
    msg->Allocate( sizeof( ClientPingRequest ) );
    msg->Zero();
    msg->SetDescription( "kXR_ping ()" );
    ClientPingRequest *request = (ClientPingRequest *)msg->GetBuffer();
    request->requestid = kXR_ping;
    request->dlen      = 0;
    XrdCl::XRootDTransport::MarshallRequest( msg );

    time_t expires = ::time( nullptr ) + 1;
    DisconnectOnExpiry *handler = new DisconnectOnExpiry( url, expires );
    auto disconnected = handler->Disconnected();

    XrdCl::XRootDStatus st = XrdCl::DefaultEnv::GetPostMaster()->Send(
                                url, msg, handler, false, expires );
    if( !st.IsOK() ) Fail( "the request could not be queued" );

    if( disconnected.wait_for( 10s ) != std::future_status::ready )
      Fail( "the tick which destroys its channel did not end within 10 s "
            "(deadlock in TickGeneratorTask)" );

    // Let the tick end and the channel go, which must not crash
    std::this_thread::sleep_for( 2s );

    close( fd );
    _exit( 0 );
  }
}

TEST(ChannelTest, ChannelDestroyedDuringItsTick)
{
  pid_t pid = fork();
  ASSERT_NE( pid, -1 ) << "fork failed";
  if( pid == 0 ) DestroyTheChannelInItsTick();

  int status = 0;
  pid_t rc;
  auto deadline = std::chrono::steady_clock::now() + 30s;
  while( ( rc = waitpid( pid, &status, WNOHANG ) ) == 0 &&
         std::chrono::steady_clock::now() < deadline )
    std::this_thread::sleep_for( 10ms );

  if( rc == 0 )
  {
    kill( pid, SIGKILL );
    waitpid( pid, &status, 0 );
    FAIL() << "the child process did not end within 30 s";
  }

  ASSERT_EQ( rc, pid ) << "waitpid failed";
  ASSERT_TRUE( WIFEXITED( status ) ) << "the child process ended by a signal";
  EXPECT_EQ( WEXITSTATUS( status ), 0 ) << "the defect is in the output of the child process";
}
