//------------------------------------------------------------------------------
// Copyright (c) 2026 by European Organization for Nuclear Research (CERN)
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

#include "XrdCl/XrdClRestricted.hh"
#include "XrdCl/XrdClDefaultEnv.hh"
#include "XrdCl/XrdClURL.hh"
#include "XrdNet/XrdNetAddr.hh"

#include <netinet/in.h>
#include <strings.h>
#include <sys/socket.h>

namespace XrdCl::Restricted
{
  //----------------------------------------------------------------------------
  // Read the mode from the environment at each call, because xrdcp can set
  // it after the initialization of the environment
  //----------------------------------------------------------------------------
  bool IsOn()
  {
    int value = 0;
    DefaultEnv::GetEnv()->GetInt( "RestrictedMode", value );
    return value != 0;
  }

  //----------------------------------------------------------------------------
  // Allow only the xroot protocols. The other protocols need a plug-in, or
  // they are local, for example file and stdio. "root://localfile" is the old
  // name of a local metalink file, so refuse it also when the client does not
  // convert it.
  //----------------------------------------------------------------------------
  bool IsRedirectAllowed( const URL &url )
  {
    const std::string &protocol = url.GetProtocol();
    if( protocol != "root" && protocol != "xroot" &&
        protocol != "roots" && protocol != "xroots" )
      return false;
    return strcasecmp( url.GetHostName().c_str(), "localfile" ) != 0;
  }

  //----------------------------------------------------------------------------
  // Refuse the local addresses unless the environment allows them
  //----------------------------------------------------------------------------
  bool RefusesLocal()
  {
    if( !IsOn() ) return false;
    int allow = 0;
    DefaultEnv::GetEnv()->GetInt( "RestrictedAllowLocal", allow );
    return allow == 0;
  }

  //----------------------------------------------------------------------------
  // XrdNetAddrInfo::isLocal() gives the same addresses
  //----------------------------------------------------------------------------
  bool IsLocalAddress( const XrdNetAddr &addr )
  {
    // isLocal() is not const. The copy constructor sets all the members,
    // unlike the constructor from a pointer.
    XrdNetAddr copy( addr );
    return copy.isLocal();
  }
}
