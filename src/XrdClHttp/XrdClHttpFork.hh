//------------------------------------------------------------------------------
// This file is part of the XRootD software suite.
//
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
//
// In applying this licence, CERN does not waive the privileges and immunities
// granted to it by virtue of its status as an Intergovernmental Organization
// or submit itself to any jurisdiction.
//------------------------------------------------------------------------------

#ifndef XRDCLHTTP_FORK_HH
#define XRDCLHTTP_FORK_HH

#include <sys/types.h>
#include <unistd.h>

#include <condition_variable>
#include <new>
#include <thread>

namespace XrdClHttp {

//! Release the object of a background thread in the child of a fork.
//!
//! A thread of the parent does not exist in the child of a fork, and the
//! locks of its owner can be copies which a thread of the parent held. A join
//! then waits forever, the thread ID is not valid for a detach, and the
//! destructor of a joinable thread object ends the process. Thus, in another
//! process than the one which started the thread, make a new empty thread
//! object in the same storage: this ends the copy without its destructor.
//!
//! @param thread  the object of the thread
//! @param starter the process which started the thread, or 0
//! @return true in the child of a fork, where the caller must not stop the
//!         thread
inline bool ReleaseInForkChild(std::thread &thread, pid_t starter)
{
    if (starter == 0 || starter == getpid())
        return false;
    new (&thread) std::thread();
    return true;
}

//! Make a condition variable new in the child of a fork.
//!
//! The copy in the child counts the waiters of the threads of the parent,
//! which do not exist in the child, and the destructor of glibc waits until
//! they leave, forever. A new object in the same storage ends the copy
//! without its destructor.
inline void ResetInForkChild(std::condition_variable &cv)
{
    new (&cv) std::condition_variable();
}

} // namespace XrdClHttp

#endif // XRDCLHTTP_FORK_HH
