/******************************************************************************/
/*                                                                            */
/*                     X r d N e t P M a r k C f g . h h                      */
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
#include <stdio.h>
#include <set>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <string>
#include <utility>
#include <unistd.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/types.h>

#include "Xrd/XrdScheduler.hh"
#include "XrdNet/XrdNetAddrInfo.hh"
#include "XrdNet/XrdNetMsg.hh"
#include "XrdNet/XrdNetPMarkFF.hh"
#include "XrdNet/XrdNetUtils.hh"
#include "XrdOuc/XrdOucJson.hh"
#include "XrdSys/XrdSysError.hh"
#include "XrdSys/XrdSysPthread.hh"
#include "XrdSys/XrdSysTrace.hh"
  
/******************************************************************************/
/*                          L o c a l   M a c r o s                           */
/******************************************************************************/

#define TRACE(txt) if (doTrace) SYSTRACE(Trace->, tident, epName, 0, txt)

#define DEBUG(txt) if (doDebug) SYSTRACE(Trace->, tident, epName, 0, txt)
  
#define EPName(ep) const char *epName = ep
  
/******************************************************************************/
/*               F i r e f l y   P a c k e t   T e m p l a t e                */
/******************************************************************************/

namespace
{
const char *ffFmt0 =
"<134>1 - %s xrootd - firefly-json - " //RFC5424 syslog header (abbreviated)
"{"
  "\"version\":1,"
  "\"flow-lifecycle\":{"
    "\"state\":\"%%s\","            //-> start | ongoing | end
    "\"current-time\":\"%%s\","     //-> yyyy-mm-ddThh:mm:ss.uuuuuu+00:00
    "\"start-time\":\"%s\""
    "%%s"                           //-> ,"end-time":"<date-time>"
  "},"
  "\"usage\":{\"received\":%%llu,\"sent\":%%llu},"
  "\"netlink\":{\"rtt\":%%u.%%.03u},";

const char *ffFmt1 =
  "\"context\":{"
    "\"experiment-id\":%d,"
    "\"activity-id\":%d"
    "%s"                            //-> ,application:<appname>
  "},";

const char *ffFmt2 =
  "\"flow-id\":{"
    "\"afi\":\"ipv%c\","            //-> ipv4 | ipv6
    "\"src-ip\":\"%s\","            //   source client for put o/w server
    "\"dst-ip\":\"%s\","            //   dest   server for put o/w client
    "\"protocol\":\"tcp\","
    "\"src-port\":%d,"
    "\"dst-port\":%d"
  "}"
"}";

const char *ffApp = ",\"application\":%s"; //-> the quoted name

const char *ffEnd = ",\"end-time\":\"%s\"";

// Get the application name as a JSON string, with the quotes. The client can
// choose the name, thus it can have any character. Bytes that are not UTF-8 are
// left out. A name whose string is longer than maxLen is cut.
//
std::string AppString(const char *appName, size_t maxLen)
{
   using json = nlohmann::json;
   std::string name(appName, strnlen(appName, maxLen)), text;

   while((text = json(name).dump(-1, ' ', true, json::error_handler_t::ignore))
         .size() > maxLen) name.pop_back();
   return text;
}
}
  
/******************************************************************************/
/*                        s t a t i c   O b j e c t s                         */
/******************************************************************************/

namespace XrdNetPMarkConfig
{

// Other configuration values
//
extern XrdSysError  *eDest;
extern XrdNetMsg    *netMsg;
extern XrdNetMsg    *netOrg;
extern XrdScheduler *Sched;
extern XrdSysTrace  *Trace;

extern char         *ffDest;
extern int           ffPortO;
extern int           ffEcho;
extern bool          doDebug;
extern bool          doTrace;

extern const  char  *myHostName;
}
using namespace XrdNetPMarkConfig;

/******************************************************************************/
/*                        O n g o i n g   T i m e r                           */
/******************************************************************************/

// One job sends the ongoing fireflies of all flows. The mutex is held for one
// firefly at a time, and the destructor of a flow takes it to leave the timer.
// So a flow, its socket and its usage are valid while we use them.

class XrdNetPMarkFF::Echo : public XrdJob
{
public:

void Add(XrdNetPMarkFF *ff)
        {if (ffEcho <= 0 || !Sched) return;
         XrdSysMutexHelper mHelp(echoMutex);
         Insert(ff);
         if (!isArmed)
            {isArmed = true;
             Sched->Schedule((XrdJob *)this, ff->echoTime);
            }
        }

void Del(XrdNetPMarkFF *ff)
        {if (ffEcho <= 0 || !Sched) return;
         XrdSysMutexHelper mHelp(echoMutex);
         flows.erase({ff->echoTime, ff});
        }

void DoIt() override {while(Next()) {}}

static Echo &Timer() {static Echo *echo = new Echo; return *echo;}

private:

     Echo() : XrdJob("pmark ongoing firefly") {}

// The clock has a resolution of a second, so add one to never be early
//
void Insert(XrdNetPMarkFF *ff)
           {ff->echoTime = time(0) + ffEcho + 1;
            flows.insert({ff->echoTime, ff});
           }

bool Next()
         {XrdSysMutexHelper mHelp(echoMutex);
          if (flows.empty()) return isArmed = false;
          auto it = flows.begin();
          if (it->first > time(0))
             {Sched->Schedule((XrdJob *)this, it->first);
              return false;
             }
          XrdNetPMarkFF *ff = it->second;
          flows.erase(it);
          Insert(ff);
          if (!ff->usage || !ff->usage->endTime)
             {char utcBuff[40];
              ff->Emit("ongoing", ff->getUTC(utcBuff, sizeof(utcBuff)), "");
             }
          return true;
         }

XrdSysMutex echoMutex;
std::set<std::pair<time_t, XrdNetPMarkFF *>> flows; // Ordered by the time
bool        isArmed = false;                        // The job is scheduled
};

/******************************************************************************/
/* Private:                         E m i t                                   */
/******************************************************************************/
  
bool XrdNetPMarkFF::Emit(const char *state, const char *cT, const char *eT)
{
   EPName("Emit");
   struct sockStats ss;
   char msgBuff[1024];

   SockStats(ss);
   if (usage) {ss.bRecv = usage->received; ss.bSent = usage->sent;}

// Note that the supplier of the data is the source. Hence, for put requests
// the client is designated as the source o/w it is the server. So, on a
// put request the number of bytes we recived is the number of bytes the
// source (i.e. client) sent. Note the temlate is "usage: recv sent".
//
   int n;
   if (fromPeer)
      {n = snprintf(msgBuff, sizeof(msgBuff), ffHdr, state, cT, eT,
                             ss.bSent, ss.bRecv, ss.msRTT, ss.usRTT);
      } else {
       n = snprintf(msgBuff, sizeof(msgBuff), ffHdr, state, cT, eT,
                             ss.bRecv, ss.bSent, ss.msRTT, ss.usRTT);
      }

   if (n + ffTailsz >= (int)sizeof(msgBuff))
      {eDest->Emsg("PMarkFF", "invalid json; msgBuff truncated.");
       fdOK = odOK = false;
       return false;
      }

   memcpy(msgBuff+n, ffTail, ffTailsz+1);

// The collector and the origin do not depend on each other. One that fails gets
// no more messages about this flow, but the other one still does.
//
   if (fdOK)
      {DEBUG("Sending pmark s-msg: " <<msgBuff);
       if (netMsg->Send(msgBuff, n+ffTailsz) < 0) fdOK = false;
      }

   if (odOK)
      {DEBUG("Sending pmark o-msg: " <<(netMsg ? "=s-msg" : msgBuff));
       // The datagram leaves from this end of the data socket. An upload's
       // JSON names the client as the source; the server still sends from
       // its own address.
       int rc = (haveSrc
                ? netOrg->Send(oDest, *mySad, mySrc, msgBuff, n+ffTailsz)
                : netOrg->Send(oDest, *mySad, msgBuff, n+ffTailsz));
       if (rc < 0) odOK = false;
      }

   return fdOK || odOK;
}

/******************************************************************************/
/* Private:                       g e t U T C                                 */
/******************************************************************************/
  
const char *XrdNetPMarkFF::getUTC(char *utcBuff, int utcBLen,
                                  long long when)
{
   struct timeval tod;
   struct tm utcDT;
   char *bP;

// Get the current time in UTC unless we have been given a time in microseconds
//
   if (when) {tod.tv_sec = when/1000000; tod.tv_usec = when%1000000;}
      else gettimeofday(&tod, 0);
   gmtime_r(&tod.tv_sec, &utcDT);

// Format this ISO-style
//
   size_t n = strftime(utcBuff, utcBLen, "%FT%T", &utcDT);
   bP = utcBuff + n; utcBLen -= n;
   snprintf(bP, utcBLen, ".%06u+00:00", static_cast<unsigned int>(tod.tv_usec));

// Return result
//
   return utcBuff;
}

/******************************************************************************/
/*                            D e s t r u c t o r                             */
/******************************************************************************/
  
XrdNetPMarkFF::~XrdNetPMarkFF()
{
// No more ongoing messages from here on
//
   Echo::Timer().Del(this);

// If all is well, emit the closing message
//
   if (fdOK || odOK)
      {char utcBuff[40], endBuff[80];
       snprintf(endBuff, sizeof(endBuff), ffEnd,
                         getUTC(utcBuff, sizeof(utcBuff),
                                (usage ? usage->endTime.load() : 0)));
       getUTC(utcBuff, sizeof(utcBuff));
       Emit("end", utcBuff, endBuff);
      }

// Cleanup
//
   if (mySad)  delete(mySad);
   if (oDest)  free(oDest);
   if (ffHdr)  free(ffHdr);
   if (ffTail) free(ffTail);
   if (xtraFH) delete xtraFH;
};

/******************************************************************************/
/*                             S o c k S t a t s                              */
/******************************************************************************/

#ifdef __linux__
#include <linux/tcp.h>
#endif

void XrdNetPMarkFF::SockStats(struct sockStats &ss)
{
#ifndef __linux__
   memset(&ss, 0, sizeof(struct sockStats));
#else
   EPName("SockStats");
   struct tcp_info tcpInfo;
   socklen_t  tiLen = sizeof(tcpInfo);

// The data returned is from the server's perspective. This must be
// resolved by the caller as to which perspective should be presented.
// Note that for put requests the source is the client.
//
   if (getsockopt(sockFD, IPPROTO_TCP, TCP_INFO, (void *)&tcpInfo, &tiLen) == 0)
      {ss.bRecv = static_cast<uint64_t>(tcpInfo.tcpi_bytes_received);
       ss.bSent = static_cast<uint64_t>(tcpInfo.tcpi_bytes_acked);
       ss.msRTT = static_cast<uint32_t>(tcpInfo.tcpi_rtt/1000);
       ss.usRTT = static_cast<uint32_t>(tcpInfo.tcpi_rtt%1000);
      } else {
        memset(&ss, 0, sizeof(struct sockStats));
        DEBUG("Unable to get TCP information errno=" << strerror(errno));
      }
#endif
}

/******************************************************************************/
/*                                 S t a r t                                  */
/******************************************************************************/
  
bool XrdNetPMarkFF::Start(XrdNetAddrInfo &addr)
{
   char appInfo[128], clIP[INET6_ADDRSTRLEN+2], svIP[INET6_ADDRSTRLEN+2];
   int  clPort, svPort;
   char clType, svType;
   bool fdok = false, odok = false;

// Preform app if we need to
//
   if (!appName) *appInfo = 0;
      else snprintf(appInfo, sizeof(appInfo), ffApp,
                    AppString(appName, sizeof(appInfo)-20).c_str());

// Get the file descriptor for the socket
//
   sockFD = addr.SockFD();

// The origin firefly uses this address as its source, so a download accepted
// on 127.0.0.2 is not sent from whichever address the kernel would pick.
//
   socklen_t srcLen = sizeof(mySrc);
   memset(&mySrc, 0, sizeof(mySrc));
   if (!getsockname(sockFD, &mySrc.Addr, &srcLen)
   && (mySrc.Addr.sa_family == AF_INET || mySrc.Addr.sa_family == AF_INET6))
      haveSrc = true;

// Obtain connectivity information about the peer and ourselves. We really
// should obtain our external address and use that but the issue is that
// we may have multiple external addresses and the client determines which
// one actually gets used. So, it's complicated. A TODO.
//
   clPort = XrdNetUtils::GetSokInfo( sockFD, clIP, sizeof(clIP), clType);
   if (clPort < 0)
      {eDest->Emsg("PMarkFF", clPort, "get peer information.");
       return false;
      }

   svPort = XrdNetUtils::GetSokInfo(-sockFD, svIP, sizeof(svIP), svType);
   if (svPort < 0)
      {eDest->Emsg("PMarkFF", clPort, "get self information.");
       return false;
      }

// If there is no special collector, indicate so
//
   if (netMsg) fdok = true;

// If the messages need to flow to the origin, get the destination information
//
   if (netOrg)
      {const XrdNetSockAddr *urSad = addr.NetAddr();
       if (!urSad) eDest->Emsg("PMarkFF", "unable to get origin address.");
          else {char buff[1024];
                mySad = new XrdNetSockAddr;
                memcpy(mySad, urSad, sizeof(XrdNetSockAddr));
                mySad->v4.sin_port = htons(static_cast<uint16_t>(ffPortO));
                snprintf(buff, sizeof(buff), "%s:%d", clIP, ffPortO);
                oDest = strdup(buff);
                odok  = true;
               }
      }

// If we cannot report anywhere then indicate we failed
//
   if (!fdok && !odok) return false;

// Format the base firefly template. Note that the client determines the
// address family that is being used.
//
   char utcBuff[40], bseg0[512];
   int len0 = snprintf(bseg0, sizeof(bseg0), ffFmt0, myHostName,
                                             getUTC(utcBuff, sizeof(utcBuff)));
   if (len0 >= (int)sizeof(bseg0))
      {eDest->Emsg("PMarkFF", "invalid json; bseg0 truncated.");
       return false;
      }

   ffHdr = strdup(bseg0);

   char bseg1[256];
   int len1 = snprintf(bseg1, sizeof(bseg1), ffFmt1, eCode, aCode, appInfo);
   if (len1 >= (int)sizeof(bseg1))
      {eDest->Emsg("PMarkFF", "invalid json; bseg1 truncated.");
       return false;
      }

// Note that by convention FF packets the supplier of the data is designated
// as the source. So, the client is the source when it uploads data. Otherwise,
// we designate the server as the source.
//
   char bseg2[256];
   int len2;
   if (fromPeer)
      {len2 = snprintf(bseg2, sizeof(bseg2), ffFmt2,
                              clType, clIP, svIP, clPort, svPort);
      } else {
       len2 = snprintf(bseg2, sizeof(bseg2), ffFmt2,
                              clType, svIP, clIP, svPort, clPort);
      }
   if (len2 >= (int)sizeof(bseg2))
      {eDest->Emsg("PMarkFF", "invalid json; cl bseg2 truncated.");
       return false;
      }

   ffTailsz = len1 + len2;
   ffTail   = (char *)malloc(ffTailsz + 1);
   strcpy(ffTail,      bseg1);
   strcpy(ffTail+len1, bseg2);

// OK, we now can emit the starting packet
//
   fdOK = fdok;
   odOK = odok;
   if (!Emit("start", utcBuff, "")) return false;

// From time to time tell that the flow is ongoing, if so wanted
//
   Echo::Timer().Add(this);
   return true;
}
