//------------------------------------------------------------------------------
// Copyright (c) 2023 by European Organization for Nuclear Research (CERN)
// Author: Angelo Galavotti <agalavottib@gmail.com>
//------------------------------------------------------------------------------
// This file is part of the XRootD software suite.
//
// XRootD is free software: you can redistribute it and/or modify
// it under the terms of the GNU Lesser General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//
// XRootD is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU Lesser General Public License
// along with XRootD.  If not, see <http://www.gnu.org/licenses/>.
//
// In applying this licence, CERN does not waive the privileges and immunities
// granted to it by virtue of its status as an Intergovernmental Organization
// or submit itself to any jurisdiction.
//------------------------------------------------------------------------------

#include <gtest/gtest.h>
#include "XrdCl/XrdClAnyObject.hh"
#include "GTestXrdHelpers.hh"
#include "XrdCl/XrdClTaskManager.hh"
#include "XrdCl/XrdClSIDManager.hh"
#include "XrdCl/XrdClPropertyList.hh"
#include "XrdCl/XrdClUtils.hh"

#include <climits>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>

#include <stdlib.h>
#include <unistd.h>

//------------------------------------------------------------------------------
// Declaration
//------------------------------------------------------------------------------

class A
{
  public:
    A( bool &st ): a(0.0), stat(st) {}
    ~A() { stat = true; }
    double  a;
    bool   &stat;
};

class B
{
  public:
    int b;
};

//------------------------------------------------------------------------------
// Any test
//------------------------------------------------------------------------------
TEST(UtilsTest, AnyObjectDeletesOnlyTheObjectItOwns)
{
  bool destructorCalled1 = false;
  bool destructorCalled2 = false;
  bool destructorCalled3 = false;
  A *a1 = new A( destructorCalled1 );
  A *a2 = new A( destructorCalled2 );
  A *a3 = new A( destructorCalled3 );
  A *a4 = 0;
  B *b  = 0;

  XrdCl::AnyObject *any1 = new XrdCl::AnyObject();
  XrdCl::AnyObject *any2 = new XrdCl::AnyObject();
  XrdCl::AnyObject *any3 = new XrdCl::AnyObject();
  XrdCl::AnyObject *any4 = new XrdCl::AnyObject();

  any1->Set( a1 );
  any1->Get( b );
  any1->Get( a4 );
  EXPECT_FALSE( b );
  EXPECT_TRUE( a4 );
  EXPECT_TRUE( any1->HasOwnership() );

  delete any1;
  EXPECT_TRUE( destructorCalled1 );

  any2->Set( a2 );
  any2->Set( (int*)0 );
  delete any2;
  EXPECT_TRUE( !destructorCalled2 );
  delete a2;

  any3->Set( a3, false );
  EXPECT_TRUE( !any3->HasOwnership() );
  delete any3;
  EXPECT_TRUE( !destructorCalled3 );
  delete a3;

  // test destruction of an empty object
  delete any4;
}

//------------------------------------------------------------------------------
// Some tasks that do something
//------------------------------------------------------------------------------
class TestTask1: public XrdCl::Task
{
  public:
    TestTask1( std::vector<time_t> &runs ): pRuns( runs )
    {
      SetName( "TestTask1" );
    }
    virtual time_t Run( time_t now )
    {
      pRuns.push_back( now );
      return 0;
    }
  private:
    std::vector<time_t> &pRuns;
};

class TestTask2: public XrdCl::Task
{
  public:
    TestTask2( std::vector<time_t> &runs ): pRuns( runs )
    {
      SetName( "TestTask2" );
    }

    virtual time_t Run( time_t now )
    {
      pRuns.push_back( now );
      if( pRuns.size() >= 5 )
        return 0;
      return now+2;
    }
  private:
    std::vector<time_t> &pRuns;
};

//------------------------------------------------------------------------------
// Task Manager test
//------------------------------------------------------------------------------
TEST(UtilsTest, TaskManagerRunsTasksUntilTheyStopOrAreUnregistered)
{
  using namespace XrdCl;

  std::vector<time_t> runs1, runs2;
  Task *tsk1 = new TestTask1( runs1 );
  Task *tsk2 = new TestTask2( runs2 );

  TaskManager taskMan;
  EXPECT_TRUE( taskMan.Start() );

  time_t now = ::time(0);
  taskMan.RegisterTask( tsk1, now+2 );
  taskMan.RegisterTask( tsk2, now+1 );

  ::sleep( 6 );
  taskMan.UnregisterTask( tsk2 );
  ::sleep( 1 );

  EXPECT_EQ( runs1.size(), 1u );
  EXPECT_EQ( runs2.size(), 3u );
  EXPECT_TRUE( taskMan.Stop() );
}

//------------------------------------------------------------------------------
// SID Manager test
//------------------------------------------------------------------------------
TEST(UtilsTest, SIDManagerAllocatesUniqueSIDsAndTracksTimedOutOnes)
{
  using namespace XrdCl;
  std::shared_ptr<SIDManager> manager = SIDMgrPool::Instance().GetSIDMgr( "root://fake:1094//dir/file" );

  uint8_t sid1[2];
  uint8_t sid2[2];
  uint8_t sid3[2];
  uint8_t sid4[2];
  uint8_t sid5[2];

  EXPECT_XRDST_OK( manager->AllocateSID( sid1 ) );
  EXPECT_XRDST_OK( manager->AllocateSID( sid2 ) );
  manager->ReleaseSID( sid2 );
  EXPECT_XRDST_OK( manager->AllocateSID( sid3 ) );
  EXPECT_XRDST_OK( manager->AllocateSID( sid4 ) );
  EXPECT_XRDST_OK( manager->AllocateSID( sid5 ) );

  EXPECT_TRUE( (sid1[0] != sid2[0]) || (sid1[1] != sid2[1]) );
  EXPECT_EQ( manager->NumberOfTimedOutSIDs(), 0u );
  manager->TimeOutSID( sid4 );
  manager->TimeOutSID( sid5 );
  EXPECT_EQ( manager->NumberOfTimedOutSIDs(), 2u );
  EXPECT_FALSE( manager->IsTimedOut( sid3 ) );
  EXPECT_FALSE( manager->IsTimedOut( sid1 ) );
  EXPECT_TRUE( manager->IsTimedOut( sid4 ) );
  EXPECT_TRUE( manager->IsTimedOut( sid5 ) );
  manager->ReleaseTimedOut( sid5 );
  EXPECT_FALSE( manager->IsTimedOut( sid5 ) );
  manager->ReleaseAllTimedOut();
  EXPECT_EQ( manager->NumberOfTimedOutSIDs(), 0u );
}

//------------------------------------------------------------------------------
// Property List test
//------------------------------------------------------------------------------
TEST(UtilsTest, PropertyListReturnsTheValuesThatWereSet)
{
  using namespace XrdCl;
  PropertyList l;
  l.Set( "s1", "test string 1" );
  l.Set( "i1", 123456789123ULL );

  uint64_t i1;
  std::string s1;

  EXPECT_TRUE( l.Get( "s1", s1 ) );
  EXPECT_EQ( s1, "test string 1" );
  EXPECT_TRUE( l.Get( "i1", i1 ) );
  EXPECT_EQ( i1, 123456789123ULL );
  EXPECT_TRUE( l.HasProperty( "s1" ) );
  EXPECT_TRUE( !l.HasProperty( "s2" ) );
  EXPECT_TRUE( l.HasProperty( "i1" ) );

  for( int i = 0; i < 1000; ++i )
    l.Set( "vect_int", i, i+1000 );

  int i;
  int num;
  for( i = 0; l.HasProperty( "vect_int", i ); ++i )
  {
    EXPECT_TRUE( l.Get( "vect_int", i, num ) );
    EXPECT_TRUE( num = i+1000 );
  }
  EXPECT_EQ( i, 1000 );

  XRootDStatus st1, st2;
  st1.SetErrorMessage( "test error message" );
  l.Set( "status", st1 );
  EXPECT_TRUE( l.Get( "status", st2 ) );
  EXPECT_EQ( st2.status, st1.status );
  EXPECT_EQ( st2.code  , st1.code );
  EXPECT_EQ( st2.errNo , st1.errNo );
  EXPECT_EQ( st2.GetErrorMessage(), st1.GetErrorMessage() );

  std::vector<std::string> v1, v2;
  v1.push_back( "test string 1" );
  v1.push_back( "test string 2" );
  v1.push_back( "test string 3" );
  l.Set( "vector", v1 );
  EXPECT_TRUE( l.Get( "vector", v2 ) );
  for( size_t i = 0; i < v1.size(); ++i )
    EXPECT_EQ( v1[i], v2[i] );
}

//------------------------------------------------------------------------------
// Config files
//------------------------------------------------------------------------------
namespace
{
  // A config file with the given contents, removed at the end of the test
  class ConfigFile
  {
    public:
      explicit ConfigFile( const std::string &contents )
      {
        path = ( std::filesystem::temp_directory_path() /
                 "xrdcl-config.XXXXXX" ).string();
        int fd = mkstemp( path.data() );
        EXPECT_NE( fd, -1 );
        close( fd );
        std::ofstream( path ) << contents;
      }

      ~ConfigFile() { std::filesystem::remove( path ); }

      std::string path;
  };
}

TEST(UtilsTest, ProcessConfigSplitsALineAtTheFirstEqualSign)
{
  ConfigFile file( "# comment\n"
                   "url = s3://host/path?a=b&c=d\n"
                   "   \n"
                   "  # indented comment\n"
                   "empty =\n"
                   "\tkey=value \n"
                   "crlf = yes\r\n" );

  std::map<std::string, std::string> config;
  auto st = XrdCl::Utils::ProcessConfig( config, file.path );
  ASSERT_TRUE( st.IsOK() ) << st.ToString();

  const std::map<std::string, std::string> expected{
    { "url", "s3://host/path?a=b&c=d" }, { "empty", "" }, { "key", "value" },
    { "crlf", "yes" } };
  EXPECT_EQ( config, expected );
}

// XrdClHttp trims a token of a file with a CRLF line end
TEST(UtilsTest, TrimRemovesAllWhiteSpaceAtBothEnds)
{
  std::string str = " \t token with spaces \r\n";
  XrdCl::Utils::Trim( str );
  EXPECT_EQ( str, "token with spaces" );

  str = " \t\r\n";
  XrdCl::Utils::Trim( str );
  EXPECT_EQ( str, "" );
}

TEST(UtilsTest, ProcessConfigRejectsALineWithoutAKey)
{
  std::map<std::string, std::string> config;

  ConfigFile noEqual( "key value\n" );
  EXPECT_EQ( XrdCl::Utils::ProcessConfig( config, noEqual.path ).code,
             XrdCl::errConfig );

  ConfigFile noKey( " = value\n" );
  EXPECT_EQ( XrdCl::Utils::ProcessConfig( config, noKey.path ).code,
             XrdCl::errConfig );
}

// DefaultEnv reads ~/.xrootd/client.conf and then XRD_CLCONFFILE into one map
TEST(UtilsTest, ProcessConfigAddsAFileToTheKeysOfAnEarlierFile)
{
  ConfigFile earlier( "kept = earlier\nreplaced = earlier\n" );
  ConfigFile later( "replaced = later\nadded = later\n" );
  ConfigFile invalid( "invalid = later\nno equal sign\n" );

  std::map<std::string, std::string> config;
  ASSERT_TRUE( XrdCl::Utils::ProcessConfig( config, earlier.path ).IsOK() );
  ASSERT_TRUE( XrdCl::Utils::ProcessConfig( config, later.path ).IsOK() );
  // An invalid file does not change the map
  EXPECT_FALSE( XrdCl::Utils::ProcessConfig( config, invalid.path ).IsOK() );

  const std::map<std::string, std::string> expected{
    { "kept", "earlier" }, { "replaced", "later" }, { "added", "later" } };
  EXPECT_EQ( config, expected );
}

TEST(UtilsTest, ProcessConfigDirReadsTheFilesInAlphabeticOrder)
{
  std::string dir = ( std::filesystem::temp_directory_path() /
                      "xrdcl-config-dir.XXXXXX" ).string();
  ASSERT_NE( mkdtemp( dir.data() ), nullptr );
  const std::filesystem::path path( dir );

  // Made in another order than the alphabetic one
  std::ofstream( path / "c.conf" ) << "key = c\nc = c\n";
  std::ofstream( path / "a.conf" ) << "key = a\na = a\n";
  std::ofstream( path / "b.conf" ) << "key = b\nb = b\n";
  std::ofstream( path / "d.txt" ) << "key = d\n";

  std::map<std::string, std::string> config{ { "earlier", "yes" } };
  auto st = XrdCl::Utils::ProcessConfigDir( config, dir );
  std::filesystem::remove_all( path );
  ASSERT_TRUE( st.IsOK() ) << st.ToString();

  const std::map<std::string, std::string> expected{
    { "earlier", "yes" }, { "key", "c" }, { "a", "a" }, { "b", "b" },
    { "c", "c" } };
  EXPECT_EQ( config, expected );
}

TEST(UtilsTest, ToIntAcceptsOnlyANumberInTheRangeOfInt)
{
  int value = 0;
  EXPECT_TRUE( XrdCl::Utils::ToInt( "42", value ) );
  EXPECT_EQ( value, 42 );
  EXPECT_TRUE( XrdCl::Utils::ToInt( "0x10", value ) );
  EXPECT_EQ( value, 16 );
  EXPECT_TRUE( XrdCl::Utils::ToInt( "-2147483648", value ) );
  EXPECT_EQ( value, INT_MIN );
  EXPECT_TRUE( XrdCl::Utils::ToInt( "2147483647", value ) );
  EXPECT_EQ( value, INT_MAX );

  value = 7;
  EXPECT_FALSE( XrdCl::Utils::ToInt( "2147483648", value ) );
  EXPECT_FALSE( XrdCl::Utils::ToInt( "4294967304", value ) );
  EXPECT_FALSE( XrdCl::Utils::ToInt( "99999999999999999999999", value ) );
  EXPECT_FALSE( XrdCl::Utils::ToInt( "", value ) );
  EXPECT_FALSE( XrdCl::Utils::ToInt( "12abc", value ) );
  EXPECT_EQ( value, 7 );
}
