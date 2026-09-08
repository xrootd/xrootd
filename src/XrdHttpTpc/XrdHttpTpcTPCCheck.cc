//------------------------------------------------------------------------------
// This file is part of XrdHttpTpcTPC
//
// Copyright (c) 2026 by European Organization for Nuclear Research (CERN)
// Author: Cedric Caffy <ccaffy@cern.ch>
// File Date: Sep 2026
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

#include "XrdHttpTpcTPCCheck.hh"

#include "XrdHttp/XrdHttpUtils.hh"
#include "XrdNet/XrdNetAddr.hh"
#include "XrdNet/XrdNetAddrInfo.hh"
#include "XrdNet/XrdNetIdentity.hh"
#include "XrdNet/XrdNetUtils.hh"
#include "XrdOuc/XrdOucUtils.hh"

#include <cctype>
#include <strings.h>
#include <vector>

// The addresses of a host, all on the given port, none when it does not resolve
static std::vector<XrdNetAddr> addrsOf(const std::string & host, int port,
                                       XrdNetUtils::AddrOpts opts) {
  std::vector<XrdNetAddr> addrs;
  XrdNetUtils::GetAddrs(host, addrs, nullptr, opts, port);
  return addrs;
}

bool XrdHttpTpcTPCCheck::isCopyOntoItself(const std::string & remoteURL,
                                          const std::string & requestPath,
                                          const std::string & requestHost,
                                          int requestSocket,
                                          const std::string & dfsDomain,
                                          std::string * errMsg,
                                          const std::vector<XrdNetAddr> * serverAddrs) {
  Endpoint remote;
  // Tested first, so that the name resolution below only happens for a
  // suspicious request.
  if (!splitURL(remoteURL, remote) || !isSamePath(remote, requestPath)) {
    return false;
  }

  // A Host header without port names the default port of the remote scheme
  const std::optional<Authority> local =
      parseAuthority(requestHost, remote.defaultPort);
  if (isThisServer(remote.authority, local, requestSocket, serverAddrs)) {
    if (errMsg) {
      *errMsg = "the source and the destination are the same file";
    }
    return true;
  }

  return !dfsDomain.empty() &&
         isOnSharedFilesystem(remote.authority, dfsDomain, errMsg);
}

bool XrdHttpTpcTPCCheck::isSamePath(const std::string & remoteURL,
                                    const std::string & requestPath) {
  Endpoint remote;
  return splitURL(remoteURL, remote) && isSamePath(remote, requestPath);
}

bool XrdHttpTpcTPCCheck::isSamePath(const Endpoint & remote,
                                    const std::string & requestPath) {
  // XRootD reads what follows a decoded '?' as opaque information. The request
  // path has none: CheckExportPath() cut it.
  const std::string remotePath = remote.path.substr(0, remote.path.find('?'));
  // XrdHttpReq::parseResource() squashes the duplicate slashes of the request
  return XrdOucUtils::NormalizePath(remotePath) ==
         XrdOucUtils::NormalizePath(requestPath);
}

bool XrdHttpTpcTPCCheck::hasDotSegment(const std::string & url) {
  Endpoint remote;
  if (!splitURL(url, remote)) {
    return false;
  }

  const std::string & path = remote.path;
  for (size_t start = 0; start <= path.size(); ) {
    size_t end = path.find('/', start);
    if (end == std::string::npos) {
      end = path.size();
    }
    if (!path.compare(start, end - start, ".") ||
        !path.compare(start, end - start, "..")) {
      return true;
    }
    start = end + 1;
  }
  return false;
}

bool XrdHttpTpcTPCCheck::isValidDomain(const std::string & domain) {
  if (domain.empty() || domain.front() == '.' || domain.back() == '.' ||
      domain.find("..") != std::string::npos) {
    return false;
  }

  for (unsigned char c : domain) {
    if (!std::islower(c) && !std::isdigit(c) && c != '-' && c != '.') {
      return false;
    }
  }

  // "192.168.1.0" is made of valid characters, but it is an address
  return XrdNetAddrInfo::isHostName(domain.c_str());
}

bool XrdHttpTpcTPCCheck::isInDomain(const std::string & hostName,
                                    const std::string & domain) {
  std::string host(hostName);
  XrdOucUtils::toLower(host.data());
  if (!host.empty() && host.back() == '.') {
    host.pop_back();
  }

  if (domain.empty() || host.size() < domain.size() ||
      host.compare(host.size() - domain.size(), domain.size(), domain) != 0) {
    return false;
  }

  // "example.org" holds "srv.example.org", not "badexample.org"
  return host.size() == domain.size() ||
         host[host.size() - domain.size() - 1] == '.';
}

bool XrdHttpTpcTPCCheck::isPushAllowed(bool overwrite, int headStatus,
                                       std::string * errMsg) {
  if (overwrite || headStatus == 404) {
    return true;
  }

  if (errMsg) {
    if (headStatus >= 200 && headStatus < 300) {
      *errMsg = "the header 'Overwrite: F' was supplied and the destination "
                "already exists, so the transfer is failed";
    } else {
      const std::string answer = (headStatus < 0
        ? "got no response"
        : "returned " + std::to_string(headStatus));
      *errMsg = "the header 'Overwrite: F' was supplied but the existence of "
                "the destination could not be verified (the HEAD request to it " +
                answer + "), so the transfer is failed";
    }
  }
  return false;
}

bool XrdHttpTpcTPCCheck::isOnSharedFilesystem(const Authority & remote,
                                              const std::string & domain,
                                              std::string * errMsg) {
  // Convenient lambda for returning true + the same error message
  auto shared = [&]() {
    if (errMsg) {
      *errMsg = "the source and the destination are the same file of the "
                "filesystem shared by the servers of " + domain;
    }
    return true;
  };

  const std::string & host = remote.host;
  const bool isName = XrdNetAddrInfo::isHostName(host.c_str());

  if (isName && isInDomain(host, domain)) {
    return shared();
  }

  // IPv4 addresses left unmapped: glibc does not look a mapped one up in the
  // IPv4 entries of /etc/hosts.
  std::vector<XrdNetAddr> addrs = addrsOf(host, remote.port, XrdNetUtils::allIPv64);

  // musl fills ai_canonname unasked, with the host itself: Name() would return
  // it. Rebuilt from the bare address, Name() does the reverse lookup instead.
  for (auto & addr : addrs) {
    addr = XrdNetAddr(addr.SockAddr());
  }

  if (isName) {
    // An alias out of the domain may still name one of its servers. A name that
    // does not resolve cannot be reached by the transfer either.
    for (auto & addr : addrs) {
      const char * name = addr.Name();
      if (name && isInDomain(name, domain)) {
        return shared();
      }
    }
    return false;
  }

  // Name() falls back to the address itself when it has no name. Without a
  // name, whether it shares our filesystem cannot be told: assume it does.
  const char * name = (addrs.empty() ? nullptr : addrs[0].Name());
  if (!name || !XrdNetAddrInfo::isHostName(name)) {
    if (errMsg) {
      *errMsg = "the source and the destination have the same path, and the "
                "address " + host + " has no name telling whether it shares "
                "the filesystem of the servers of " + domain;
    }
    return true;
  }

  return isInDomain(name, domain) && shared();
}

bool XrdHttpTpcTPCCheck::splitURL(const std::string & url, Endpoint & endpoint) {
  auto schemeEnd = url.find("://");
  if (schemeEnd == std::string::npos) {
    return false;
  }
  const bool isHttps = (schemeEnd == 5 && !strncasecmp(url.c_str(), "https", 5));
  endpoint.defaultPort = (isHttps ? 443 : 80);

  auto authorityStart = schemeEnd + 3;
  auto pathStart = url.find('/', authorityStart);
  // Up to the end of the URL when it has no path
  std::string authority = url.substr(authorityStart, pathStart - authorityStart);

  if (pathStart != std::string::npos) {
    // The query string carries opaque information, not the identity of the
    // file. libcurl does not send the fragment. XrdHttp decodes the whole path
    // of a request, %2F included, before using it.
    endpoint.path = decode_str(
        url.substr(pathStart, url.find_first_of("?#", pathStart) - pathStart));
  }

  // "user:password@host" does not identify the server, only "host" does
  auto userInfoEnd = authority.rfind('@');
  if (userInfoEnd != std::string::npos) {
    authority.erase(0, userInfoEnd + 1);
  }

  const std::optional<Authority> parsed =
      parseAuthority(authority, endpoint.defaultPort);
  if (!parsed) {
    return false;
  }
  endpoint.authority = *parsed;
  return true;
}

std::optional<XrdHttpTpcTPCCheck::Authority>
XrdHttpTpcTPCCheck::parseAuthority(std::string spec, int defaultPort) {
  // An empty port is the default one (RFC 3986, section 3.2.3), as for libcurl
  if (!spec.empty() && spec.back() == ':') {
    spec.pop_back();
  }

  const char *name, *nameEnd, *port, *portEnd;
  if (spec.empty() ||
      !XrdNetUtils::Parse(spec.c_str(), &name, &nameEnd, &port, &portEnd)) {
    return std::nullopt;
  }

  // An IPv6 address keeps its brackets, which XrdNetUtils::GetAddrs() needs
  if (spec.front() == '[') {
    --name;
    ++nameEnd;
  }
  Authority authority;
  authority.host.assign(name, nameEnd);
  XrdOucUtils::toLower(authority.host.data());

  authority.port = (port == portEnd
                    ? defaultPort
                    : XrdNetUtils::ServPort(std::string(port, portEnd).c_str()));
  if (authority.port <= 0) {
    return std::nullopt;
  }
  return authority;
}

bool XrdHttpTpcTPCCheck::isThisServer(const Authority & remote,
                                      const std::optional<Authority> & local,
                                      int requestSocket,
                                      const std::vector<XrdNetAddr> * serverAddrs) {
  if (local == remote) {
    return true;
  }

  // Our addresses: all those the Host header resolves to, and the one the client
  // reached us on (not the address of the client itself)
  std::vector<XrdNetAddr> localAddrs;
  if (local && serverAddrs && !serverAddrs->empty() &&
      local->host == XrdNetIdentity::FQN()) {
    // This server, resolved at start-up on no port
    localAddrs = *serverAddrs;
    for (auto & addr : localAddrs) {
      addr.Port(local->port);
    }
  } else if (local) {
    localAddrs = addrsOf(local->host, local->port, XrdNetUtils::allIPMap);
  }

  XrdNetAddr socketAddr;
  if (requestSocket >= 0 && !socketAddr.Set(requestSocket, false)) {
    localAddrs.push_back(socketAddr);
  }

  if (localAddrs.empty()) {
    return false;
  }

  for (auto & remoteAddr : addrsOf(remote.host, remote.port, XrdNetUtils::allIPMap)) {
    for (auto & localAddr : localAddrs) {
      if (remoteAddr.Same(&localAddr, true)) {
        return true;
      }
    }
  }

  return false;
}
