//------------------------------------------------------------------------------
// Tests of XrdCl::Channel
//------------------------------------------------------------------------------

#include "XrdCl/XrdClChannel.hh"
#include "XrdCl/XrdClDefaultEnv.hh"
#include "XrdCl/XrdClJobManager.hh"
#include "XrdCl/XrdClMessage.hh"
#include "XrdCl/XrdClMessageUtils.hh"
#include "XrdCl/XrdClPoller.hh"
#include "XrdCl/XrdClPollerFactory.hh"
#include "XrdCl/XrdClPostMasterInterfaces.hh"
#include "XrdCl/XrdClTaskManager.hh"
#include "XrdCl/XrdClTransportManager.hh"
#include "XrdCl/XrdClURL.hh"
#include "XProtocol/XProtocol.hh"

#include <gtest/gtest.h>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <chrono>
#include <future>
#include <thread>
#include <memory>
#include <string>

using namespace std::chrono_literals;

namespace
{
  // A message handler which owns the last reference to its Channel and drops
  // it when its message expires. The expiry is reported by the thread that
  // runs the tick task of the Channel.
  class ChannelOwningHandler : public XrdCl::MsgHandler
  {
    public:
      ChannelOwningHandler( std::shared_ptr<XrdCl::Channel> channel,
                            std::promise<void> &released ):
        pChannel( std::move( channel ) ), pReleased( released ) {}

      uint16_t Examine( std::shared_ptr<XrdCl::Message> & ) override { return 0; }
      uint16_t InspectStatusRsp() override { return 0; }
      uint16_t GetSid() const override { return 0; }
      time_t   GetExpiration() override { return 0; }

      void OnStatusReady( const XrdCl::Message *, XrdCl::XRootDStatus ) override
      {
        pChannel.reset();
        pReleased.set_value();
        delete this;
      }

    private:
      std::shared_ptr<XrdCl::Channel> pChannel;
      std::promise<void>             &pReleased;
  };
}

// The tick task of a Channel reports expired messages. A handler of such a
// message can hold the last reference to the Channel, so the Channel is then
// destroyed by the tick task itself. That must neither deadlock on the mutex of
// the tick task nor touch the destroyed Channel afterwards.
TEST( ChannelTest, LastReferenceDroppedByTick )
{
  using namespace XrdCl;

  // A server which accepts one connection and drops it. An open socket holds a
  // reference to its Channel, so the connection must be gone for the handler
  // to own the last reference.
  int srv = socket( AF_INET, SOCK_STREAM, 0 );
  ASSERT_GE( srv, 0 );
  sockaddr_in addr = {};
  addr.sin_family      = AF_INET;
  addr.sin_addr.s_addr = htonl( INADDR_LOOPBACK );
  ASSERT_EQ( 0, bind( srv, (sockaddr*)&addr, sizeof( addr ) ) );
  ASSERT_EQ( 0, listen( srv, 1 ) );
  socklen_t len = sizeof( addr );
  ASSERT_EQ( 0, getsockname( srv, (sockaddr*)&addr, &len ) );

  std::thread server( [srv]{ close( accept( srv, nullptr, nullptr ) ); } );

  DefaultEnv::GetEnv()->PutInt( "TimeoutResolution", 1 );

  std::unique_ptr<Poller> poller( PollerFactory::CreatePoller( "built-in" ) );
  ASSERT_TRUE( poller->Initialize() );
  ASSERT_TRUE( poller->Start() );
  TaskManager taskManager;
  ASSERT_TRUE( taskManager.Start() );
  JobManager jobManager( 1 );
  ASSERT_TRUE( jobManager.Start() );

  URL url( "root://127.0.0.1:" + std::to_string( ntohs( addr.sin_port ) ) );
  TransportHandler *transport =
    DefaultEnv::GetTransportManager()->GetHandler( "root" );
  ASSERT_NE( nullptr, transport );

  std::promise<void> released;
  auto done = released.get_future();
  {
    std::shared_ptr<Channel> channel( new Channel( url, poller.get(), transport,
                                                   &taskManager, &jobManager,
                                                   url ) );
    channel->SetSelf( channel );

    Message           *msg;
    ClientPingRequest *req;
    MessageUtils::CreateRequest( msg, req );
    req->requestid = kXR_ping;
    auto handler = new ChannelOwningHandler( channel, released );
    ASSERT_TRUE( channel->Send( msg, handler, false, ::time( 0 ) + 1 ).IsOK() );
  }

  // The deadlock is a hang, so give up on it and leave without cleanup
  if( done.wait_for( 15s ) != std::future_status::ready )
  {
    ADD_FAILURE() << "the tick task deadlocked destroying its Channel";
    _exit( 1 );
  }

  server.join();
  taskManager.Stop();
  jobManager.Stop();
  poller->Stop();
  close( srv );
}
