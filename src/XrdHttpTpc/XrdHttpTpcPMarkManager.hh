//------------------------------------------------------------------------------
// This file is part of XrdHttpTpcTPC
//
// Copyright (c) 2023 by European Organization for Nuclear Research (CERN)
// Author: Cedric Caffy <ccaffy@cern.ch>
// File Date: Oct 2023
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
#ifndef XROOTD_PMARKMANAGER_HH
#define XROOTD_PMARKMANAGER_HH

#include "XrdNet/XrdNetPMark.hh"
#include "XrdSec/XrdSecEntity.hh"
#include "XrdNet/XrdNetAddrInfo.hh"
#include "XrdNet/XrdNetAddr.hh"

#include <map>
#include <memory>
#include <string>

namespace TPC {
  enum class TpcType;
}

/**
 * This class will manage flow marking handles for TPC transfers
 *
 * Each time a socket will be opened by curl (via the opensocket_callback), the manager
 * will register the socket. libcurl does the connection, so a marked transfer connects like any other.
 *
 * Once the transfer will start we will start the flow marking by creating XrdNetPMark::Handle
 * objects from the socket information previously registered.
 *
 * In the case of multi-stream HTTP TPC transfers, a flow marking handle will be created for each stream.
 */
namespace XrdHttpTpc
{
class PMarkManager {
public:

  /**
   * This class allows to create and keep a XrdSecEntity object
   * from the socket file descriptor and address
   * Everything is done on the constructor
   *
   * These infos will be used later on when we create new PMark handles
   */
  class SocketInfo {
  public:
    SocketInfo(int fd, const struct sockaddr * sockP);
    XrdNetAddr netAddr;
    XrdSecEntity client;
  };

  /**
   * @param pmark the flow marking, or nullptr if it is not configured
   * @param user the client that asked for the copy, must outlive this object
   * @param sciTag the value of the SciTag header, or -1 if there was none
   * @param resource the path of the local file
   * @param type tells if this server pulls or pushes the file
   */
  PMarkManager(XrdNetPMark *pmark, const XrdSecEntity &user, int sciTag, const std::string &resource, const TPC::TpcType type);

  /**
   * @return true if flow marking can happen i.e the flow marking is enabled in
   * the configuration and a scitag was provided by the user.
   */
  bool isEnabled() const;

  /**
   * Calling this function will indicate that the connections that will happen will be related to the
   * data transfer. The addFd(...) function will then register any socket that is created after this function
   * will be called.
   */
  void startTransfer();

  /**
   * Registers a socket which libcurl is about to connect. This does nothing before
   * startTransfer() was called: we only want to mark the traffic of the transfer, and
   * not for example the HEAD request before it.
   * @param fd the socket file descriptor
   * @param sockP the address of the peer
   */
  void addFd(int fd, const struct sockaddr * sockP);

  /**
   * Creates a flow marking handle for each registered socket that is connected by now.
   * A socket that cannot be marked, for example because its peer is not in the
   * configured domain, is skipped and does not affect the others.
   *
   * Call this each time after curl_multi_perform() has been called.
   */
  void beginPMarks();

  /**
   * This function deletes the PMark handle associated to the fd passed in parameter
   * Use this before closing the associated socket! Otherwise the information contained in the firefly
   * (e.g sent bytes or received bytes) will have values equal to 0.
   * @param fd the fd of the socket to be closed
   */
  void endPmark(int fd);

  virtual ~PMarkManager() = default;
private:
  // The sockets that wait for a flow marking handle, by their FD
  std::map<int, SocketInfo> mPendingSockets;
  // The map of socket FD and flow marking handles
  std::map<int,std::unique_ptr<XrdNetPMark::Handle>> mPmarkHandles;
  // The instance of the flow marking functionality
  XrdNetPMark * mPmark;
  // The client that asked for the copy
  const XrdSecEntity & mUser;
  // The value of the SciTag header, -1 if there was none
  int mSciTag;
  // The path of the local file
  std::string mResource;
  // Is true when startTransfer(...) has been called
  bool mTransferWillStart;
  // Is true if this transfer is a HTTP TPC PULL transfer, false otherwise
  // by default is true
  TPC::TpcType mTpcType;
};
} // namespace XrdHttpTpc

#endif //XROOTD_PMARKMANAGER_HH
