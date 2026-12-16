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

#ifndef XROOTD_XRDHTTPTPCTPCCHECK_HH
#define XROOTD_XRDHTTPTPCTPCCHECK_HH

#include "XrdNet/XrdNetAddr.hh"

#include <optional>
#include <string>
#include <vector>

/**
 * Validation of a COPY request, done before anything is opened.
 */
class XrdHttpTpcTPCCheck {
public:
  /**
   * Tells whether a COPY request would copy a file onto itself. The destination
   * is truncated before a single byte has been read back from the source, so
   * such a request destroys the file and has to be rejected.
   *
   * The path must match, and the remote end must be this very server: either
   * it is named like the Host header, or any of its addresses and port matches
   * one of ours. Ours are those the Host header resolves to and the one the
   * request came in on, which no header can influence.
   *
   * With tpc.dfs, the servers of its domain share our filesystem, so the remote
   * end may also be any of them.
   *
   * @param remoteURL the other end of the transfer: the Source header of a pull
   *        or the Destination header of a push
   * @param requestPath the unquoted path the COPY request is about
   * @param requestHost the Host header, empty when the request carries none
   * @param requestSocket the socket the request came in on, negative if unknown
   * @param dfsDomain the tpc.dfs domain, lowercased, empty when not configured
   * @param errMsg set to why the COPY has to be rejected, if not null
   * @param serverAddrs the addresses of XrdNetIdentity::FQN(), so that a Host
   *        header naming this server is not resolved again
   * @return true if both ends of the COPY designate the same file
   */
  static bool isCopyOntoItself(const std::string & remoteURL,
                               const std::string & requestPath,
                               const std::string & requestHost,
                               int requestSocket,
                               const std::string & dfsDomain = "",
                               std::string * errMsg = nullptr,
                               const std::vector<XrdNetAddr> * serverAddrs = nullptr);

  /// Tells whether the path of a TPC URL is the path of the request, the
  /// comparison isCopyOntoItself() starts with.
  static bool isSamePath(const std::string & remoteURL,
                         const std::string & requestPath);

  /// Tells whether the decoded path of a TPC URL has a "." or ".." segment.
  /// libcurl removes them, %2e only from 8.13.0 on, so the file such a URL
  /// names depends on its version.
  static bool hasDotSegment(const std::string & url);

  /// Tells whether a lowercased tpc.dfs domain is a plain domain name: labels
  /// of letters, digits and '-' separated by single dots, and no IP address.
  static bool isValidDomain(const std::string & domain);

  /// Tells whether a host name is the lowercased domain or ends with ".domain".
  static bool isInDomain(const std::string & hostName, const std::string & domain);

  /**
   * Tells whether a push may upload. With "Overwrite: F", only a destination the
   * HEAD request found missing (404) is safe: any 2xx means it exists, anything
   * else that its existence could not be verified.
   *
   * @param overwrite false when the COPY forbids overwriting ("Overwrite: F")
   * @param headStatus the final status of the HEAD request sent to the
   *        destination, negative when no response came back
   * @param errMsg set to why the push has to be rejected, if not null
   */
  static bool isPushAllowed(bool overwrite, int headStatus,
                            std::string * errMsg = nullptr);

private:
  /// The server part of a URL or of a Host header.
  struct Authority {
    std::string host;  //!< lowercased, an IPv6 address in brackets
    int port = 0;      //!< the default port of the scheme when none is written

    bool operator==(const Authority & other) const {
      return port == other.port && host == other.host;
    }
  };

  /// The parts of a TPC URL that tell which file it designates.
  struct Endpoint {
    Authority authority;
    std::string path;     //!< decoded, without the query string
    int defaultPort = 0;  //!< port of the scheme
  };

  /// Splits "<scheme>://[<userinfo>@]<host>[:<port>][/<path>][?<query>]".
  /// @return false when the URL has no valid authority
  static bool splitURL(const std::string & url, Endpoint & endpoint);

  /// Parses "host[:port]", defaultPort standing for a missing port.
  /// @return nothing when it is empty or invalid
  static std::optional<Authority> parseAuthority(std::string spec, int defaultPort);

  static bool isSamePath(const Endpoint & remote, const std::string & requestPath);

  /// Tells whether the remote end is this server: it is named like the Host
  /// header, local, or any of its addresses and port is one of ours.
  static bool isThisServer(const Authority & remote,
                           const std::optional<Authority> & local,
                           int requestSocket,
                           const std::vector<XrdNetAddr> * serverAddrs);

  /// Tells whether the remote end is in the tpc.dfs domain, by its name or by
  /// the names of its addresses. An address with no name is assumed to be.
  static bool isOnSharedFilesystem(const Authority & remote,
                                   const std::string & domain,
                                   std::string * errMsg);
};

#endif //XROOTD_XRDHTTPTPCTPCCHECK_HH
