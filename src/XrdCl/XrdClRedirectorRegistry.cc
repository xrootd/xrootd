/*
 * XrdClRedirectorRegister.cc
 *
 *  Created on: May 23, 2016
 *      Author: simonm
 */

#include "XrdClRedirectorRegistry.hh"
#include "XrdCl/XrdClMetalinkRedirector.hh"
#include "XrdCl/XrdClPostMasterInterfaces.hh"
#include "XrdCl/XrdClDefaultEnv.hh"
#include "XrdCl/XrdClRestricted.hh"
#include "XrdCl/XrdClConstants.hh"
#include "XrdCl/XrdClLog.hh"

#include <arpa/inet.h>

#include <atomic>

namespace
{
  //----------------------------------------------------------------------------
  // The registry. The first metalink open uses it, which can be after the
  // start of the client threads. A static object made then would be destroyed
  // before the exit handler stops the threads, which still use it, for
  // example for a kXR_wait response. Thus, DefaultEnv owns the registry, and
  // deletes it in Finalize(), after the stop. The destructor of a File after
  // Finalize() does not use it (see ~FileStateHandler()).
  //----------------------------------------------------------------------------
  std::atomic<XrdCl::RedirectorRegistry*> sRegistry{ nullptr };
}

namespace XrdCl
{

void RedirectJob::Run( void* )
{
  // this makes sure the handler takes ownership of the new message
  if( pHandler->Examine( msg ) != MsgHandler::Action::Ignore )
    pHandler->Process();
  delete this;
}


RedirectorRegistry& RedirectorRegistry::Instance()
{
  return *sRegistry.load( std::memory_order_acquire );
}

void RedirectorRegistry::Create()
{
  sRegistry.store( new RedirectorRegistry(), std::memory_order_release );
}

void RedirectorRegistry::Destroy()
{
  delete sRegistry.exchange( nullptr );
}

RedirectorRegistry::~RedirectorRegistry()
{
  RedirectorMap::iterator itr;
  for( itr = pRegistry.begin(); itr != pRegistry.end(); ++itr )
    delete itr->second.first;
}

XRootDStatus RedirectorRegistry::RegisterImpl( const URL &u, ResponseHandler *handler )
{
  URL url = ConvertLocalfile( u );

  // we can only create a virtual redirector if
  // a path to a metadata file has been provided
  if( url.GetPath().empty() ) return XRootDStatus( stError, errNotSupported );

  // regarding file protocol we only support localhost
  if( url.GetProtocol() == "file" && url.GetHostName() != "localhost" )
    return XRootDStatus( stError, errNotSupported );

  XrdSysMutexHelper scopedLock( pMutex );
  // get the key and check if it is already in the registry
  const std::string key = url.GetLocation();
  RedirectorMap::iterator itr = pRegistry.find( key );
  if( itr != pRegistry.end() )
  {
    // increment user counter
    ++itr->second.second;
    if( handler ) handler->HandleResponseWithHosts( new XRootDStatus(), 0, 0 );
    return XRootDStatus( stOK, suAlreadyDone );
  }
  // If it is a Metalink create a MetalinkRedirector
  if( url.IsMetalink() )
  {
    MetalinkRedirector *redirector = new MetalinkRedirector( key );
    XRootDStatus st = redirector->Load( handler );
    if( !st.IsOK() )
      delete redirector;
    else
      pRegistry[key] = std::pair<VirtualRedirector*, size_t>( redirector, 1 );
    return st;
  }
  else
    // so far we only support Metalink metadata format
    return XRootDStatus( stError, errNotSupported );
}

URL RedirectorRegistry::ConvertLocalfile( const URL &url )
{
  int localml = DefaultLocalMetalinkFile;
  DefaultEnv::GetEnv()->GetInt( "LocalMetalinkFile", localml );

  if( localml && !Restricted::IsOn() &&
      url.GetProtocol() == "root" && url.GetHostName() == "localfile" )
  {
    Log *log = DefaultEnv::GetLog();
    log->Warning( PostMasterMsg,
                  "Please note that the 'root://localfile//path/filename.meta4' "
                  "semantic is now deprecated, use 'file://localhost/path/filename.meta4'"
                  "instead!" );

    URL copy( url );
    copy.SetHostName( "localhost" );
    copy.SetProtocol( "file" );
    return copy;
  }

  return url;
}

XRootDStatus RedirectorRegistry::Register( const URL &url )
{
  return RegisterImpl( url, 0 );
}

XRootDStatus RedirectorRegistry::RegisterAndWait( const URL &url )
{
  SyncResponseHandler handler;
  Status st = RegisterImpl( url, &handler );
  if( !st.IsOK() ) return st;
  return MessageUtils::WaitForStatus( &handler );
}

VirtualRedirector* RedirectorRegistry::Get( const URL &u ) const
{
  URL url = ConvertLocalfile( u );

  XrdSysMutexHelper scopedLock( pMutex );
  // get the key and return the value if it is in the registry
  // offset 24 is where the path has been stored
  const std::string key = url.GetLocation();
  RedirectorMap::const_iterator itr = pRegistry.find( key );
  if( itr != pRegistry.end() )
    return itr->second.first;
  // otherwise return null
  return 0;
}

//----------------------------------------------------------------------------
// Release the virtual redirector associated with the given URL
//----------------------------------------------------------------------------
void RedirectorRegistry::Release( const URL &u )
{
  URL url = ConvertLocalfile( u );

  XrdSysMutexHelper scopedLock( pMutex );
  // get the key and return the value if it is in the registry
  // offset 24 is where the path has been stored
  const std::string key = url.GetLocation();
  RedirectorMap::iterator itr = pRegistry.find( key );
  if( itr == pRegistry.end() ) return;
  // decrement user counter
  --itr->second.second;
  // if nobody is using it delete the object
  // and remove it from the registry
  if( !itr->second.second )
  {
    delete itr->second.first;
    pRegistry.erase( itr );
  }
}

} /* namespace XrdCl */
