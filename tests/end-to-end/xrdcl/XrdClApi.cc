//------------------------------------------------------------------------------
// xrdcl-api: run single XrdCl calls against a server, for the end-to-end
// tests of the XrdCl API calls which no command-line tool makes.
//
// Each command does one call, or a short sequence of calls, prints the result
// to stdout and exits with 0 on success, 1 on error, 2 on a usage error, and 3
// when the server does not support the operation.
//------------------------------------------------------------------------------

#include "XProtocol/XProtocol.hh"
#include "XrdCl/XrdClFile.hh"
#include "XrdCl/XrdClCheckpointOperation.hh"
#include "XrdCl/XrdClFileOperations.hh"
#include "XrdCl/XrdClFileSystem.hh"
#include "XrdCl/XrdClPollerBuiltIn.hh"
#include "XrdCl/XrdClSocket.hh"
#include "XrdCl/XrdClURL.hh"
#include "XrdOuc/XrdOucCRC.hh"

#include <arpa/inet.h>
#include <csignal>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#include <atomic>
#include <cerrno>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <iostream>
#include <map>
#include <mutex>
#include <random>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

using namespace XrdCl;

namespace
{

constexpr int ExitError       = 1;
constexpr int ExitUsage       = 2;
constexpr int ExitUnsupported = 3;

struct Failure
{
  int         code;
  std::string message;
};

// Throw a failure for a status which is not OK
void Check( const XRootDStatus &st, const std::string &what )
{
  if( st.IsOK() ) return;

  if( st.code == errErrorResponse && st.errNo == kXR_Unsupported )
    throw Failure{ ExitUnsupported, what + ": " + st.ToStr() };

  throw Failure{ ExitError, what + ": " + st.ToStr() };
}

void Usage( const std::string &message )
{
  throw Failure{ ExitUsage, message };
}

uint64_t ToNumber( const std::string &text )
{
  size_t end = 0;
  uint64_t value = 0;

  try { value = std::stoull( text, &end ); }
  catch( ... ) { end = 0; }

  if( end == 0 || end != text.size() )
    Usage( "not a number: '" + text + "'" );

  return value;
}

// Split "a:b:c" into its fields
std::vector<std::string> Fields( const std::string &text )
{
  std::vector<std::string> fields;
  std::stringstream ss( text );
  std::string field;

  while( std::getline( ss, field, ':' ) )
    fields.push_back( field );

  return fields;
}

// Copy the stream buffer, not through std::istreambuf_iterator, for which
// GCC 13 warns about a null pointer dereference in libstdc++
std::string ReadStream( std::istream &in )
{
  std::ostringstream out;
  out << in.rdbuf();
  return out.str();
}

std::string ReadLocal( const std::string &path )
{
  std::ifstream in( path, std::ios::binary );

  if( !in ) throw Failure{ ExitError, "cannot read local file " + path };

  return ReadStream( in );
}

void Print( const void *data, size_t size )
{
  std::cout.write( static_cast<const char*>( data ), size );
}

// A file which is open for the lifetime of the object
class OpenFile
{
  public:
    OpenFile( const std::string &url, OpenFlags::Flags flags )
    {
      Check( file.Open( url, flags, Access::UR | Access::UW ), "open" );
    }

    ~OpenFile()
    {
      if( file.IsOpen() ) XRootDStatus st = file.Close();
    }

    void Close() { Check( file.Close(), "close" ); }

    uint64_t Size()
    {
      StatInfo *info = nullptr;
      Check( file.Stat( false, info ), "stat" );
      std::unique_ptr<StatInfo> owner( info );
      return info->GetSize();
    }

    File file;
};

//------------------------------------------------------------------------------
// Reads
//------------------------------------------------------------------------------

// read <url> <offset> <size>: File::Read, prints the data
int Read( const std::vector<std::string> &args )
{
  if( args.size() != 3 ) Usage( "read <url> <offset> <size>" );

  OpenFile f( args[0], OpenFlags::Read );
  std::vector<char> buffer( ToNumber( args[2] ) );
  uint32_t bytesRead = 0;

  Check( f.file.Read( ToNumber( args[1] ), buffer.size(), buffer.data(),
                      bytesRead ), "read" );
  Print( buffer.data(), bytesRead );
  f.Close();
  return 0;
}

// Fail when the checksums are not one CRC32C per page of the data read
void CheckPageCksums( uint64_t offset, const char *data, uint32_t length,
                      const std::vector<uint32_t> &cksums )
{
  std::vector<uint32_t> expected;
  while( length > 0 )
  {
    uint32_t pgsize = XrdSys::PageSize - offset % XrdSys::PageSize;
    if( pgsize > length ) pgsize = length;
    expected.push_back( XrdOucCRC::Calc32C( data, pgsize ) );
    data   += pgsize;
    offset += pgsize;
    length -= pgsize;
  }

  if( cksums.size() != expected.size() )
    throw Failure{ ExitError, "pgread: " + std::to_string( cksums.size() ) +
                   " checksums for " + std::to_string( expected.size() ) +
                   " pages" };

  for( size_t i = 0; i < expected.size(); ++i )
    if( cksums[i] != expected[i] )
      throw Failure{ ExitError, "pgread: bad checksum of page " +
                     std::to_string( i ) };
}

// pgread <url> <offset> <size>: File::PgRead, checks the checksums of the
// pages and prints the data
int PgRead( const std::vector<std::string> &args )
{
  if( args.size() != 3 ) Usage( "pgread <url> <offset> <size>" );

  OpenFile f( args[0], OpenFlags::Read );
  uint64_t offset = ToNumber( args[1] );
  std::vector<char> buffer( ToNumber( args[2] ) );
  std::vector<uint32_t> cksums;
  uint32_t bytesRead = 0;

  Check( f.file.PgRead( offset, buffer.size(), buffer.data(), cksums,
                        bytesRead ), "pgread" );
  CheckPageCksums( offset, buffer.data(), bytesRead, cksums );
  Print( buffer.data(), bytesRead );
  f.Close();
  return 0;
}

// readv <url> <offset>:<size>...: File::VectorRead, prints the data of all
// chunks in order
int ReadV( const std::vector<std::string> &args )
{
  if( args.size() < 2 ) Usage( "readv <url> <offset>:<size>..." );

  OpenFile f( args[0], OpenFlags::Read );
  ChunkList chunks;
  std::vector<std::vector<char>> buffers;

  for( size_t i = 1; i < args.size(); ++i )
  {
    auto fields = Fields( args[i] );
    if( fields.size() != 2 ) Usage( "not <offset>:<size>: " + args[i] );
    buffers.emplace_back( ToNumber( fields[1] ) );
  }

  for( size_t i = 1; i < args.size(); ++i )
  {
    auto &buffer = buffers[i - 1];
    chunks.emplace_back( ToNumber( Fields( args[i] )[0] ), buffer.size(),
                         buffer.data() );
  }

  VectorReadInfo *info = nullptr;
  Check( f.file.VectorRead( chunks, nullptr, info ), "readv" );
  std::unique_ptr<VectorReadInfo> owner( info );

  for( auto &chunk : info->GetChunks() )
    Print( chunk.buffer, chunk.length );

  f.Close();
  return 0;
}

// open <url> [refresh]: File::Open for reading, with OpenFlags::Refresh when
// given, then File::Close
int Open( const std::vector<std::string> &args )
{
  if( args.empty() || args.size() > 2 || ( args.size() == 2 && args[1] != "refresh" ) )
    Usage( "open <url> [refresh]" );

  OpenFile f( args[0], args.size() == 2 ? OpenFlags::Read | OpenFlags::Refresh
                                        : OpenFlags::Read );
  f.Close();
  return 0;
}

// stat <url> [force]: File::Stat, prints the size
int Stat( const std::vector<std::string> &args )
{
  if( args.empty() || args.size() > 2 || ( args.size() == 2 && args[1] != "force" ) )
    Usage( "stat <url> [force]" );

  OpenFile f( args[0], OpenFlags::Read );
  StatInfo *info = nullptr;

  Check( f.file.Stat( args.size() == 2, info ), "stat" );
  std::unique_ptr<StatInfo> owner( info );
  std::cout << info->GetSize() << '\n';
  f.Close();
  return 0;
}

// visa <url>: File::Visa, a query of the open file, prints the response
int Visa( const std::vector<std::string> &args )
{
  if( args.size() != 1 ) Usage( "visa <url>" );

  OpenFile f( args[0], OpenFlags::Read );
  Buffer *visa = nullptr;

  Check( f.file.Visa( visa ), "visa" );
  std::unique_ptr<Buffer> owner( visa );
  Print( visa->GetBuffer(), visa->GetSize() );
  f.Close();
  return 0;
}

//------------------------------------------------------------------------------
// Writes, on files which exist
//------------------------------------------------------------------------------

// write <url> <offset>: File::Write of stdin, then File::Sync
int Write( const std::vector<std::string> &args )
{
  if( args.size() != 2 ) Usage( "write <url> <offset>" );

  std::string data = ReadStream( std::cin );
  OpenFile f( args[0], OpenFlags::Update );

  Check( f.file.Write( ToNumber( args[1] ), data.size(), data.data() ), "write" );
  Check( f.file.Sync(), "sync" );
  f.Close();
  return 0;
}

// pgwrite <url> <offset>: File::PgWrite of stdin
int PgWrite( const std::vector<std::string> &args )
{
  if( args.size() != 2 ) Usage( "pgwrite <url> <offset>" );

  std::string data = ReadStream( std::cin );
  OpenFile f( args[0], OpenFlags::Update );
  std::vector<uint32_t> cksums;

  Check( f.file.PgWrite( ToNumber( args[1] ), data.size(), data.data(),
                         cksums ), "pgwrite" );
  f.Close();
  return 0;
}

// writev <url> <offset> <file>...: File::WriteV, one buffer for each file
int WriteV( const std::vector<std::string> &args )
{
  if( args.size() < 3 ) Usage( "writev <url> <offset> <file>..." );

  std::vector<std::string> data;
  std::vector<iovec> iov;

  for( size_t i = 2; i < args.size(); ++i )
    data.push_back( ReadLocal( args[i] ) );

  for( auto &d : data )
    iov.push_back( { d.data(), d.size() } );

  OpenFile f( args[0], OpenFlags::Update );
  Check( f.file.WriteV( ToNumber( args[1] ), iov.data(), iov.size() ), "writev" );
  f.Close();
  return 0;
}

// vwrite <url> <offset>:<file>...: File::VectorWrite, one chunk for each file
int VectorWrite( const std::vector<std::string> &args )
{
  if( args.size() < 2 ) Usage( "vwrite <url> <offset>:<file>..." );

  std::vector<std::string> data;
  ChunkList chunks;

  for( size_t i = 1; i < args.size(); ++i )
  {
    auto fields = Fields( args[i] );
    if( fields.size() != 2 ) Usage( "not <offset>:<file>: " + args[i] );
    data.push_back( ReadLocal( fields[1] ) );
  }

  for( size_t i = 1; i < args.size(); ++i )
  {
    auto &d = data[i - 1];
    chunks.emplace_back( ToNumber( Fields( args[i] )[0] ), d.size(), d.data() );
  }

  OpenFile f( args[0], OpenFlags::Update );
  Check( f.file.VectorWrite( chunks ), "vwrite" );
  f.Close();
  return 0;
}

// truncate <url> <size>: File::Truncate on the open file
int Truncate( const std::vector<std::string> &args )
{
  if( args.size() != 2 ) Usage( "truncate <url> <size>" );

  OpenFile f( args[0], OpenFlags::Update );
  Check( f.file.Truncate( ToNumber( args[1] ) ), "truncate" );
  f.Close();
  return 0;
}

// checkpoint <url> <offset> commit|rollback: begin a checkpoint, write stdin
// at the offset with File::ChkptWrt, then commit or roll back
int Checkpoint( const std::vector<std::string> &args )
{
  if( args.size() != 3 || ( args[2] != "commit" && args[2] != "rollback" ) )
    Usage( "checkpoint <url> <offset> commit|rollback" );

  std::string data = ReadStream( std::cin );
  uint64_t offset = ToNumber( args[1] );
  auto end = ( args[2] == "commit" ? ChkPtCode::COMMIT : ChkPtCode::ROLLBACK );
  OpenFile f( args[0], OpenFlags::Update );

  Check( WaitFor( XrdCl::Checkpoint( f.file, ChkPtCode::BEGIN ) ), "checkpoint begin" );
  Check( WaitFor( ChkptWrt( f.file, offset, data.size(), data.data() ) ), "checkpointed write" );
  Check( WaitFor( XrdCl::Checkpoint( f.file, end ) ), "checkpoint " + args[2] );
  f.Close();
  return 0;
}

//------------------------------------------------------------------------------
// Extended attributes of an open file
//------------------------------------------------------------------------------

// xattr <url> set <name> <value> | get <name> | del <name> | list
int FileXAttr( const std::vector<std::string> &args )
{
  const std::string usage = "xattr <url> set <name> <value> | get <name> | del <name> | list";

  if( args.size() < 2 ) Usage( usage );

  const std::string &op = args[1];
  bool update = ( op == "set" || op == "del" );
  OpenFile f( args[0], update ? OpenFlags::Update : OpenFlags::Read );
  std::vector<XAttrStatus> result;

  if( op == "set" && args.size() == 4 )
    Check( f.file.SetXAttr( { { args[2], args[3] } }, result ), "set xattr" );
  else if( op == "del" && args.size() == 3 )
    Check( f.file.DelXAttr( { args[2] }, result ), "del xattr" );
  else if( op == "get" && args.size() == 3 )
  {
    std::vector<XAttr> attrs;
    Check( f.file.GetXAttr( { args[2] }, attrs ), "get xattr" );
    for( auto &a : attrs )
    {
      Check( a.status, "get xattr " + a.name );
      std::cout << a.value << '\n';
    }
  }
  else if( op == "list" && args.size() == 2 )
  {
    std::vector<XAttr> attrs;
    Check( f.file.ListXAttr( attrs ), "list xattr" );
    for( auto &a : attrs )
      std::cout << a.name << '=' << a.value << '\n';
  }
  else
    Usage( usage );

  for( auto &r : result )
    Check( r.status, op + " xattr " + r.name );

  f.Close();
  return 0;
}

//------------------------------------------------------------------------------
// Clones
//------------------------------------------------------------------------------

// clone <src-url> <dst-url> <dstoff>:<srcoff>:<size>...: create the target on
// the file system of the source, then clone the ranges of the source into it
int Clone( const std::vector<std::string> &args )
{
  if( args.size() < 3 ) Usage( "clone <src-url> <dst-url> <dstoff>:<srcoff>:<size>..." );

  OpenFile src( args[0], OpenFlags::Read );
  File dst;
  CloneLocations locs;

  for( size_t i = 2; i < args.size(); ++i )
  {
    auto fields = Fields( args[i] );
    if( fields.size() != 3 ) Usage( "not <dstoff>:<srcoff>:<size>: " + args[i] );
    locs.Add( src.file, ToNumber( fields[0] ), ToNumber( fields[1] ),
              ToNumber( fields[2] ) );
  }

  Check( dst.OpenUsingTemplate( src.file, args[1],
                                OpenFlags::New | OpenFlags::Update | OpenFlags::Samefs,
                                Access::UR | Access::UW ), "open target" );
  Check( dst.Clone( locs ), "clone" );
  Check( dst.Close(), "close target" );
  src.Close();
  return 0;
}

// dup <src-url> <dst-url>: create the target as a duplicate of the source
int Dup( const std::vector<std::string> &args )
{
  if( args.size() != 2 ) Usage( "dup <src-url> <dst-url>" );

  OpenFile src( args[0], OpenFlags::Read );
  File dst;

  Check( dst.OpenUsingTemplate( src.file, args[1],
                                OpenFlags::New | OpenFlags::Update | OpenFlags::Dup,
                                Access::UR | Access::UW ), "open duplicate" );
  Check( dst.Close(), "close duplicate" );
  src.Close();
  return 0;
}

//------------------------------------------------------------------------------
// File system requests
//------------------------------------------------------------------------------

// ping <url>: FileSystem::Ping
int Ping( const std::vector<std::string> &args )
{
  if( args.size() != 1 ) Usage( "ping <url>" );

  FileSystem fs{ URL( args[0] ) };
  Check( fs.Ping(), "ping" );
  return 0;
}

// protocol <url>: FileSystem::Protocol, prints the version and the host
// information flags in hexadecimal
int Protocol( const std::vector<std::string> &args )
{
  if( args.size() != 1 ) Usage( "protocol <url>" );

  FileSystem fs{ URL( args[0] ) };
  ProtocolInfo *info = nullptr;

  Check( fs.Protocol( info ), "protocol" );
  std::unique_ptr<ProtocolInfo> owner( info );
  std::cout << std::hex << "version=" << info->GetVersion()
            << " hostinfo=" << info->GetHostInfo() << '\n';
  return 0;
}

// sendinfo <url> <text>: FileSystem::SendInfo, prints the size of the id
int SendInfo( const std::vector<std::string> &args )
{
  if( args.size() != 2 ) Usage( "sendinfo <url> <text>" );

  FileSystem fs{ URL( args[0] ) };
  Buffer *id = nullptr;

  Check( fs.SendInfo( args[1], id ), "sendinfo" );
  std::unique_ptr<Buffer> owner( id );
  std::cout << id->GetSize() << '\n';
  return 0;
}

// dirlist <url> <path> [chunked]: FileSystem::DirList with stat information,
// prints the name of each entry. A chunked listing needs the asynchronous
// call, which gets one response for each chunk; the number of responses goes
// to stderr.
int DirList( const std::vector<std::string> &args )
{
  if( args.size() < 2 || args.size() > 3 || ( args.size() == 3 && args[2] != "chunked" ) )
    Usage( "dirlist <url> <path> [chunked]" );

  FileSystem fs{ URL( args[0] ) };

  if( args.size() == 2 )
  {
    DirectoryList *list = nullptr;
    Check( fs.DirList( args[1], DirListFlags::Stat, list ), "dirlist" );
    std::unique_ptr<DirectoryList> owner( list );

    for( auto it = list->Begin(); it != list->End(); ++it )
      std::cout << ( *it )->GetName() << '\n';

    return 0;
  }

  std::mutex mutex;
  std::condition_variable doneCV;
  bool done = false;
  size_t responses = 0;
  XRootDStatus last;
  std::vector<std::string> names;

  auto handler = ResponseHandler::Wrap( [&]( XRootDStatus &st, AnyObject &rsp )
  {
    std::lock_guard<std::mutex> lock( mutex );
    DirectoryList *list = nullptr;
    rsp.Get( list );
    if( list )
      for( auto it = list->Begin(); it != list->End(); ++it )
        names.push_back( ( *it )->GetName() );
    ++responses;
    if( !st.IsOK() || st.code != suContinue )
    {
      last = st;
      done = true;
      doneCV.notify_all();
    }
  } );

  Check( fs.DirList( args[1], DirListFlags::Stat | DirListFlags::Chunked, handler ),
         "dirlist" );

  std::unique_lock<std::mutex> lock( mutex );
  doneCV.wait( lock, [&] { return done; } );
  Check( last, "dirlist" );

  for( auto &name : names )
    std::cout << name << '\n';
  std::cerr << "responses: " << responses << '\n';
  return 0;
}

//------------------------------------------------------------------------------
// Concurrency
//------------------------------------------------------------------------------

// threads <url> <count>: read the file with one File object, each thread a
// part of it, all at the same time, then print the parts in order
int Threads( const std::vector<std::string> &args )
{
  if( args.size() != 2 ) Usage( "threads <url> <count>" );

  const uint64_t count = ToNumber( args[1] );
  if( count == 0 ) Usage( "the count must be at least 1" );

  OpenFile f( args[0], OpenFlags::Read );
  const uint64_t size  = f.Size();
  const uint64_t part  = ( size + count - 1 ) / count;
  std::vector<char> data( size );
  std::vector<std::thread> threads;
  std::atomic<bool> ok{ true };

  for( uint64_t i = 0; i < count; ++i )
    threads.emplace_back( [&, i]
    {
      uint64_t offset = std::min( i * part, size );
      uint32_t length = std::min( part, size - offset ), bytesRead = 0;
      if( !f.file.Read( offset, length, data.data() + offset, bytesRead ).IsOK() ||
          bytesRead != length )
        ok = false;
    } );

  for( auto &t : threads ) t.join();

  if( !ok ) throw Failure{ ExitError, "a concurrent read failed" };

  Print( data.data(), data.size() );
  f.Close();
  return 0;
}

// fork <url> <children> [seconds]: read the file, then fork the children one
// after the other; each child reads the file again with the inherited File
// object and must get the same data. Then close the file and wait for the
// given time, thus the idle connection can expire in the parent.
int Fork( const std::vector<std::string> &args )
{
  if( args.size() < 2 || args.size() > 3 ) Usage( "fork <url> <children> [seconds]" );

  const uint64_t pause = ( args.size() == 3 ? ToNumber( args[2] ) : 0 );

  OpenFile f( args[0], OpenFlags::Read );
  const uint64_t size = f.Size();
  std::vector<char> data( size ), again( size );
  uint32_t bytesRead = 0;

  Check( f.file.Read( 0, size, data.data(), bytesRead ), "read" );

  for( uint64_t i = 0; i < ToNumber( args[1] ); ++i )
  {
    pid_t pid = fork();

    if( pid < 0 ) throw Failure{ ExitError, "fork failed" };

    if( pid == 0 )
    {
      bool same = f.file.Read( 0, size, again.data(), bytesRead ).IsOK() &&
                  bytesRead == size && again == data;
      _exit( same && f.file.Close().IsOK() ? 0 : 1 );
    }

    int status = 0;
    if( waitpid( pid, &status, 0 ) != pid || !WIFEXITED( status ) ||
        WEXITSTATUS( status ) != 0 )
      throw Failure{ ExitError, "child " + std::to_string( i ) + " failed" };
  }

  f.Close();
  std::this_thread::sleep_for( std::chrono::seconds( pause ) );
  return 0;
}

// open-users <host:port> <path> <users> [seconds]: open the path as each user
// u0, u1, ... in turn, thus with one channel for each user, and print the
// error number of each failed open; then wait for the given time
int OpenUsers( const std::vector<std::string> &args )
{
  if( args.size() < 3 || args.size() > 4 ) Usage( "open-users <host:port> <path> <users> [seconds]" );

  for( uint64_t i = 0; i < ToNumber( args[2] ); ++i )
  {
    File file;
    std::string url = "root://u" + std::to_string( i ) + "@" + args[0] + "/" + args[1];
    XRootDStatus st = file.Open( url, OpenFlags::Read );

    if( st.IsOK() ) st = file.Close();
    else std::cout << st.errNo << '\n';
  }

  if( args.size() == 4 )
    std::this_thread::sleep_for( std::chrono::seconds( ToNumber( args[3] ) ) );

  return 0;
}

//------------------------------------------------------------------------------
// Transport: the XRootD handshake over a raw Socket
//------------------------------------------------------------------------------

constexpr uint32_t HandShakeResponseSize = 16;

ClientInitHandShake HandShake()
{
  ClientInitHandShake hs{};
  hs.fourth = htonl( 4 );
  hs.fifth  = htonl( 2012 );
  return hs;
}

// Print the protocol version and the server type of a handshake response
void PrintHandShake( const char *response )
{
  ServerInitHandShake body;
  memcpy( &body, response + 4, sizeof( body ) );
  std::cout << "msglen=" << ntohl( body.msglen )
            << " protover=" << std::hex << ntohl( body.protover ) << std::dec
            << " type=" << ntohl( body.msgval ) << '\n';
}

void Connect( Socket &socket, const std::string &host, const std::string &port,
              int family = AF_INET6 )
{
  Check( socket.Initialize( family ), "socket" );
  Check( socket.Connect( host, ToNumber( port ) ), "connect" );

  // the second call returns the name which the first one stored
  const std::string name = socket.GetSockName();
  if( name.empty() || socket.GetSockName() != name )
    throw Failure{ ExitError, "the connected socket has no stable name" };
}

// socket <host> <port> [ipv4]: send the handshake with Socket::WriteRaw, read
// the response with Socket::ReadRaw, and print it. The socket is of the IPv6
// family, which also connects to IPv4 addresses, or of the IPv4 family.
int SocketHandShake( const std::vector<std::string> &args )
{
  if( args.size() < 2 || args.size() > 3 || ( args.size() == 3 && args[2] != "ipv4" ) )
    Usage( "socket <host> <port> [ipv4]" );

  Socket socket;
  Connect( socket, args[0], args[1], args.size() == 3 ? AF_INET : AF_INET6 );

  ClientInitHandShake hs = HandShake();
  char response[HandShakeResponseSize];
  uint32_t bytes = 0;

  Check( socket.WriteRaw( &hs, sizeof( hs ), 10, bytes ), "write handshake" );
  Check( socket.ReadRaw( response, sizeof( response ), 10, bytes ), "read response" );

  PrintHandShake( response );
  socket.Close();
  return 0;
}

//------------------------------------------------------------------------------
// Transport: random data through a raw Socket and the Poller. An xrootd server
// cannot send random data to a raw socket, thus a peer on the loopback address
// runs in a thread of this process.
//------------------------------------------------------------------------------

constexpr size_t MaxPacket = 50000;

// The number of bytes and the CRC32C checksum of the data of one direction
struct Transfer
{
  uint64_t bytes = 0;
  uint32_t crc   = 0;

  void Add( const char *data, size_t size )
  {
    crc = XrdOucCRC::Calc32C( data, size, crc );
    bytes += size;
  }

  bool operator==( const Transfer &other ) const
  {
    return bytes == other.bytes && crc == other.crc;
  }
};

void RandomBytes( std::mt19937 &rng, char *data, size_t size )
{
  for( size_t i = 0; i < size; ++i )
    data[i] = static_cast<char>( rng() & 0xff );
}

// Write all bytes to a blocking descriptor of the peer, in slices of random
// size with short pauses, thus the client gets the data in many parts
bool PeerWrite( int fd, const char *data, size_t size, std::mt19937 &rng )
{
  std::uniform_int_distribution<size_t> slice( 1, 4096 );
  while( size > 0 )
  {
    ssize_t n = ::write( fd, data, std::min( size, slice( rng ) ) );
    if( n < 0 && errno == EINTR ) continue;
    if( n <= 0 ) return false;
    data += n;
    size -= n;
    if( rng() % 8 == 0 ) std::this_thread::sleep_for( std::chrono::microseconds( 200 ) );
  }
  return true;
}

bool PeerRead( int fd, char *data, size_t size )
{
  while( size > 0 )
  {
    ssize_t n = ::read( fd, data, size );
    if( n < 0 && errno == EINTR ) continue;
    if( n <= 0 ) return false;
    data += n;
    size -= n;
  }
  return true;
}

// The port of the local end of a descriptor
int LocalPort( int fd )
{
  sockaddr_in addr{};
  socklen_t len = sizeof( addr );
  if( ::getsockname( fd, reinterpret_cast<sockaddr*>( &addr ), &len ) != 0 )
    throw Failure{ ExitError, "getsockname failed" };
  return ntohs( addr.sin_port );
}

// A listening socket on 127.0.0.1, on a port which the system chooses
class Listener
{
  public:
    Listener()
    {
      fd = ::socket( AF_INET, SOCK_STREAM, 0 );
      sockaddr_in addr{};
      addr.sin_family      = AF_INET;
      addr.sin_addr.s_addr = htonl( INADDR_LOOPBACK );
      if( fd < 0 || ::bind( fd, reinterpret_cast<sockaddr*>( &addr ), sizeof( addr ) ) != 0 ||
          ::listen( fd, 128 ) != 0 )
        throw Failure{ ExitError, "cannot listen on the loopback address" };
      port = LocalPort( fd );
    }

    ~Listener() { if( fd >= 0 ) ::close( fd ); }

    // Accept a connection; return the descriptor and the port of the client
    int Accept( int &clientPort )
    {
      sockaddr_in addr{};
      socklen_t len = sizeof( addr );
      int conn;
      do conn = ::accept( fd, reinterpret_cast<sockaddr*>( &addr ), &len );
      while( conn < 0 && errno == EINTR );
      clientPort = conn < 0 ? 0 : ntohs( addr.sin_port );
      return conn;
    }

    int fd   = -1;
    int port = 0;
};

const char *StatusName( Socket::SocketStatus status )
{
  switch( status )
  {
    case Socket::Disconnected: return "disconnected";
    case Socket::Connected:    return "connected";
    case Socket::Connecting:   return "connecting";
  }
  return "unknown";
}

// socket-transfer [packets]: the peer sends a 4-byte count of packets, then
// each packet as a 4-byte size and up to 50000 random bytes; the client reads
// them with Socket::ReadRaw. Then the client sends as many packets with
// Socket::WriteRaw, which the peer reads. Compare the number of bytes and the
// CRC32C checksum of each direction, and print the status of the socket
// before the connection, after it, and after the close.
int SocketTransfer( const std::vector<std::string> &args )
{
  if( args.size() > 1 ) Usage( "socket-transfer [packets]" );
  const uint32_t packets = args.empty() ? 100 : ToNumber( args[0] );

  // a write of the peer to a closed socket must fail, not stop the process
  std::signal( SIGPIPE, SIG_IGN );

  const auto seed = std::random_device{}();
  Listener listener;
  Transfer peerSent, peerReceived;
  bool peerOK = false;

  std::thread peer( [&]
  {
    int clientPort;
    int fd = listener.Accept( clientPort );
    if( fd < 0 ) return;
    std::mt19937 rng( seed );
    std::uniform_int_distribution<uint32_t> size( 0, MaxPacket );
    std::vector<char> buffer( MaxPacket );
    uint32_t n = htonl( packets ), count = 0;
    bool ok = PeerWrite( fd, reinterpret_cast<char*>( &n ), 4, rng );
    for( uint32_t i = 0; ok && i < packets; ++i )
    {
      uint32_t len = size( rng ), nlen = htonl( len );
      RandomBytes( rng, buffer.data(), len );
      ok = PeerWrite( fd, reinterpret_cast<char*>( &nlen ), 4, rng ) &&
           PeerWrite( fd, buffer.data(), len, rng );
      if( ok ) peerSent.Add( buffer.data(), len );
    }
    ok = ok && PeerRead( fd, reinterpret_cast<char*>( &count ), 4 );
    count = ntohl( count );
    for( uint32_t i = 0; ok && i < count; ++i )
    {
      uint32_t len;
      ok = PeerRead( fd, reinterpret_cast<char*>( &len ), 4 ) &&
           ( len = ntohl( len ) ) <= MaxPacket &&
           PeerRead( fd, buffer.data(), len );
      if( ok ) peerReceived.Add( buffer.data(), len );
    }
    peerOK = ok;
    ::close( fd );
  } );

  // On an error, a connection wakes the peer if it waits in accept, and the
  // close of the socket of the client below ends its reads and writes
  struct PeerJoin
  {
    std::thread &t;
    int          port;
    ~PeerJoin()
    {
      if( !t.joinable() ) return;
      Socket wake;
      if( wake.Initialize( AF_INET ).IsOK() ) wake.Connect( "127.0.0.1", port );
      wake.Close();
      t.join();
    }
  } peerJoin{ peer, listener.port };

  Socket socket;
  std::string states = StatusName( socket.GetStatus() );
  Check( socket.Initialize( AF_INET ), "socket" );
  Check( socket.Connect( "127.0.0.1", listener.port ), "connect" );
  states += std::string( " " ) + StatusName( socket.GetStatus() );

  std::vector<char> buffer( MaxPacket );
  Transfer received, sent;
  uint32_t bytes = 0, count = 0;

  {
    Check( socket.ReadRaw( &count, 4, 60, bytes ), "read the count" );
    count = ntohl( count );
    for( uint32_t i = 0; i < count; ++i )
    {
      uint32_t len;
      Check( socket.ReadRaw( &len, 4, 60, bytes ), "read a size" );
      len = ntohl( len );
      if( len > MaxPacket ) throw Failure{ ExitError, "a packet is too large" };
      Check( socket.ReadRaw( buffer.data(), len, 60, bytes ), "read a packet" );
      if( bytes != len ) throw Failure{ ExitError, "a short read of a packet" };
      received.Add( buffer.data(), len );
    }
  }

  {
    std::mt19937 rng( seed + 1 );
    std::uniform_int_distribution<uint32_t> size( 0, MaxPacket );
    uint32_t n = htonl( packets );
    Check( socket.WriteRaw( &n, 4, 60, bytes ), "write the count" );
    for( uint32_t i = 0; i < packets; ++i )
    {
      uint32_t len = size( rng ), nlen = htonl( len );
      RandomBytes( rng, buffer.data(), len );
      Check( socket.WriteRaw( &nlen, 4, 60, bytes ), "write a size" );
      Check( socket.WriteRaw( buffer.data(), len, 60, bytes ), "write a packet" );
      if( bytes != len ) throw Failure{ ExitError, "a short write of a packet" };
      sent.Add( buffer.data(), len );
    }
  }

  // the peer reads all packets before it closes its end
  char eof;
  XRootDStatus st = socket.ReadRaw( &eof, 1, 60, bytes );
  socket.Close();
  states += std::string( " " ) + StatusName( socket.GetStatus() );
  peer.join();

  if( st.IsOK() || !peerOK )
    throw Failure{ ExitError, "the peer did not complete the transfer (seed " + std::to_string( seed ) + ")" };
  if( !( received == peerSent ) || !( sent == peerReceived ) )
    throw Failure{ ExitError, "the data differs (seed " + std::to_string( seed ) + ")" };

  std::cout << "packets=" << count << " received=" << received.bytes
            << " sent=" << sent.bytes << " checksums match\n"
            << "status: " << states << '\n';
  return 0;
}

// Read the handshake responses of the sockets on read events of the poller
class HandShakeReader : public SocketHandler
{
  public:
    // The poller calls this for each new socket under its lock, while it can
    // already give the events of the sockets before. Event() calls the poller
    // under pMutex, thus this must not take pMutex.
    void Initialize( Poller *poller ) override { pPoller = poller; }

    void Event( uint8_t type, Socket *socket ) override
    {
      std::lock_guard<std::mutex> lock( pMutex );
      std::string &data = pData[socket];
      if( pFinished[socket] ) return;

      // a server which closes the connection early gives an end of file,
      // which stays readable, thus the socket is done without its response
      bool eof = false;
      if( type & ReadyToRead )
      {
        char buffer[HandShakeResponseSize];
        ssize_t n = -1;
        while( data.size() < HandShakeResponseSize &&
               ( n = ::read( socket->GetFD(), buffer,
                             HandShakeResponseSize - data.size() ) ) > 0 )
          data.append( buffer, n );
        eof = ( n == 0 );
      }

      if( data.size() == HandShakeResponseSize || eof || ( type & ReadTimeOut ) )
      {
        pFinished[socket] = true;
        pPoller.load()->EnableReadNotification( socket, false );
        ++pDone;
        pDoneCV.notify_all();
      }
    }

    // Wait until each socket has its response or a timeout
    void Wait( size_t count )
    {
      std::unique_lock<std::mutex> lock( pMutex );
      pDoneCV.wait( lock, [&] { return pDone >= count; } );
    }

    std::map<Socket*, std::string> pData;

  private:
    std::map<Socket*, bool>  pFinished;
    std::atomic<Poller*>     pPoller{ nullptr };
    std::mutex               pMutex;
    std::condition_variable  pDoneCV;
    size_t                   pDone = 0;
};

// poller <host> <port> <sockets>: send the handshake on each socket, read the
// responses on read events of the built-in poller, and print each response
int PollerHandShake( const std::vector<std::string> &args )
{
  if( args.size() != 3 ) Usage( "poller <host> <port> <sockets>" );

  PollerBuiltIn poller;
  HandShakeReader reader;
  std::vector<Socket> sockets( ToNumber( args[2] ) );

  // Stop the thread of the poller before the reader and the sockets go, also
  // on an error. Stop and Finalize do nothing the second time.
  struct PollerStop
  {
    PollerBuiltIn &poller;
    ~PollerStop() { poller.Stop(); poller.Finalize(); }
  } pollerStop{ poller };

  if( !poller.Initialize() || !poller.Start() )
    throw Failure{ ExitError, "cannot start the poller" };

  for( auto &socket : sockets )
  {
    Connect( socket, args[0], args[1] );

    if( !poller.AddSocket( &socket, &reader ) ||
        !poller.EnableReadNotification( &socket, true, 10 ) ||
        !poller.IsRegistered( &socket ) )
      throw Failure{ ExitError, "cannot register a socket" };

    ClientInitHandShake hs = HandShake();
    uint32_t bytes = 0;
    Check( socket.WriteRaw( &hs, sizeof( hs ), 10, bytes ), "write handshake" );
  }

  reader.Wait( sockets.size() );

  for( auto &socket : sockets )
    if( !poller.RemoveSocket( &socket ) || poller.IsRegistered( &socket ) )
      throw Failure{ ExitError, "cannot remove a socket" };

  poller.Stop();
  poller.Finalize();

  for( auto &socket : sockets )
  {
    const std::string &response = reader.pData[&socket];
    if( response.size() != HandShakeResponseSize )
      throw Failure{ ExitError, "no complete response on " + socket.GetSockName() };
    PrintHandShake( response.data() );
    socket.Close();
  }

  return 0;
}

// Read all data of the peer on the read events of the poller, until the peer
// closes its end, and count the events of each socket
class DataReader : public SocketHandler
{
  public:
    struct State
    {
      Transfer received;
      size_t   events = 0;
      bool     done   = false;
      bool     ok     = false;
    };

    void Initialize( Poller *poller ) override { pPoller = poller; }

    void Event( uint8_t type, Socket *socket ) override
    {
      std::lock_guard<std::mutex> lock( pMutex );
      State &state = pState[socket];
      if( state.done ) return;
      ++state.events;

      if( type & ReadyToRead )
      {
        ssize_t n;
        while( ( n = ::read( socket->GetFD(), pBuffer.data(), pBuffer.size() ) ) > 0 ||
               ( n < 0 && errno == EINTR ) )
          if( n > 0 ) state.received.Add( pBuffer.data(), n );

        if( n == 0 )
          Finish( socket, state, true );
        else if( errno != EAGAIN && errno != EWOULDBLOCK )
          Finish( socket, state, false );
      }

      if( !state.done && ( type & ReadTimeOut ) )
        Finish( socket, state, false );
    }

    // Wait until each socket has all its data, an error or a timeout
    void Wait( size_t count )
    {
      std::unique_lock<std::mutex> lock( pMutex );
      pDoneCV.wait( lock, [&] { return pDone >= count; } );
    }

    State Get( Socket *socket )
    {
      std::lock_guard<std::mutex> lock( pMutex );
      return pState[socket];
    }

  private:
    void Finish( Socket *socket, State &state, bool ok )
    {
      state.done = true;
      state.ok   = ok;
      pPoller->EnableReadNotification( socket, false );
      ++pDone;
      pDoneCV.notify_all();
    }

    Poller                   *pPoller = nullptr;
    std::mutex                pMutex;
    std::condition_variable   pDoneCV;
    size_t                    pDone = 0;
    std::map<Socket*, State>  pState;
    std::vector<char>         pBuffer = std::vector<char>( MaxPacket );
};

// poller-transfer <sockets>: on each socket, the peer sends 50 to 100 packets
// of up to 50000 random bytes, with a pause after each packet, then closes the
// connection. The client reads the data on the read events of the built-in
// poller. Compare the number of bytes and the CRC32C checksum of each socket,
// and print the number of sockets, of bytes and of read events.
int PollerTransfer( const std::vector<std::string> &args )
{
  if( args.size() != 1 ) Usage( "poller-transfer <sockets>" );
  const size_t count = ToNumber( args[0] );

  // a write of the peer to a closed socket must fail, not stop the process
  std::signal( SIGPIPE, SIG_IGN );

  const auto seed = std::random_device{}();
  Listener listener;
  std::mutex peerMutex;
  std::map<int, Transfer> peerSent;
  std::vector<std::thread> senders;
  std::atomic<bool> stop{ false };

  std::thread peer( [&]
  {
    for( size_t i = 0; i < count && !stop; ++i )
    {
      int clientPort;
      int fd = listener.Accept( clientPort );
      if( fd < 0 || stop ) { if( fd >= 0 ) ::close( fd ); return; }
      senders.emplace_back( [&, fd, clientPort, i]
      {
        std::mt19937 rng( seed + i );
        std::uniform_int_distribution<uint32_t> size( 0, MaxPacket );
        std::vector<char> buffer( MaxPacket );
        Transfer sent;
        const uint32_t packets = 50 + rng() % 51;
        bool ok = true;
        for( uint32_t p = 0; ok && p < packets; ++p )
        {
          uint32_t len = size( rng );
          RandomBytes( rng, buffer.data(), len );
          ok = PeerWrite( fd, buffer.data(), len, rng );
          if( ok ) sent.Add( buffer.data(), len );
          std::this_thread::sleep_for( std::chrono::milliseconds( 1 ) );
        }
        ::close( fd );
        std::lock_guard<std::mutex> lock( peerMutex );
        peerSent[clientPort] = sent;
      } );
    }
  } );

  // On an error, a connection wakes the peer if it waits in accept, and the
  // close of the sockets of the client below ends the writes of the senders
  struct PeerJoin
  {
    std::thread              &peer;
    std::vector<std::thread> &senders;
    std::atomic<bool>        &stop;
    int                       port;
    ~PeerJoin()
    {
      if( peer.joinable() )
      {
        stop = true;
        Socket wake;
        if( wake.Initialize( AF_INET ).IsOK() ) wake.Connect( "127.0.0.1", port );
        wake.Close();
        peer.join();
      }
      for( auto &sender : senders )
        if( sender.joinable() ) sender.join();
    }
  } peerJoin{ peer, senders, stop, listener.port };

  PollerBuiltIn poller;
  DataReader reader;
  std::vector<Socket> sockets( count );

  // Stop the thread of the poller before the reader and the sockets go, also
  // on an error. Stop and Finalize do nothing the second time.
  struct PollerStop
  {
    PollerBuiltIn &poller;
    ~PollerStop() { poller.Stop(); poller.Finalize(); }
  } pollerStop{ poller };

  if( !poller.Initialize() || !poller.Start() )
    throw Failure{ ExitError, "cannot start the poller" };

  for( auto &socket : sockets )
  {
    Check( socket.Initialize( AF_INET ), "socket" );
    Check( socket.Connect( "127.0.0.1", listener.port ), "connect" );

    if( !poller.AddSocket( &socket, &reader ) ||
        !poller.EnableReadNotification( &socket, true, 60 ) ||
        !poller.IsRegistered( &socket ) )
      throw Failure{ ExitError, "cannot register a socket" };
  }

  reader.Wait( sockets.size() );

  for( auto &socket : sockets )
    if( !poller.RemoveSocket( &socket ) || poller.IsRegistered( &socket ) )
      throw Failure{ ExitError, "cannot remove a socket" };

  poller.Stop();
  poller.Finalize();
  peer.join();
  for( auto &sender : senders ) sender.join();

  uint64_t bytes = 0;
  size_t events = 0;
  for( auto &socket : sockets )
  {
    DataReader::State state = reader.Get( &socket );
    const int port = LocalPort( socket.GetFD() );
    if( !state.ok )
      throw Failure{ ExitError, "no end of the data on " + socket.GetSockName() };
    if( !( state.received == peerSent[port] ) )
      throw Failure{ ExitError, "the data differs on " + socket.GetSockName() +
                                " (seed " + std::to_string( seed ) + ")" };
    bytes  += state.received.bytes;
    events += state.events;
    socket.Close();
  }

  std::cout << "sockets=" << sockets.size() << " bytes=" << bytes
            << " events=" << events << " checksums match\n";
  return 0;
}

//------------------------------------------------------------------------------
// Exit
//------------------------------------------------------------------------------

// close-at-exit <url> [late|pipeline]: open the file, and close it in an exit
// handler of the program. The program registers the handler before its first
// request, or after it with "late". With "pipeline", the handler registered
// before the first request closes the file with a pipeline. Prints "closed"
// after the close.
int CloseAtExit( const std::vector<std::string> &args )
{
  if( args.empty() || args.size() > 2 ||
      ( args.size() == 2 && args[1] != "late" && args[1] != "pipeline" ) )
    Usage( "close-at-exit <url> [late|pipeline]" );

  // Make the file before the registration of the handler: the destructor of
  // the file then runs after the handler
  static File file;

  auto close = []
  {
    XRootDStatus st = file.Close();
    if( !st.IsOK() )
    {
      std::cerr << "close: " << st.ToStr() << std::endl;
      _exit( ExitError );
    }
    std::cout << "closed" << std::endl;
  };

  auto closePipeline = []
  {
    XRootDStatus st = WaitFor( Close( file ) );
    if( !st.IsOK() )
    {
      std::cerr << "close: " << st.ToStr() << std::endl;
      _exit( ExitError );
    }
    std::cout << "closed" << std::endl;
  };

  bool late     = args.size() == 2 && args[1] == "late";
  bool pipeline = args.size() == 2 && args[1] == "pipeline";

  if( !late ) atexit( pipeline ? +closePipeline : +close );
  Check( file.Open( args[0], OpenFlags::Read ), "open" );
  if( late ) atexit( close );
  return 0;
}

// unclosed <url> <how> [pid]: open the file for write with POSC (persist on
// successful close), write "data", and end the program without a close of
// the file. <how> is:
//   return - the File is a variable of this function
//   static - the File has static storage, and exists before the first request
//   leak   - the program never deletes the File
//   exit   - this function calls exit(), thus the File is not destroyed
//   stop   - as static, but first send SIGSTOP to the process <pid>
//   fork   - fork, and the child calls exit(); then the parent writes "data"
//            again, and closes the file
//   child  - as fork, but first the child opens <url>-child as above, writes
//            "data", and calls exit() without a close
//   exec   - as fork, but the child runs the program "true"
int Unclosed( const std::vector<std::string> &args )
{
  const std::string how = args.size() >= 2 ? args[1] : "";
  if( !( ( args.size() == 2 &&
           ( how == "return" || how == "static" || how == "leak" ||
             how == "exit" || how == "fork" || how == "child" ||
             how == "exec" ) ) ||
         ( args.size() == 3 && how == "stop" ) ) )
    Usage( "unclosed <url> return|static|leak|exit|fork|child|exec, "
           "or unclosed <url> stop <pid>" );

  // Make the static file before the first request: its destructor then runs
  // after the exit handler of the client
  static File staticFile;
  File        localFile;
  File       &file = ( how == "static" || how == "stop" ) ? staticFile :
                     how == "leak" ? *new File : localFile;

  auto openAndWrite = []( File &f, const std::string &url )
  {
    Check( f.Open( url, OpenFlags::Delete | OpenFlags::Write | OpenFlags::POSC,
                   Access::UR | Access::UW ), "open" );
    Check( f.Write( 0, 4, "data" ), "write" );
  };
  openAndWrite( file, args[0] );

  if( how == "exit" )
    exit( 0 );

  if( how == "stop" && kill( static_cast<pid_t>( ToNumber( args[2] ) ), SIGSTOP ) != 0 )
    throw Failure{ ExitError, "cannot stop process " + args[2] };

  if( how == "fork" || how == "child" || how == "exec" )
  {
    pid_t pid = fork();
    if( pid < 0 ) throw Failure{ ExitError, "fork failed" };
    if( pid == 0 )
    {
      if( how == "exec" )
      {
        execlp( "true", "true", static_cast<char*>( nullptr ) );
        _exit( ExitError );
      }
      if( how == "child" )
      {
        try
        {
          openAndWrite( *new File, args[0] + "-child" );
        }
        catch( const Failure &failure )
        {
          std::cerr << failure.message << std::endl;
          _exit( failure.code );
        }
      }
      exit( 0 );
    }
    int status = 0;
    if( waitpid( pid, &status, 0 ) != pid || !WIFEXITED( status ) ||
        WEXITSTATUS( status ) != 0 )
      throw Failure{ ExitError, "the child failed" };
    Check( file.Write( 4, 4, "data" ), "write" );
    Check( file.Close(), "close" );
  }
  return 0;
}

const std::map<std::string, std::function<int( const std::vector<std::string>& )>> Commands =
{
  { "read",       Read            },
  { "pgread",     PgRead          },
  { "readv",      ReadV           },
  { "open",       Open            },
  { "stat",       Stat            },
  { "visa",       Visa            },
  { "write",      Write           },
  { "pgwrite",    PgWrite         },
  { "writev",     WriteV          },
  { "vwrite",     VectorWrite     },
  { "truncate",   Truncate        },
  { "checkpoint", Checkpoint      },
  { "xattr",      FileXAttr       },
  { "clone",      Clone           },
  { "dup",        Dup             },
  { "ping",       Ping            },
  { "protocol",   Protocol        },
  { "sendinfo",   SendInfo        },
  { "dirlist",    DirList         },
  { "threads",    Threads         },
  { "fork",       Fork            },
  { "open-users", OpenUsers       },
  { "close-at-exit", CloseAtExit  },
  { "unclosed",   Unclosed        },
  { "socket",     SocketHandShake },
  { "poller",     PollerHandShake },
  { "socket-transfer", SocketTransfer },
  { "poller-transfer", PollerTransfer },
};

} // namespace

int main( int argc, char **argv )
{
  if( argc < 2 || !Commands.count( argv[1] ) )
  {
    std::cerr << "usage: xrdcl-api <command> <args...>, with the commands:";
    for( auto &c : Commands ) std::cerr << ' ' << c.first;
    std::cerr << '\n';
    return ExitUsage;
  }

  try
  {
    return Commands.at( argv[1] )( std::vector<std::string>( argv + 2, argv + argc ) );
  }
  catch( const Failure &f )
  {
    std::cout.flush();
    std::cerr << "xrdcl-api " << argv[1] << ": " << f.message << '\n';
    return f.code;
  }
}
