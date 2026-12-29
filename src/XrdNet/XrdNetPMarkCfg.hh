#ifndef __XRDNETPMARKCFG__
#define __XRDNETPMARKCFG__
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

class XrdNetMsg;
class XrdNetPMark;
class XrdOucMapP2N;
class XrdOucStream;
class XrdScheduler;
class XrdSysError;
class XrdSysTrace;

#include <atomic>

#include "XrdNet/XrdNetPMark.hh"

class XrdNetPMarkCfg : public XrdNetPMark
{
public:

        XrdNetPMark::Handle *Begin(XrdSecEntity &Client,
                                   const char   *path=0,
                                   const char   *cgi=0,
                                   const char   *app=0) override;

        XrdNetPMark::Handle *Begin(XrdNetAddrInfo      &addr,
                                   XrdNetPMark::Handle &handle,
                                   const char          *tident) override;

static  XrdNetPMark *Config(XrdSysError *eLog, XrdScheduler *sched,
                            XrdSysTrace *trc,  bool &fatal);

static  int          Parse(XrdSysError *eLog, XrdOucStream &Config);

// Get the mark for an open without starting a firefly: the experiment and the
// activity which Begin() would use. Returns false if Begin() would not mark it.
static  bool    getMark(XrdSecEntity &Client, const char *path,
                        const char *cgi, int &ecode, int &acode);

// The data of a flow on one connection, for a caller that counts it. Any thread
// can update it at any time.
struct Usage
      {std::atomic<long long> received{0}; // Bytes that this server received
       std::atomic<long long> sent{0};     // Bytes that this server sent
       std::atomic<long long> endTime{0};  // End of the data in microseconds
                                           // since the epoch, 0 if it goes on
      };

// Start a firefly for one flow on a connection, for a caller that knows the
// direction of the data and counts the data itself. The client is the source
// of the flow when fromClient is true, otherwise the server is. The usage must
// stay valid until the handle is deleted, as each firefly reports its current
// values. Returns nil if the firefly could not be started.
static  XrdNetPMark::Handle *Start(XrdNetAddrInfo &addr,
                                   XrdNetPMark::Handle &mark,
                                   const Usage &usage,
                                   bool fromClient, const char *tident);

                     XrdNetPMarkCfg() {}


private:
           ~XrdNetPMarkCfg() {}

static bool ConfigDefs();
static bool ConfigPV2E(char *info);
static bool ConfigRU2A(char *info);
static void Display();
static
const char *Extract(const char *sVec, char *buff, int blen);
static bool FetchFile();
static bool getCodes(XrdSecEntity &client, const char *path,
                     const char *cgi, int &ecode, int &acode);
static bool LoadFile();
static bool LoadJson(char *buff);
};
#endif
