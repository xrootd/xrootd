#ifndef __XRDNETPMARKFF__
#define __XRDNETPMARKFF__
/******************************************************************************/
/*                                                                            */
/*                      X r d N e t P M a r k F F . h h                       */
/*                                                                            */
/* (c) 2021 by the Board of Trustees of the Leland Stanford, Jr., University  */
/*                            All Rights Reserved                             */
/*   Produced by Andrew Hanushevsky for Stanford University under contract    */
/*              DE-AC02-76-SFO0515 with the Department of Energy              */
/*                                                                            */
/* This file is part of the XRootD software suite.                            */
/*                                                                            */
/* XRootD is free software: you can redistribute it and/or modify it under    */
/* the terms of the GNU Lesser General Public License as published by the     */
/* Free Software Foundation, either version 3 of the License, or (at your     */
/* option) any later version.                                                 */
/*                                                                            */
/* XRootD is distributed in the hope that it will be useful, but WITHOUT      */
/* ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or      */
/* FITNESS FOR A PARTICULAR PURPOSE.  See the GNU Lesser General Public       */
/* License for more details.                                                  */
/*                                                                            */
/* You should have received a copy of the GNU Lesser General Public License   */
/* along with XRootD in a file called COPYING.LESSER (LGPL license) and file  */
/* COPYING (GPL license).  If not, see <http://www.gnu.org/licenses/>.        */
/*                                                                            */
/* The copyright holder's institutional names and contributor's names may not */
/* be used to endorse or promote products derived from this software without  */
/* specific prior written permission of the institution or contributor.       */
/******************************************************************************/

#include <cstdint>
#include <cstring>
#include <ctime>

#include "XrdNet/XrdNetPMarkCfg.hh"
#include "XrdNet/XrdNetSockAddr.hh"

class  XrdNetAddrInfo;

class XrdNetPMarkFF : public XrdNetPMark::Handle
{
public:

void         addHandle(XrdNetPMark::Handle *fh) {xtraFH = fh;}

bool         Start(XrdNetAddrInfo &addr);

// The usage comes from the socket. The application http-put, which HTTP TPC
// sets as well, tells that the peer is the source of the data.
//
             XrdNetPMarkFF(XrdNetPMark::Handle &h, const char *tid)
                          : XrdNetPMark::Handle(h), tident(tid),
                            fromPeer(appName && !strcmp(appName, "http-put")),
                            usage(0) {}

// The caller counts the usage and knows the source
//
             XrdNetPMarkFF(XrdNetPMark::Handle &h, const char *tid,
                           const XrdNetPMarkCfg::Usage &use, bool isPeer)
                          : XrdNetPMark::Handle(h), tident(tid),
                            fromPeer(isPeer), usage(&use) {}

virtual     ~XrdNetPMarkFF();

private:

class Echo;                      // The timer for ongoing fireflies

struct sockStats
      {uint64_t bRecv;  // Bytes received
       uint64_t bSent;  // Bytes sent
       uint32_t msRTT;  // RTT in milliseconds
       uint32_t usRTT;  // RTT us remainder
      };

bool        Emit(const char *state, const char *cT, const char *eT);
const char *getUTC(char *utcBuff, int utcBLen, long long when=0);
void        SockStats(struct sockStats &ss);

XrdNetSockAddr      *mySad  = 0;
XrdNetSockAddr       mySrc{};
XrdNetPMark::Handle *xtraFH = 0;

const char *tident;
bool        fromPeer;            // The peer is the source of the data
const XrdNetPMarkCfg::Usage *usage; // From the caller, nil for the socket
char       *oDest    = 0;
char       *ffHdr    = 0;
char       *ffTail   = 0;
int         ffTailsz = 0;
int         sockFD   =-1;
bool        fdOK     = false;
bool        odOK     = false;
bool        haveSrc  = false;
time_t      echoTime = 0;        // Next ongoing firefly, protected by Echo
};
#endif
