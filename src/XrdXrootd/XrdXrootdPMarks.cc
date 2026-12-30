/******************************************************************************/
/*                                                                            */
/*                    X r d X r o o t d P M a r k s . c c                     */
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

#include <algorithm>
#include <sys/time.h>

#include "XProtocol/XProtocol.hh"
#include "XrdNet/XrdNetPMarkCgi.hh"
#include "XrdXrootd/XrdXrootdPMarks.hh"

/******************************************************************************/
/*                               A d d P a t h                                */
/******************************************************************************/

void XrdXrootdPMarks::AddPath(int path, XrdNetAddrInfo &addr,
                              const char *tident)
{
   XrdSysMutexHelper mHelp(pmMutex);

   paths[path].addr   = &addr;
   paths[path].tident = tident;

// A flow without files continues only if another file is opened. Open() then
// starts it on this path too.
//
   for (auto &flow : flows) if (flow->files) StartPaths(*flow);
}

/******************************************************************************/
/*                                 C l o s e                                  */
/******************************************************************************/

void XrdXrootdPMarks::Close(const FlowP &flow)
{
   XrdSysMutexHelper mHelp(pmMutex);

   if (--(flow->files)) return;

   struct timeval now;
   gettimeofday(&now, 0);
   EndData(*flow, now.tv_sec*1000000LL + now.tv_usec);
   if (flow != current) EndIdle();
}

/******************************************************************************/
/*                              D r o p P a t h                               */
/******************************************************************************/

void XrdXrootdPMarks::DropPath(int path)
{
   XrdSysMutexHelper mHelp(pmMutex);

   for (auto &flow : flows) EndPath(*flow, path);
   paths[path] = Path();
}

/******************************************************************************/
/*                                   E n d                                    */
/******************************************************************************/

void XrdXrootdPMarks::End()
{
   XrdSysMutexHelper mHelp(pmMutex);

   for (auto &flow : flows) EndPaths(*flow);
   flows.clear();
   current.reset();
   paths.fill(Path());
}

/******************************************************************************/
/* Private:                      E n d D a t a                                */
/******************************************************************************/

// Set the time when the last file was closed, or 0 when a file is opened.

void XrdXrootdPMarks::EndData(Flow &flow, long long when)
{
   for (auto &data : flow.data) data.usage.endTime = when;
}

/******************************************************************************/
/* Private:                      E n d I d l e                                */
/******************************************************************************/

// End the flows without open files, except the one of the latest open.

void XrdXrootdPMarks::EndIdle()
{
   auto isIdle = [this](FlowP &flow)
                 {if (flow->files || flow == current) return false;
                  EndPaths(*flow);
                  return true;
                 };

   flows.erase(std::remove_if(flows.begin(), flows.end(), isIdle), flows.end());
}

/******************************************************************************/
/* Private:                      E n d P a t h                                */
/******************************************************************************/

void XrdXrootdPMarks::EndPath(Flow &flow, int path)
{
// The destructor of the handle sends the end firefly
//
   flow.data[path].handle.reset();
}

/******************************************************************************/
/* Private:                     E n d P a t h s                               */
/******************************************************************************/

void XrdXrootdPMarks::EndPaths(Flow &flow)
{
   for (int i = 0; i < maxPaths; i++) EndPath(flow, i);
}

/******************************************************************************/
/*                                  O p e n                                   */
/******************************************************************************/

XrdXrootdPMarks::FlowP XrdXrootdPMarks::Open(XrdSecEntity &client,
                                             const char   *path,
                                             const char   *cgi,
                                             const char   *app,
                                             bool          upload)
{
   int eCode, aCode;
   bool isMarked = XrdNetPMarkCfg::getMark(client, path, cgi, eCode, aCode);
   XrdSysMutexHelper mHelp(pmMutex);

// Find the flow with the same mark and direction
//
   current.reset();
   if (isMarked)
      for (auto &flow : flows)
          if (flow->eCode == eCode && flow->aCode == aCode
          &&  flow->upload == upload) {current = flow; break;}

// End what this open supersedes before we start anything new
//
   EndIdle();
   if (!isMarked) return nullptr;

// Create the flow if this is the first file
//
   if (!current)
      {const char *val;
       size_t      len;
       std::string appName(app ? app : "unknown");
       if (XrdNetPMarkCgi::FindCgi(cgi, "pmark.appname", val, len) && len)
          appName.assign(val, len);
       current = std::make_shared<Flow>(appName.c_str(), eCode, aCode, upload);
       flows.push_back(current);
      }

// The first file also starts the flow on paths that were added while idle
//
   if (!(current->files++))
      {EndData(*current, 0);
       StartPaths(*current);
      }
   return current;
}

/******************************************************************************/
/*                              P a g e D a t a                               */
/******************************************************************************/

int XrdXrootdPMarks::PageData(int pgOff, int pos, int n)
{
   const int csSize = XrdProto::kXR_pgUnitSZ - XrdProto::kXR_pgPageSZ;

// Get the data from the start of the write. Treat the first page as if it were
// complete and take off the data before the offset, which did not arrive. The
// client chooses the length, so the sums may not fit in an int.
//
   auto fromStart = [=](long long len) -> long long
       {if (len <= csSize) return 0;
        len += pgOff;
        long long last = len % XrdProto::kXR_pgUnitSZ;
        return len / XrdProto::kXR_pgUnitSZ * XrdProto::kXR_pgPageSZ
             + (last > csSize ? last - csSize : 0) - pgOff;
       };
   return static_cast<int>(fromStart(pos + (long long)n) - fromStart(pos));
}

/******************************************************************************/
/* Private:                   S t a r t P a t h s                             */
/******************************************************************************/

void XrdXrootdPMarks::StartPaths(Flow &flow)
{
   XrdNetPMark::Handle mark(flow.appName.c_str(), flow.eCode, flow.aCode);

   for (int i = 0; i < maxPaths; i++)
       if (paths[i].addr && !flow.data[i].handle)
          flow.data[i].handle.reset(XrdNetPMarkCfg::Start(*paths[i].addr, mark,
                                                          flow.data[i].usage,
                                                          flow.upload,
                                                          paths[i].tident));
}
