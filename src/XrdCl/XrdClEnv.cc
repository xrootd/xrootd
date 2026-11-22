//------------------------------------------------------------------------------
// Copyright (c) 2011-2012 by European Organization for Nuclear Research (CERN)
// Author: Lukasz Janyst <ljanyst@cern.ch>
//------------------------------------------------------------------------------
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
//------------------------------------------------------------------------------

#include <algorithm>
#include <cctype>
#include <cstdlib>

#include "XrdCl/XrdClEnv.hh"
#include "XrdCl/XrdClDefaultEnv.hh"
#include "XrdCl/XrdClLog.hh"
#include "XrdCl/XrdClConstants.hh"
#include "XrdCl/XrdClUtils.hh"

namespace
{
  //----------------------------------------------------------------------------
  // The value of a setting in the plug-in files. A file can name the setting
  // or its shell variable, for example XrdClS3Endpoint or XRDCLS3_ENDPOINT,
  // in any case. The first file with a non-empty value decides, whatever
  // name it uses: an empty value counts as no value, as in the shell. Inside
  // one file, the first name in byte order wins.
  //----------------------------------------------------------------------------
  std::string GetFileValue( const XrdCl::Env::PluginConfigs &configs,
                            const std::string               &key,
                            const std::string               &shellKey )
  {
    const std::string unifiedKey = XrdCl::Env::UnifyKey( key );
    const std::string unifiedShellKey =
      shellKey.empty() ? std::string() : XrdCl::Env::UnifyKey( shellKey );

    for( const auto &config : configs )
    {
      const std::string *name  = nullptr;
      const std::string *value = nullptr;
      for( const auto &entry : config )
      {
        if( entry.second.empty() )
          continue;
        const std::string unified = XrdCl::Env::UnifyKey( entry.first );
        if( unified != unifiedKey &&
            ( unifiedShellKey.empty() || unified != unifiedShellKey ) )
          continue;
        if( !value )
        {
          name  = &entry.first;
          value = &entry.second;
        }
        else if( entry.second != *value )
        {
          // Give only the names: a value can be a secret, such as a token
          XrdCl::DefaultEnv::GetLog()->Warning( XrdCl::UtilityMsg,
            "Env: A plug-in file gives %s as %s and as %s with another value, "
            "using %s", key.c_str(), name->c_str(), entry.first.c_str(),
            name->c_str() );
        }
      }
      if( value )
        return *value;
    }
    return "";
  }
}

namespace XrdCl
{
  //----------------------------------------------------------------------------
  // Normalize a configuration key
  //----------------------------------------------------------------------------
  std::string Env::UnifyKey( std::string key )
  {
    // tolower of a negative char other than EOF is undefined, and char is
    // signed on some platforms
    std::transform( key.begin(), key.end(), key.begin(),
                    []( unsigned char c ) { return std::tolower( c ); } );

    static const char prefix[] = "xrd_";
    if( key.compare( 0, sizeof( prefix ) - 1, prefix ) == 0 )
      key = key.substr( sizeof( prefix ) - 1 );

    return key;
  }

  //----------------------------------------------------------------------------
  // The value of a setting for the log
  //----------------------------------------------------------------------------
  std::string Env::LogValue( const std::string &key, const std::string &value )
  {
    // The unified names of the settings and of their shell variables
    static const char *secrets[] = { "bearertoken", "bearer_token",
                                     "httpheaders" };
    const std::string unified = UnifyKey( key );
    for( const char *secret : secrets )
      if( unified == secret )
        return "REDACTED";
    return value;
  }

  //----------------------------------------------------------------------------
  // Look up a value in a plug-in configuration map
  //----------------------------------------------------------------------------
  std::string Env::GetPluginConfigValue(
      const std::map<std::string, std::string> &pluginConfig,
      const std::string                         &key )
  {
    const auto unified = UnifyKey( key );
    for( const auto &entry : pluginConfig )
    {
      if( UnifyKey( entry.first ) == unified )
        return entry.second;
    }
    return "";
  }

  //----------------------------------------------------------------------------
  // Resolve a string setting
  //----------------------------------------------------------------------------
  bool Env::ResolveString( const std::string   &key,
                           const std::string   &shellKey,
                           const PluginConfigs *pluginConfigs,
                           std::string         &value,
                           const std::string   &defaultValue )
  {
    // The shell variable takes precedence, as for the settings of XrdCl.
    // ImportString does not change the entry when the variable is not set.
    if( !shellKey.empty() && ImportString( key, shellKey ) &&
        GetString( key, value ) && !value.empty() )
      return true;

    // Then the plug-in files, which supersede a value set in the code
    if( pluginConfigs )
    {
      const std::string fileValue = GetFileValue( *pluginConfigs, key,
                                                  shellKey );
      if( !fileValue.empty() )
      {
        PutString( key, fileValue );
        value = fileValue;
        return true;
      }
    }

    // Then a value already stored in the environment, for example by
    // PutString
    if( GetString( key, value ) && !value.empty() )
      return true;

    // Store the default, as ResolveInt does, so that a later GetString
    // gives the value in use
    value = defaultValue;
    PutString( key, defaultValue );
    return false;
  }

  //----------------------------------------------------------------------------
  // Resolve an integer setting
  //----------------------------------------------------------------------------
  bool Env::ResolveInt( const std::string   &key,
                        const std::string   &shellKey,
                        const PluginConfigs *pluginConfigs,
                        int                 &value,
                        int                  defaultValue )
  {
    // The shell variable takes precedence, as for the settings of XrdCl.
    // ImportInt does not change the entry when the variable is not set.
    if( !shellKey.empty() && ImportInt( key, shellKey ) )
    {
      GetInt( key, value );
      return true;
    }

    // Then the plug-in files, which supersede a value set in the code

    if( pluginConfigs )
    {
      const auto strValue = GetFileValue( *pluginConfigs, key, shellKey );
      if( !strValue.empty() )
      {
        int intValue = 0;
        if( Utils::ToInt( strValue, intValue ) )
        {
          PutInt( key, intValue );
          value = intValue;
          return true;
        }

        Log *log = DefaultEnv::GetLog();
        log->Error( UtilityMsg,
                    "Env: Unable to set %s from the plug-in file: %s is not "
                    "an integer in the range of int", key.c_str(),
                    strValue.c_str() );
      }
    }

    // Then a value already stored in the environment, for example by PutInt
    if( GetInt( key, value ) )
      return true;

    // Or a string, as DefaultEnv stores the settings of the plug-ins in
    // client.conf
    std::string storedValue;
    if( GetString( key, storedValue ) && !storedValue.empty() )
    {
      int intValue = 0;
      if( Utils::ToInt( storedValue, intValue ) )
      {
        PutInt( key, intValue );
        value = intValue;
        return true;
      }

      Log *log = DefaultEnv::GetLog();
      log->Error( UtilityMsg,
                  "Env: Unable to set %s from the configuration: %s is not "
                  "an integer in the range of int", key.c_str(),
                  storedValue.c_str() );
    }

    value = defaultValue;
    PutInt( key, defaultValue );
    return false;
  }

  //----------------------------------------------------------------------------
  // Get string
  //----------------------------------------------------------------------------
  bool Env::GetString( const std::string &k, std::string &value )
  {
    std::string key = UnifyKey( k );
    XrdSysRWLockHelper scopedLock( pLock );
    StringMap::iterator it;
    it = pStringMap.find( key );
    if( it == pStringMap.end() )
    {
      Log *log = DefaultEnv::GetLog();
      log->Debug( UtilityMsg,
                  "Env: trying to get a non-existent string entry: %s",
                  key.c_str() );
      return false;
    }
    value = it->second.first;
    return true;
  }

  //----------------------------------------------------------------------------
  // Put string
  //----------------------------------------------------------------------------
  bool Env::PutString( const std::string &k, const std::string &value )
  {
    std::string key = UnifyKey( k );
    XrdSysRWLockHelper scopedLock( pLock, false );

    //--------------------------------------------------------------------------
    // Insert the string if it's not there yet
    //--------------------------------------------------------------------------
    StringMap::iterator it;
    it = pStringMap.find( key );
    if( it == pStringMap.end() )
    {
      pStringMap[key] = std::make_pair( value, false );
      return true;
    }

    //--------------------------------------------------------------------------
    // The entry exists and it has been imported from the shell
    //--------------------------------------------------------------------------
    Log *log = DefaultEnv::GetLog();
    if( it->second.second )
    {
      log->Debug( UtilityMsg,
                  "Env: trying to override a shell-imported string entry: %s",
                  key.c_str() );
      return false;
    }
    log->Debug( UtilityMsg,
                "Env: overriding entry: %s=\"%s\" with \"%s\"",
                key.c_str(), LogValue( key, it->second.first ).c_str(),
                LogValue( key, value ).c_str() );
    pStringMap[key] = std::make_pair( value, false );
    return true;
  }

  //----------------------------------------------------------------------------
  // Delete string
  //----------------------------------------------------------------------------
  bool Env::DelString( const std::string &k )
  {
    std::string key = UnifyKey( k );
    XrdSysRWLockHelper scopedLock( pLock, false ); // obtain write lock

    StringMap::iterator it;
    it = pStringMap.find( key );
    if( it == pStringMap.end() )
      return true;

    Log *log = DefaultEnv::GetLog();
    if( it->second.second )
    {
      log->Debug( UtilityMsg,
                  "Env: trying to delete a shell-imported string entry: %s",
                  key.c_str() );
      return false;
    }
    log->Debug( UtilityMsg, "Env: deleting string entry: %s", key.c_str() );
    pStringMap.erase( it );
    return true;
  }

  //----------------------------------------------------------------------------
  // Get int
  //----------------------------------------------------------------------------
  bool Env::GetInt( const std::string &k, int &value )
  {
    std::string key = UnifyKey( k );
    XrdSysRWLockHelper scopedLock( pLock );
    IntMap::iterator it;
    it = pIntMap.find( key );
    if( it == pIntMap.end() )
    {
      Log *log = DefaultEnv::GetLog();
      log->Debug( UtilityMsg,
                  "Env: trying to get a non-existent integer entry: %s",
                  key.c_str() );
      return false;
    }
    value = it->second.first;
    return true;
  }

  //----------------------------------------------------------------------------
  // Put int
  //----------------------------------------------------------------------------
  bool Env::PutInt( const std::string &k, int value )
  {
    std::string key = UnifyKey( k );
    XrdSysRWLockHelper scopedLock( pLock, false );

    //--------------------------------------------------------------------------
    // Insert the string if it's not there yet
    //--------------------------------------------------------------------------
    IntMap::iterator it;
    it = pIntMap.find( key );
    if( it == pIntMap.end() )
    {
      pIntMap[key] = std::make_pair( value, false );
      return true;
    }

    //--------------------------------------------------------------------------
    // The entry exists and it has been imported from the shell
    //--------------------------------------------------------------------------
    Log *log = DefaultEnv::GetLog();
    if( it->second.second )
    {
      log->Debug( UtilityMsg,
                  "Env: trying to override a shell-imported integer entry: %s",
                  key.c_str() );
      return false;
    }
    log->Debug( UtilityMsg,
                "Env: overriding entry: %s=%d with %d",
                key.c_str(), it->second.first, value );

    pIntMap[key] = std::make_pair( value, false );
    return true;
  }

  //----------------------------------------------------------------------------
  // Delete int
  //----------------------------------------------------------------------------
  bool Env::DelInt( const std::string &k )
  {
    std::string key = UnifyKey( k );
    XrdSysRWLockHelper scopedLock( pLock, false ); // obtain write lock

    IntMap::iterator it;
    it = pIntMap.find( key );
    if( it == pIntMap.end() )
      return true;

    Log *log = DefaultEnv::GetLog();
    if( it->second.second )
    {
      log->Debug( UtilityMsg,
                  "Env: trying to delete a shell-imported integer entry: %s",
                  key.c_str() );
      return false;
    }
    log->Debug( UtilityMsg, "Env: deleting integer entry: %s", key.c_str() );
    pIntMap.erase( it );
    return true;
  }

  //----------------------------------------------------------------------------
  // Get pointer
  //----------------------------------------------------------------------------
  bool Env::GetPtr( const std::string &k, void* &value )
  {
    std::string key = UnifyKey( k );
    XrdSysRWLockHelper scopedLock( pLock );
    PtrMap::iterator it;
    it = pPtrMap.find( key );
    if( it == pPtrMap.end() )
    {
      Log *log = DefaultEnv::GetLog();
      log->Debug( UtilityMsg,
                  "Env: trying to get a non-existent pointer entry: %s",
                  key.c_str() );
      return false;
    }
    value = it->second;
    return true;
  }

  //----------------------------------------------------------------------------
  // Put pointer
  //----------------------------------------------------------------------------
  bool Env::PutPtr( const std::string &k, void* value )
  {
    std::string key = UnifyKey( k );
    XrdSysRWLockHelper scopedLock( pLock, false );

    // Pointers cannot be imported from shell environment, we always set it.
    bool ret = pPtrMap.find(key) == pPtrMap.end();

    pPtrMap[key] = value;

    return ret;
  }

  //----------------------------------------------------------------------------
  // Import int
  //----------------------------------------------------------------------------
  bool Env::ImportInt( const std::string &k, const std::string &shellKey )
  {
    std::string key = UnifyKey( k );
    XrdSysRWLockHelper scopedLock( pLock, false );
    std::string strValue = GetEnv( shellKey );
    if( strValue == "" )
      return false;

    Log *log = DefaultEnv::GetLog();
    int value = 0;
    if( !Utils::ToInt( strValue, value ) )
    {
      log->Error( UtilityMsg,
                  "Env: Unable to import %s as %s: %s is not an integer in the "
                  "range of int",
                  shellKey.c_str(), key.c_str(), strValue.c_str() );
      return false;
    }

    log->Info( UtilityMsg, "Env: Importing from shell %s=%d as %s",
               shellKey.c_str(), value, key.c_str() );

    pIntMap[key] = std::make_pair( value, true );
    return true;
  }

  //----------------------------------------------------------------------------
  // Import string
  //----------------------------------------------------------------------------
  bool Env::ImportString( const std::string &k, const std::string &shellKey )
  {
    std::string key = UnifyKey( k );
    XrdSysRWLockHelper scopedLock( pLock, false );
    std::string value = GetEnv( shellKey );
    if( value == "" )
      return false;

    Log *log = DefaultEnv::GetLog();
    log->Info( UtilityMsg, "Env: Importing from shell %s=%s as %s",
               shellKey.c_str(), LogValue( key, value ).c_str(),
               key.c_str() );
    pStringMap[key] = std::make_pair( value, true );
    return true;
  }

  //------------------------------------------------------------------------
  // Get default integer value for the given key
  //------------------------------------------------------------------------
  bool Env::GetDefaultIntValue( const std::string &k, int &value )
  {
    std::string key = UnifyKey( k );
    auto itr = theDefaultInts.find( key );
    if( itr == theDefaultInts.end() ) return false;
    value = itr->second;
    return true;
  }

  //------------------------------------------------------------------------
  // Get default string value for the given key
  //------------------------------------------------------------------------
  bool Env::GetDefaultStringValue( const std::string &k, std::string &value )
  {
    std::string key = UnifyKey( k );
    auto itr = theDefaultStrs.find( key );
    if( itr == theDefaultStrs.end() ) return false;
    value = itr->second;
    return true;
  }

  //----------------------------------------------------------------------------
  // Get a string from the environment
  //----------------------------------------------------------------------------
  std::string Env::GetEnv( const std::string &key )
  {
    char *var = getenv( key.c_str() );
    if( !var )
      return "";
    return var;
  }
}
