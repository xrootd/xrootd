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

#ifndef __XRD_CL_RESTRICTED_HH__
#define __XRD_CL_RESTRICTED_HH__

//------------------------------------------------------------------------------
//! The restricted mode is for a client that a server runs for a remote user,
//! for example xrdcp for a third-party copy. The remote user controls the
//! source of the copy, and the source server controls the redirects. Thus,
//! the client must not do things that the local configuration does not need.
//!
//! The environment variable XRD_RESTRICTEDMODE=1 sets the mode. A shell
//! variable has priority over the client configuration files. In this mode:
//!
//! - the client loads no plug-ins and no monitoring library;
//! - the client uses only the built-in checksums;
//! - the client does not read a local metalink file (root://localfile);
//! - the client follows only redirects to remote xroot servers, also to the
//!   replicas of a metalink;
//! - the client does not connect to a local address, unless the variable
//!   XRD_RESTRICTEDALLOWLOCAL=1 allows it.
//------------------------------------------------------------------------------

class XrdNetAddr;

namespace XrdCl
{
  class URL;
}

namespace XrdCl::Restricted
{
  //----------------------------------------------------------------------------
  //! @return true if the restricted mode is set in the environment
  //----------------------------------------------------------------------------
  bool IsOn();

  //----------------------------------------------------------------------------
  //! Check the URL of a redirect in the restricted mode. The protocol must be
  //! root, xroot, roots or xroots, and the host must not be "localfile".
  //! Thus, a server cannot send the client to a local file.
  //!
  //! @return true if the client can follow the redirect
  //----------------------------------------------------------------------------
  bool IsRedirectAllowed( const URL &url );

  //----------------------------------------------------------------------------
  //! @return true if the restricted mode is on, and the environment does not
  //!         allow the local addresses
  //----------------------------------------------------------------------------
  bool RefusesLocal();

  //----------------------------------------------------------------------------
  //! A local address is a loopback or link-local address, an address that is
  //! not of the IP families, or an unspecified address (0.0.0.0/8 or ::),
  //! because a connection to it goes to the local host.
  //!
  //! @return true if the address is local
  //----------------------------------------------------------------------------
  bool IsLocalAddress( const XrdNetAddr &addr );
}

#endif // __XRD_CL_RESTRICTED_HH__
