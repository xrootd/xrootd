//------------------------------------------------------------------------------
// Copyright (c) 2026 by European Organization for Nuclear Research (CERN)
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

#ifndef PYXROOTD_SYNCCALL_HH_
#define PYXROOTD_SYNCCALL_HH_

//------------------------------------------------------------------------------
// The synchronous calls of the bindings. Python runs its signal handlers only
// in the main thread, and only between Python instructions. A synchronous
// call of XrdCl can wait for a long time, for example for a server which does
// not answer. During this wait, Python cannot raise KeyboardInterrupt.
//
// Thus, the bindings send the asynchronous request, and wait for the answer
// in steps of 100 ms, with the global interpreter lock released. Between the
// steps, the main thread runs the signal handlers of Python. If a handler
// raises an exception, the call stops its wait and returns NULL to Python.
// The request continues, and the client deletes its answer when it arrives.
//------------------------------------------------------------------------------

#include "PyXRootD.hh"
#include "XrdCl/XrdClXRootDResponses.hh"

#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace PyXRootD
{
  //----------------------------------------------------------------------------
  //! Buffers which the client reads or writes until the answer arrives
  //----------------------------------------------------------------------------
  using Buffers = std::vector<std::unique_ptr<char[]>>;

  //----------------------------------------------------------------------------
  //! The state of a request, which the waiting thread and the client share.
  //! The last of the two deletes the state.
  //----------------------------------------------------------------------------
  struct SyncResult
  {
    std::mutex               mutex;
    std::condition_variable  cond;
    bool                     done     = false;
    XrdCl::XRootDStatus     *status   = nullptr;
    XrdCl::AnyObject        *response = nullptr;
    Buffers                  buffers;

    ~SyncResult()
    {
      delete status;
      delete response;
    }
  };

  //----------------------------------------------------------------------------
  //! Wait until the request is done. Return false if a signal handler of
  //! Python raised an exception. The caller holds the interpreter lock.
  //----------------------------------------------------------------------------
  inline bool WaitForSignals( SyncResult &result )
  {
    while( true )
    {
      bool done;
      Py_BEGIN_ALLOW_THREADS
      {
        std::unique_lock<std::mutex> lock( result.mutex );
        done = result.cond.wait_for( lock, std::chrono::milliseconds( 100 ),
                                     [&]{ return result.done; } );
      }
      Py_END_ALLOW_THREADS
      if( done ) return true;
      if( PyErr_CheckSignals() < 0 ) return false;
    }
  }

  //----------------------------------------------------------------------------
  //! The handler of the request, which deletes itself after the answer
  //----------------------------------------------------------------------------
  class SyncHandler: public XrdCl::ResponseHandler
  {
    public:
      SyncHandler( std::shared_ptr<SyncResult> result ):
        result( std::move( result ) ) {}

      void HandleResponse( XrdCl::XRootDStatus *status,
                           XrdCl::AnyObject    *response ) override
      {
        {
          std::lock_guard<std::mutex> lock( result->mutex );
          result->status   = status;
          result->response = response;
          result->done     = true;
        }
        result->cond.notify_all();
        delete this;
      }

    private:
      std::shared_ptr<SyncResult> result;
  };

  //----------------------------------------------------------------------------
  //! Send the request with call(handler), and wait for the answer. The
  //! result is nullptr if a signal handler raised an exception. Else, status
  //! is the status of the request. The client uses the buffers until the
  //! answer arrives; the call gives them back to the caller after the answer.
  //----------------------------------------------------------------------------
  template<typename Call>
  std::shared_ptr<SyncResult> SendAndWait( Call                &&call,
                                           XrdCl::XRootDStatus  &status,
                                           Buffers              &buffers )
  {
    auto result     = std::make_shared<SyncResult>();
    result->buffers = std::move( buffers );
    auto *handler   = new SyncHandler( result );

    Py_BEGIN_ALLOW_THREADS
    status = call( handler );
    Py_END_ALLOW_THREADS

    //--------------------------------------------------------------------------
    // The client calls the handler only when it accepts the request. It does
    // not call it for a request which it did already, the close of a closed
    // file. This is the same rule as in the synchronous calls of XrdCl.
    //--------------------------------------------------------------------------
    if( !status.IsOK() || status.code == XrdCl::suAlreadyDone )
    {
      delete handler;
      buffers = std::move( result->buffers );
      return result;
    }

    if( !WaitForSignals( *result ) )
      return nullptr;

    status  = *result->status;
    buffers = std::move( result->buffers );
    return result;
  }

  //----------------------------------------------------------------------------
  //! A synchronous call without a response, as XrdCl::MessageUtils::
  //! WaitForStatus(). Return false if a signal handler raised an exception.
  //----------------------------------------------------------------------------
  template<typename Call>
  bool SyncCall( Call &&call, XrdCl::XRootDStatus &status )
  {
    Buffers buffers;
    return SendAndWait( std::forward<Call>( call ), status, buffers ) != nullptr;
  }

  template<typename Call>
  bool SyncCall( Call &&call, XrdCl::XRootDStatus &status, Buffers &buffers )
  {
    return SendAndWait( std::forward<Call>( call ), status, buffers ) != nullptr;
  }

  //----------------------------------------------------------------------------
  //! A synchronous call with a response, as XrdCl::MessageUtils::
  //! WaitForResponse(). The caller owns the response. Return false if a
  //! signal handler raised an exception.
  //----------------------------------------------------------------------------
  template<typename Call, typename Type>
  bool SyncCall( Call &&call, XrdCl::XRootDStatus &status, Type *&response,
                 Buffers &buffers )
  {
    auto result = SendAndWait( std::forward<Call>( call ), status, buffers );
    if( !result ) return false;

    if( !status.IsOK() || !result->status ) return true;

    if( result->response )
    {
      result->response->Get( response );
      result->response->Set( (int*) nullptr );
    }

    if( !response )
      status = XrdCl::XRootDStatus( XrdCl::stError, XrdCl::errInternal );
    return true;
  }

  template<typename Call, typename Type>
  bool SyncCall( Call &&call, XrdCl::XRootDStatus &status, Type *&response )
  {
    Buffers buffers;
    return SyncCall( std::forward<Call>( call ), status, response, buffers );
  }

  //----------------------------------------------------------------------------
  //! Run work() in a new thread, and wait for its end. This is for the
  //! synchronous calls of XrdCl which send more than one request. The work
  //! must own all the objects which it uses, because it continues when a
  //! signal handler raises an exception. Return false in that case.
  //----------------------------------------------------------------------------
  template<typename Work>
  bool SyncThread( Work &&work )
  {
    auto result  = std::make_shared<SyncResult>();
    auto shared  = std::make_shared<std::decay_t<Work>>( std::forward<Work>( work ) );
    bool started = true;

    Py_BEGIN_ALLOW_THREADS
    try
    {
      std::thread( [result, shared] {
        (*shared)();
        {
          std::lock_guard<std::mutex> lock( result->mutex );
          result->done = true;
        }
        result->cond.notify_all();
      } ).detach();
    }
    //--------------------------------------------------------------------------
    // Without a new thread, do the work in this thread, without signals
    //--------------------------------------------------------------------------
    catch( const std::system_error& )
    {
      started = false;
      (*shared)();
    }
    Py_END_ALLOW_THREADS

    return !started || WaitForSignals( *result );
  }

  //----------------------------------------------------------------------------
  //! Run work() in a new thread, and wait for its end. This is for work which
  //! uses objects of the caller, and which can stop early. If a signal handler
  //! raises an exception, call cancel(), and wait for the end of the work.
  //! Then return false, with the first exception of the handlers set.
  //----------------------------------------------------------------------------
  template<typename Work, typename Cancel>
  bool CancelThread( Work &&work, Cancel &&cancel )
  {
    SyncResult  result;
    std::thread runner;
    bool        started = true;

    Py_BEGIN_ALLOW_THREADS
    try
    {
      runner = std::thread( [&] {
        work();
        {
          std::lock_guard<std::mutex> lock( result.mutex );
          result.done = true;
        }
        result.cond.notify_all();
      } );
    }
    catch( const std::system_error& )
    {
      started = false;
      work();
    }
    Py_END_ALLOW_THREADS

    if( !started ) return true;

    PyObject *type = nullptr, *value = nullptr, *traceback = nullptr;
    while( !WaitForSignals( result ) )
    {
      if( type )
      {
        PyErr_Clear();
        continue;
      }
      PyErr_Fetch( &type, &value, &traceback );
      cancel();
    }

    Py_BEGIN_ALLOW_THREADS
    runner.join();
    Py_END_ALLOW_THREADS

    if( !type ) return true;
    PyErr_Restore( type, value, traceback );
    return false;
  }
}

#endif
