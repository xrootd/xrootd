//------------------------------------------------------------------------------
// Tests of XrdSys::IOEvents
//------------------------------------------------------------------------------

#include "XrdSys/XrdSysIOEvents.hh"

#include <gtest/gtest.h>

#include <signal.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <thread>
#include <vector>

using namespace std::chrono_literals;
using namespace XrdSys::IOEvents;

namespace
{
  struct NoOp : public CallBack
  {
    bool Event( Channel*, void*, int ) override { return true; }
  };

  [[noreturn]] void Fail( const char *defect )
  {
    std::fprintf( stderr, "%s\n", defect );
    _exit( 1 );
  }

  //----------------------------------------------------------------------------
  // Stop a poller while another thread deletes its channels. A delete sends a
  // command to the poller thread and waits for its confirmation. A command
  // after the end of the poller thread waited forever, and the stop used a
  // channel which a delete freed at the same time.
  //----------------------------------------------------------------------------
  [[noreturn]] void StopWhileChannelsAreDeleted()
  {
    NoOp callBack;

    for( int round = 0; round < 200; ++round )
    {
      int eNum;
      const char *eTxt = nullptr;
      Poller *poller = Poller::Create( eNum, &eTxt );
      if( !poller ) Fail( "the poller was not created" );

      std::vector<int>      fds;
      std::vector<Channel*> channels;

      for( int i = 0; i < 64; ++i )
      {
        int pair[2];
        if( socketpair( AF_UNIX, SOCK_STREAM, 0, pair ) ) Fail( "socketpair failed" );
        fds.push_back( pair[0] );
        fds.push_back( pair[1] );
        Channel *channel = new Channel( poller, pair[0], &callBack );
        if( !channel->Enable( Channel::readEvents ) ) Fail( "a channel was not enabled" );
        channels.push_back( channel );
      }

      std::atomic<bool> start{ false };
      std::thread deleter( [&]
      {
        while( !start ) std::this_thread::yield();
        for( Channel *channel : channels ) channel->Delete();
      } );

      start = true;
      poller->Stop();
      deleter.join();
      delete poller;

      for( int fd : fds ) close( fd );
    }

    _exit( 0 );
  }
}

// The scenario runs in a child process: a thread which waits forever, or the
// use of freed memory, cannot then end the test program. The parent limits the
// time of the child.
TEST(IOEventsTest, StopWhileAnotherThreadDeletesChannelsEnds)
{
  pid_t pid = fork();
  ASSERT_NE( pid, -1 ) << "fork failed";
  if( pid == 0 ) StopWhileChannelsAreDeleted();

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
  ASSERT_TRUE( WIFEXITED( status ) ) << "the child process ended by signal "
                                     << ( WIFSIGNALED( status ) ? WTERMSIG( status ) : 0 );
  EXPECT_EQ( WEXITSTATUS( status ), 0 ) << "the defect is in the output of the child process";
}
