/******************************************************************************/
/*                                                                            */
/*                   X r d S e c E n t i t y X t r a . h h                    */
/*                                                                            */
/* (c) 2020 by the Board of Trustees of the Leland Stanford, Jr., University  */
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

#include "XrdSec/XrdSecAttr.hh"
#include "XrdSec/XrdSecEntity.hh"
#include "XrdSec/XrdSecEntityXtra.hh"

/******************************************************************************/
/*                             R e s e t X t r a                              */
/******************************************************************************/
  
void XrdSecEntityXtra::Reset()
{
   XrdSysMutexHelper mHelp(xMutex);

// Cleanup the key-value map
//
   attrMap.clear();
   loginMap.clear();
   loginSet = false;

// Run through attribute objects, deleting each one
//
   std::vector<XrdSecAttr*>::iterator it;
   for (it = attrVec.begin(); it != attrVec.end(); it++)
       {(*it)->Delete();}

// Now clear the whole vector
//
   attrVec.clear();
}

/******************************************************************************/
/*                     R e q u e s t   I d e n t i t y                        */
/******************************************************************************/

namespace
{
// The attributes of the identity that a token module maps for one request
//
const char *const requestKeys[] = {"request.name", "token.subject", "token.issuer"};
}

void XrdSecEntityXtra::SaveLogin()
{
   loginMap.clear();
   for (const char *key : requestKeys)
       {auto it = attrMap.find(key);
        if (it != attrMap.end()) loginMap[key] = it->second;
       }
   loginSet = true;
}

/******************************************************************************/
/*                     S a v e L o g i n I d e n t i t y                      */
/******************************************************************************/

void XrdSecEntityXtra::SaveLoginIdentity(const XrdSecEntity &entity)
{
// The attribute store of an entity is always an XrdSecEntityXtra
//
   auto *xtra = static_cast<XrdSecEntityXtra *>(entity.eaAPI);
   if (!xtra) return;

   XrdSysMutexHelper mHelp(xtra->xMutex);
   xtra->SaveLogin();
}

/******************************************************************************/
/*                  R e s e t R e q u e s t I d e n t i t y                   */
/******************************************************************************/

void XrdSecEntityXtra::ResetRequestIdentity(const XrdSecEntity &entity)
{
// The attribute store of an entity is always an XrdSecEntityXtra
//
   auto *xtra = static_cast<XrdSecEntityXtra *>(entity.eaAPI);
   if (!xtra) return;

// Without a saved login identity, the attributes now are the login values.
// This is correct only before the first authorization, as at the start of
// the first request.
//
   XrdSysMutexHelper mHelp(xtra->xMutex);
   if (!xtra->loginSet) {xtra->SaveLogin(); return;}

   for (const char *key : requestKeys)
       {auto it = xtra->loginMap.find(key);
        if (it != xtra->loginMap.end()) xtra->attrMap[key] = it->second;
           else xtra->attrMap.erase(key);
       }
}
