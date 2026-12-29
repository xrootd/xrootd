#ifndef __XRDNETPMARKCGI__
#define __XRDNETPMARKCGI__
/******************************************************************************/
/*                                                                            */
/*                     X r d N e t P M a r k C g i . h h                      */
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

#include <cstddef>

// The parser for the flow id and for other CGI values that select a mark. It is
// not part of the public interface XrdNetPMark.

namespace XrdNetPMarkCgi
{
// The last value of key in an &-separated CGI string. XrdOucEnv drops an
// empty value, so a present empty token is not a missing key. Returns false
// when the key is absent. On success val points into cgi and n is its length.
bool FindCgi(const char *cgi, const char *key,
             const char *&val, size_t &n);

// One flow id: an optional '+', then digits, the whole token, in the range
// XrdNetPMark::minTotID to maxTotID. Leading zeros do not change the integer.
// flow is that integer, or 0 when the token is anything else.
bool FlowID(const char *val, size_t n, int &flow);

// Get the flow id of scitag.flow in a CGI string. An empty value or an integer
// out of range is an invalid tag, with the flow id 0. Returns false if there is
// no tag: the key is absent or its value is no integer, for example 144abc.
bool getFlow(const char *cgi, int &flow);
}
#endif
