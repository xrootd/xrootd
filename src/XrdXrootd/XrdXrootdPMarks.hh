#ifndef __XRDXROOTDPMARKS_HH__
#define __XRDXROOTDPMARKS_HH__
/******************************************************************************/
/*                                                                            */
/*                    X r d X r o o t d P M a r k s . h h                     */
/*                                                                            */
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

#include <array>
#include <atomic>
#include <memory>
#include <string>
#include <vector>

#include "XrdNet/XrdNetPMarkCfg.hh"
#include "XrdSys/XrdSysPthread.hh"

class XrdNetAddrInfo;
class XrdSecEntity;

/******************************************************************************/
/*                       X r d X r o o t d P M a r k s                        */
/******************************************************************************/

//! The marked flows of one session: its login connection (path 0) and
//! the connections bound to it. A flow is a mark (experiment and activity) and
//! a direction, thus the files of one connection can belong to several flows.
//! Each flow sends its own firefly for each path.
//!
//! A flow starts with the first open file that has its mark. When its last
//! file closes, it ends if a later open has another mark, or no mark. Otherwise
//! it stays, so that many small files with one mark are one flow, and it ends
//! with the next open that differs or with the session. The end-time is always
//! the time when the last file was closed.
//!
//! All methods are thread-safe. The object is shared by the protocol objects
//! of the session, as each of them can end first.

class XrdXrootdPMarks
{
public:

static const int maxPaths = 16;

class Flow
     {public:

      // Count file data that a path of the session received or sent.
      //
      void Received(int path, long long n)
                   {if (n > 0) data[path].usage.received.fetch_add(n, relaxed);}

      void Sent(int path, long long n)
                   {if (n > 0) data[path].usage.sent.fetch_add(n, relaxed);}

      int  Experiment() const {return eCode;}
      int  Activity()   const {return aCode;}

           Flow(const char *app, int ecode, int acode, bool toServer)
               : appName(app), eCode(ecode), aCode(acode), upload(toServer) {}

      private:
      friend class XrdXrootdPMarks;

      static constexpr std::memory_order relaxed = std::memory_order_relaxed;

      struct Data
            {XrdNetPMarkCfg::Usage usage;
             std::unique_ptr<XrdNetPMark::Handle> handle; // Uses the usage
            };

      std::array<Data, maxPaths> data;
      std::string    appName;
      int            eCode;
      int            aCode;
      bool           upload;       // The client is the source of the data
      int            files = 0;    // Number of open files
     };

using FlowP = std::shared_ptr<Flow>;

//-----------------------------------------------------------------------------
//! Get the file data in a part of a page write, where a checksum precedes the
//! data of each page.
//!
//! @param  pgOff   The offset of the write in its first page.
//! @param  pos     The number of bytes of the write before this part.
//! @param  n       The number of bytes in this part.
//!
//! @return The number of bytes without the checksums.
//-----------------------------------------------------------------------------

static int PageData(int pgOff, int pos, int n);

//-----------------------------------------------------------------------------
//! Add a connection to the session and to each flow that has an open file.
//!
//! @param  path    The path ID, 0 for the login connection.
//! @param  addr    The connection. It must stay valid until DropPath() or End().
//! @param  tident  The trace identifier, which must stay valid as well.
//-----------------------------------------------------------------------------

void  AddPath(int path, XrdNetAddrInfo &addr, const char *tident);

//-----------------------------------------------------------------------------
//! End all flows on a connection. Call it while the socket is still open.
//-----------------------------------------------------------------------------

void  DropPath(int path);

//-----------------------------------------------------------------------------
//! Get the flow of a file that was just opened.
//!
//! @param  client  The client.
//! @param  path    The path of the file.
//! @param  cgi     The CGI of the open, or nil.
//! @param  app     The name of the application, or nil. The pmark.appname in
//!                 the CGI has precedence.
//! @param  upload  True if the file is open for writing.
//!
//! @return The flow, to be given to Close(). It is nil when the file is not
//!         subject to marking.
//-----------------------------------------------------------------------------

FlowP Open(XrdSecEntity &client, const char *path, const char *cgi,
           const char *app, bool upload);

//-----------------------------------------------------------------------------
//! Remove a closed file from its flow. The caller made sure that no I/O on the
//! file is in progress.
//-----------------------------------------------------------------------------

void  Close(const FlowP &flow);

//-----------------------------------------------------------------------------
//! End all flows. Call it while the sockets are still open.
//-----------------------------------------------------------------------------

void  End();

      XrdXrootdPMarks() {}
     ~XrdXrootdPMarks() {End();}

      XrdXrootdPMarks(const XrdXrootdPMarks &) = delete;
      XrdXrootdPMarks &operator=(const XrdXrootdPMarks &) = delete;

private:

void  EndData(Flow &flow, long long when);
void  EndIdle();
void  EndPath(Flow &flow, int path);
void  EndPaths(Flow &flow);
void  StartPaths(Flow &flow);

struct Path
      {XrdNetAddrInfo *addr   = nullptr;
       const char     *tident = nullptr;
      };

XrdSysMutex                pmMutex;  // Protects everything below
std::array<Path, maxPaths> paths;
std::vector<FlowP>         flows;    // All flows that did not end
FlowP                      current;  // Flow of the latest open, may be nil
};
#endif
