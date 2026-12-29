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


#include <cerrno>
#include <sys/socket.h>
#include "XrdHttpTpcPMarkManager.hh"
#include "XrdHttpTpc/XrdHttpTpcTPC.hh"

namespace XrdHttpTpc
{
PMarkManager::SocketInfo::SocketInfo(int fd, const struct sockaddr * sockP) {
  netAddr.Set(sockP,fd);
  client.addrInfo = static_cast<XrdNetAddrInfo*>(&netAddr);
}

PMarkManager::PMarkManager(XrdNetPMark *pmark, const XrdSecEntity &user, int sciTag, const std::string &resource, TPC::TpcType tpcType)
  : mPmark(pmark), mUser(user), mSciTag(sciTag), mResource(resource), mTransferWillStart(false), mTpcType(tpcType) {}

void PMarkManager::addFd(int fd, const struct sockaddr * sockP) {
  if(isEnabled() && mTransferWillStart) {
    // The transfer will start and the flow marking has been configured, this socket must be registered for future flow marking
    mPendingSockets.try_emplace(fd, fd, sockP);
  }
}

bool PMarkManager::isEnabled() const {
  return mPmark && (mSciTag >= 0);
}

void PMarkManager::startTransfer() {
  mTransferWillStart = true;
}

void PMarkManager::beginPMarks() {
  if(mPendingSockets.empty()) {
    return;
  }

  // One has to consider that this server is the client side of a normal HTTP PUT/GET. But unlike normal HTTP PUT and GET requests where clients
  // do not emit a firefly, this server WILL emit a firefly.
  //
  // For PULL: it is expected that I send a GET request to the remote server
  // however, it is myself who will emit the firefly, then I should consider that the GET is actually a PUT
  // that I do on behalf of the remote server... Hence why if the tpc transfer type is Pull, the pmark.appname
  // will be equal to http-put
  //
  // For PUSH: it is expected that I send a PUT request to the remote server.
  // however, it is myself who will emit the firefly, then I should consider that the PUT is actually a GET
  // that I do on behalf of the remote server... Hence why if the tpc transfer is Push, the pmark.appname will be equal to http-get.
  const std::string cgi = "scitag.flow=" + std::to_string(mSciTag) + "&pmark.appname="
                        + (mTpcType == TPC::TpcType::Pull ? "http-put" : "http-get");

  // Try each connected socket once and on its own. Begin() decides with the peer and the
  // configuration, which can differ between sockets, but not between two calls
  // for the same one.
  for(auto it = mPendingSockets.begin(); it != mPendingSockets.end();) {
    auto & [fd, sockInfo] = *it;
    // libcurl connects the socket and may still be busy with that
    struct sockaddr_storage peer;
    socklen_t peerLen = sizeof(peer);
    if(getpeername(fd, reinterpret_cast<struct sockaddr *>(&peer), &peerLen) && errno == ENOTCONN) {
      ++it;
      continue;
    }
    // The peer is the remote server, but the mark can depend on who asked for the copy
    sockInfo.client.name = mUser.name;
    sockInfo.client.vorg = mUser.vorg;
    sockInfo.client.role = mUser.role;
    sockInfo.client.tident = mUser.tident;
    std::unique_ptr<XrdNetPMark::Handle> handle(mPmark->Begin(sockInfo.client, mResource.c_str(), cgi.c_str(), "http-tpc"));
    if(handle) {
      mPmarkHandles[fd] = std::move(handle);
    }
    it = mPendingSockets.erase(it);
  }
}

void PMarkManager::endPmark(int fd) {
  // A new socket can get the same descriptor, so forget this one also if it was not marked yet
  mPendingSockets.erase(fd);
  // The deletion of the handle emits the last firefly
  mPmarkHandles.erase(fd);
}
} // namespace XrdHttpTpc
