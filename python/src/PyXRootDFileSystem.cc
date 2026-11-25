//------------------------------------------------------------------------------
// Copyright (c) 2012-2014 by European Organization for Nuclear Research (CERN)
// Author: Justin Salmon <jsalmon@cern.ch>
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

#include "PyXRootD.hh"
#include "SyncCall.hh"
#include "PyXRootDFileSystem.hh"
#include "PyXRootDCopyProcess.hh"
#include "AsyncResponseHandler.hh"
#include "Utils.hh"

#include "XrdCl/XrdClFileSystem.hh"
#include "XrdCl/XrdClCopyProcess.hh"

#include <atomic>

namespace PyXRootD
{
  //----------------------------------------------------------------------------
  //! Copy a file
  //----------------------------------------------------------------------------
  PyObject* FileSystem::Copy( FileSystem *self, PyObject *args, PyObject *kwds )
  {
    static const char      *kwlist[] = { "source", "target", "force", NULL };
    const  char            *source, *target;
    unsigned char           force = 0;
    PyObject               *pystatus = NULL;
    CopyProcess            *copyprocess = NULL;

    if ( !PyArg_ParseTupleAndKeywords( args, kwds, "ss|b:copy",
         (char**) kwlist, &source, &target, &force ) ) return NULL;

    CopyProcessType.tp_new = PyType_GenericNew;
    if ( PyType_Ready( &CopyProcessType ) < 0 ) return NULL;

    copyprocess = (CopyProcess*)
               PyObject_CallObject( (PyObject *) &CopyProcessType, NULL );
    if ( !copyprocess ) return NULL;

    pystatus = copyprocess->AddJob( copyprocess, args, kwds );
    Py_XDECREF( pystatus );
    pystatus = copyprocess->Prepare( copyprocess, NULL, NULL );
    if ( !pystatus ) return NULL;
    if ( PyDict_GetItemString( pystatus, "ok" ) == Py_False )
    {
      PyObject *tuple = PyTuple_New(2);
      PyTuple_SetItem(tuple, 0, pystatus);
      Py_INCREF(Py_None);
      PyTuple_SetItem(tuple, 1, Py_None);
      return tuple;
    }
    Py_DECREF( pystatus );

    pystatus = copyprocess->Run( copyprocess, PyTuple_New(0), PyDict_New() );
    Py_DECREF( copyprocess );
    return pystatus;
  }

  //----------------------------------------------------------------------------
  //! Locate a file
  //----------------------------------------------------------------------------
  PyObject* FileSystem::Locate( FileSystem *self, PyObject *args, PyObject *kwds )
  {
    static const char      *kwlist[] = { "path", "flags", "timeout", "callback",
                                         NULL };
    const char             *path;
    unsigned int            flags_val =
      static_cast<unsigned int>(XrdCl::OpenFlags::None);
    time_t                  timeout  = 0;
    PyObject               *callback = NULL, *pyresponse = NULL, *pystatus = NULL;
    XrdCl::XRootDStatus     status;

    if ( !PyArg_ParseTupleAndKeywords( args, kwds, "sI|O&O:locate",
         (char**) kwlist, &path, &flags_val, ConvertTimeout, &timeout,
         &callback ) )
      return NULL;

    XrdCl::OpenFlags::Flags flags =
      static_cast<XrdCl::OpenFlags::Flags>(flags_val);

    if ( callback && callback != Py_None ) {
      XrdCl::ResponseHandler *handler = GetHandler<XrdCl::LocationInfo>( callback );
      if ( !handler ) return NULL;
      async( status = self->filesystem->Locate( path, flags, handler, timeout ) );
    }

    else {
      XrdCl::LocationInfo *response = 0;
      if( !SyncCall( [&]( XrdCl::ResponseHandler *handler ) {
            return self->filesystem->Locate( path, flags, handler, timeout ); }, status, response ) )
        return NULL;
      pyresponse = ConvertType<XrdCl::LocationInfo>( response );
      delete response;
    }

    pystatus = ConvertType<XrdCl::XRootDStatus>( &status );
    PyObject *o = ( callback && callback != Py_None ) ?
            Py_BuildValue( "O", pystatus ) :
            Py_BuildValue( "OO", pystatus, pyresponse );
    Py_DECREF( pystatus );
    Py_XDECREF( pyresponse );
    return o;
  }

  //----------------------------------------------------------------------------
  //! Locate a file, recursively locate all disk servers
  //----------------------------------------------------------------------------
  PyObject* FileSystem::DeepLocate( FileSystem *self, PyObject *args, PyObject *kwds )
  {
    static const char      *kwlist[] = { "path", "flags", "timeout", "callback",
                                         NULL };
    const char             *path;
    unsigned int            flags_val =
      static_cast<unsigned int>(XrdCl::OpenFlags::PrefName);
    time_t                  timeout  = 0;
    PyObject               *callback = NULL, *pyresponse = NULL, *pystatus = NULL;
    XrdCl::XRootDStatus     status;

    if ( !PyArg_ParseTupleAndKeywords( args, kwds, "sI|O&O:deeplocate",
         (char**) kwlist, &path, &flags_val, ConvertTimeout, &timeout,
         &callback ) )
      return NULL;

    XrdCl::OpenFlags::Flags flags =
      static_cast<XrdCl::OpenFlags::Flags>(flags_val);

    if ( callback && callback != Py_None ) {
      XrdCl::ResponseHandler *handler = GetHandler<XrdCl::LocationInfo>( callback );
      if ( !handler ) return NULL;
      async( status = self->filesystem->DeepLocate( path, flags, handler, timeout ) );
    }

    else {
      XrdCl::LocationInfo *response = 0;
      if( !SyncCall( [&]( XrdCl::ResponseHandler *handler ) {
            return self->filesystem->DeepLocate( path, flags, handler, timeout ); }, status, response ) )
        return NULL;
      pyresponse = ConvertType<XrdCl::LocationInfo>( response );
      delete response;
    }

    pystatus = ConvertType<XrdCl::XRootDStatus>( &status );
    PyObject *o = ( callback && callback != Py_None ) ?
            Py_BuildValue( "O", pystatus ) :
            Py_BuildValue( "OO", pystatus, pyresponse );
    Py_DECREF( pystatus );
    Py_XDECREF( pyresponse );
    return o;
  }

  //----------------------------------------------------------------------------
  //! Move a directory or a file
  //----------------------------------------------------------------------------
  PyObject* FileSystem::Mv( FileSystem *self, PyObject *args, PyObject *kwds )
  {
    static const char  *kwlist[] = { "source", "dest", "timeout", "callback",
                                     NULL };
    const  char        *source;
    const  char        *dest;
    time_t              timeout  = 0;
    PyObject           *callback = NULL, *pystatus = NULL;
    XrdCl::XRootDStatus status;

    if ( !PyArg_ParseTupleAndKeywords( args, kwds, "ss|O&O:mv",
         (char**) kwlist, &source, &dest, ConvertTimeout, &timeout,
         &callback ) )
      return NULL;

    if ( callback && callback != Py_None ) {
      XrdCl::ResponseHandler *handler = GetHandler<XrdCl::AnyObject>( callback );
      if ( !handler ) return NULL;
      async( status = self->filesystem->Mv( source, dest, handler, timeout ) );
    }

    else {
      if( !SyncCall( [&]( XrdCl::ResponseHandler *handler ) {
            return self->filesystem->Mv( source, dest, handler, timeout ); }, status ) )
        return NULL;
    }

    pystatus = ConvertType<XrdCl::XRootDStatus>( &status );
    PyObject *o = ( callback && callback != Py_None ) ?
            Py_BuildValue( "O", pystatus ) :
            Py_BuildValue( "ON", pystatus, Py_BuildValue( "" ) );
    Py_DECREF( pystatus );
    return o;
  }

  //----------------------------------------------------------------------------
  //! Obtain server information
  //----------------------------------------------------------------------------
  PyObject* FileSystem::Query( FileSystem *self, PyObject *args, PyObject *kwds )
  {
    static const char     *kwlist[] = { "querycode", "arg", "timeout",
                                        "callback", NULL };
    unsigned int           queryCode_val;
    const char            *arg;
    time_t                 timeout  = 0;
    PyObject              *callback = NULL, *pyresponse = NULL, *pystatus = NULL;
    XrdCl::XRootDStatus    status;
    XrdCl::Buffer          argbuffer;

    if ( !PyArg_ParseTupleAndKeywords( args, kwds, "Is|O&O:query",
         (char**) kwlist, &queryCode_val, &arg, ConvertTimeout, &timeout,
         &callback ) )
      return NULL;

    XrdCl::QueryCode::Code queryCode =
      static_cast<XrdCl::QueryCode::Code>(queryCode_val);

    argbuffer.FromString(arg);

    if ( callback && callback != Py_None ) {
      XrdCl::ResponseHandler *handler = GetHandler<XrdCl::Buffer>( callback );
      if ( !handler ) return NULL;
      async( status = self->filesystem->Query( queryCode, argbuffer, handler, timeout ) );
    }

    else {
      XrdCl::Buffer *response = 0;
      if( !SyncCall( [&]( XrdCl::ResponseHandler *handler ) {
            return self->filesystem->Query( queryCode, argbuffer, handler, timeout ); }, status, response ) )
        return NULL;
      pyresponse = ConvertType<XrdCl::Buffer>( response );
      delete response;
    }

    pystatus = ConvertType<XrdCl::XRootDStatus>( &status );
    PyObject *o = ( callback && callback != Py_None ) ?
            Py_BuildValue( "O", pystatus ) :
            Py_BuildValue( "OO", pystatus, pyresponse );
    Py_DECREF( pystatus );
    Py_XDECREF( pyresponse );
    return o;
  }

  //----------------------------------------------------------------------------
  //! Truncate a file
  //----------------------------------------------------------------------------
  PyObject* FileSystem::Truncate( FileSystem *self, PyObject *args, PyObject *kwds )
  {
    static const char  *kwlist[] = { "path", "size", "timeout", "callback", NULL };
    const  char        *path;
    uint64_t            size     = 0;
    time_t              timeout  = 0;
    PyObject           *callback = NULL, *pystatus = NULL;
    XrdCl::XRootDStatus status;

    if ( !PyArg_ParseTupleAndKeywords( args, kwds, "sK|O&O:truncate",
         (char**) kwlist, &path, &size, ConvertTimeout, &timeout, &callback ) )
      return NULL;

    if ( callback && callback != Py_None ) {
      XrdCl::ResponseHandler *handler = GetHandler<XrdCl::AnyObject>( callback );
      if ( !handler ) return NULL;
      async( status = self->filesystem->Truncate( path, size, handler, timeout ) );
    }

    else {
      if( !SyncCall( [&]( XrdCl::ResponseHandler *handler ) {
            return self->filesystem->Truncate( path, size, handler, timeout ); }, status ) )
        return NULL;
    }

    pystatus = ConvertType<XrdCl::XRootDStatus>( &status );
    PyObject *o = ( callback && callback != Py_None ) ?
            Py_BuildValue( "O", pystatus ) :
            Py_BuildValue( "ON", pystatus, Py_BuildValue( "" ) );
    Py_DECREF( pystatus );
    return o;
  }

  //----------------------------------------------------------------------------
  //! Remove a file
  //----------------------------------------------------------------------------
  PyObject* FileSystem::Rm( FileSystem *self, PyObject *args, PyObject *kwds )
  {
    static const char  *kwlist[] = { "path", "timeout", "callback", NULL };
    const  char        *path;
    time_t              timeout  = 0;
    PyObject           *callback = NULL, *pystatus = NULL;
    XrdCl::XRootDStatus status;

    if ( !PyArg_ParseTupleAndKeywords( args, kwds, "s|O&O:rm",
         (char**) kwlist, &path, ConvertTimeout, &timeout,
         &callback ) ) return NULL;

    if ( callback && callback != Py_None ) {
      XrdCl::ResponseHandler *handler = GetHandler<XrdCl::AnyObject>( callback );
      if ( !handler ) return NULL;
      async( status = self->filesystem->Rm( path, handler, timeout ) );
    }

    else {
      if( !SyncCall( [&]( XrdCl::ResponseHandler *handler ) {
            return self->filesystem->Rm( path, handler, timeout ); }, status ) )
        return NULL;
    }

    pystatus = ConvertType<XrdCl::XRootDStatus>( &status );
    PyObject *o = ( callback && callback != Py_None ) ?
            Py_BuildValue( "O", pystatus ) :
            Py_BuildValue( "ON", pystatus, Py_BuildValue( "" ) );
    Py_DECREF( pystatus );
    return o;
  }

  //----------------------------------------------------------------------------
  //! Create a directory
  //----------------------------------------------------------------------------
  PyObject* FileSystem::MkDir( FileSystem *self, PyObject *args, PyObject *kwds )
  {
    static const char       *kwlist[] = { "path", "flags", "mode", "timeout",
                                          "callback", NULL };
    const char              *path;
    unsigned int             flags_val =
      static_cast<unsigned int>(XrdCl::MkDirFlags::None);
    unsigned int             mode_val =
      static_cast<unsigned int>(XrdCl::Access::None);
    time_t                   timeout  = 0;
    PyObject                *callback = NULL, *pystatus = NULL;
    XrdCl::XRootDStatus      status;

    if ( !PyArg_ParseTupleAndKeywords( args, kwds, "s|IIO&O:mkdir",
         (char**) kwlist, &path, &flags_val, &mode_val,
         ConvertTimeout, &timeout, &callback ) )
      return NULL;

    XrdCl::MkDirFlags::Flags flags =
      static_cast<XrdCl::MkDirFlags::Flags>(flags_val);
    XrdCl::Access::Mode mode =
      static_cast<XrdCl::Access::Mode>(mode_val);

    if ( callback && callback != Py_None ) {
      XrdCl::ResponseHandler *handler = GetHandler<XrdCl::AnyObject>( callback );
      if ( !handler ) return NULL;
      async( status = self->filesystem->MkDir( path, flags, mode, handler, timeout ) );
    }

    else {
      if( !SyncCall( [&]( XrdCl::ResponseHandler *handler ) {
            return self->filesystem->MkDir( path, flags, mode, handler, timeout ); }, status ) )
        return NULL;
    }

    pystatus = ConvertType<XrdCl::XRootDStatus>( &status );
    PyObject *o = ( callback && callback != Py_None ) ?
            Py_BuildValue( "O", pystatus ) :
            Py_BuildValue( "ON", pystatus, Py_BuildValue( "" ) );
    Py_DECREF( pystatus );
    return o;
  }

  //----------------------------------------------------------------------------
  //! Remove a directory
  //----------------------------------------------------------------------------
  PyObject* FileSystem::RmDir( FileSystem *self, PyObject *args, PyObject *kwds )
  {
    static const char  *kwlist[] = { "path", "timeout", "callback", NULL };
    const  char        *path;
    time_t              timeout  = 0;
    PyObject           *callback = NULL, *pystatus = NULL;
    XrdCl::XRootDStatus status;

    if ( !PyArg_ParseTupleAndKeywords( args, kwds, "s|O&O:rmdir",
         (char**) kwlist, &path, ConvertTimeout, &timeout,
         &callback ) ) return NULL;

    if ( callback && callback != Py_None ) {
      XrdCl::ResponseHandler *handler = GetHandler<XrdCl::AnyObject>( callback );
      if ( !handler ) return NULL;
      async( status = self->filesystem->RmDir( path, handler, timeout ) );
    }

    else {
      if( !SyncCall( [&]( XrdCl::ResponseHandler *handler ) {
            return self->filesystem->RmDir( path, handler, timeout ); }, status ) )
        return NULL;
    }

    pystatus = ConvertType<XrdCl::XRootDStatus>( &status );
    PyObject *o = ( callback && callback != Py_None ) ?
            Py_BuildValue( "O", pystatus ) :
            Py_BuildValue( "ON", pystatus, Py_BuildValue( "" ) );
    Py_DECREF( pystatus );
    return o;
  }

  //----------------------------------------------------------------------------
  //! Change access mode on a directory or a file
  //----------------------------------------------------------------------------
  PyObject* FileSystem::ChMod( FileSystem *self, PyObject *args, PyObject *kwds )
  {
    static const char  *kwlist[] = { "path", "mode", "timeout", "callback", NULL };
    const  char        *path;
    unsigned int        mode_val =
      static_cast<unsigned int>(XrdCl::Access::None);
    time_t              timeout  = 0;
    PyObject           *callback = NULL, *pystatus = NULL;
    XrdCl::XRootDStatus status;

    if ( !PyArg_ParseTupleAndKeywords( args, kwds, "sI|O&O:chmod",
         (char**) kwlist, &path, &mode_val, ConvertTimeout, &timeout,
         &callback ) )
      return NULL;

    XrdCl::Access::Mode mode =
      static_cast<XrdCl::Access::Mode>(mode_val);

    if ( callback && callback != Py_None ) {
      XrdCl::ResponseHandler *handler = GetHandler<XrdCl::AnyObject>( callback );
      if ( !handler ) return NULL;
      async( status = self->filesystem->ChMod( path, mode, handler, timeout ) );
    }

    else {
      if( !SyncCall( [&]( XrdCl::ResponseHandler *handler ) {
            return self->filesystem->ChMod( path, mode, handler, timeout ); }, status ) )
        return NULL;
    }

    pystatus = ConvertType<XrdCl::XRootDStatus>( &status );
    PyObject *o = ( callback && callback != Py_None ) ?
            Py_BuildValue( "O", pystatus ) :
            Py_BuildValue( "ON", pystatus, Py_BuildValue( "" ) );
    Py_DECREF( pystatus );
    return o;
  }

  //----------------------------------------------------------------------------
  // Check if the server is alive
  //----------------------------------------------------------------------------
  PyObject* FileSystem::Ping( FileSystem *self, PyObject *args, PyObject *kwds )
  {
    static const char  *kwlist[] = { "timeout", "callback", NULL };
    time_t              timeout  = 0;
    PyObject           *callback = NULL, *pystatus = NULL;
    XrdCl::XRootDStatus status;

    if ( !PyArg_ParseTupleAndKeywords( args, kwds, "|O&O:ping",
         (char**) kwlist, ConvertTimeout, &timeout, &callback ) ) return NULL;

    if ( callback && callback != Py_None ) {
      XrdCl::ResponseHandler *handler = GetHandler<XrdCl::AnyObject>( callback );
      if ( !handler ) return NULL;
      async( status = self->filesystem->Ping( handler, timeout ) );
    }

    else {
      if( !SyncCall( [&]( XrdCl::ResponseHandler *handler ) {
            return self->filesystem->Ping( handler, timeout ); }, status ) )
        return NULL;
    }

    pystatus = ConvertType<XrdCl::XRootDStatus>( &status );
    PyObject *o = ( callback && callback != Py_None ) ?
            Py_BuildValue( "O", pystatus ) :
            Py_BuildValue( "ON", pystatus, Py_BuildValue( "" ) );
    Py_DECREF( pystatus );
    return o;
  }

  //----------------------------------------------------------------------------
  //! Obtain status information for a path
  //----------------------------------------------------------------------------
  PyObject* FileSystem::Stat( FileSystem *self, PyObject *args, PyObject *kwds )
  {
    static const char  *kwlist[] = { "path", "timeout", "callback", NULL };
    const  char        *path;
    time_t              timeout  = 0;
    PyObject           *callback = NULL, *pyresponse = NULL, *pystatus = NULL;
    XrdCl::XRootDStatus status;

    if ( !PyArg_ParseTupleAndKeywords( args, kwds, "s|O&O:stat",
         (char**) kwlist, &path, ConvertTimeout, &timeout,
         &callback ) ) return NULL;

    if ( callback && callback != Py_None ) {
      XrdCl::ResponseHandler *handler = GetHandler<XrdCl::StatInfo>( callback );
      if ( !handler ) return NULL;
      async( status = self->filesystem->Stat( path, handler, timeout ) );
    }

    else {
      XrdCl::StatInfo *response = 0;
      if( !SyncCall( [&]( XrdCl::ResponseHandler *handler ) {
            return self->filesystem->Stat( path, handler, timeout ); },
            status, response ) )
        return NULL;
      pyresponse = ConvertType<XrdCl::StatInfo>( response );
      delete response;
    }

    pystatus = ConvertType<XrdCl::XRootDStatus>( &status );
    PyObject *o = ( callback && callback != Py_None ) ?
            Py_BuildValue( "O", pystatus ) :
            Py_BuildValue( "OO", pystatus, pyresponse );
    Py_DECREF( pystatus );
    Py_XDECREF( pyresponse );
    return o;
  }

  //----------------------------------------------------------------------------
  //! Obtain status information for a Virtual File System
  //----------------------------------------------------------------------------
  PyObject* FileSystem::StatVFS( FileSystem *self, PyObject *args, PyObject *kwds )
  {
    static const char  *kwlist[] = { "path", "timeout", "callback", NULL };
    const  char        *path;
    time_t              timeout  = 0;
    PyObject           *callback = NULL, *pyresponse = NULL, *pystatus = NULL;
    XrdCl::XRootDStatus status;

    if ( !PyArg_ParseTupleAndKeywords( args, kwds, "s|O&O:statvfs",
         (char**) kwlist, &path, ConvertTimeout, &timeout,
         &callback ) ) return NULL;

    if ( callback && callback != Py_None ) {
      XrdCl::ResponseHandler *handler = GetHandler<XrdCl::StatInfoVFS>( callback );
      if ( !handler ) return NULL;
      async( status = self->filesystem->StatVFS( path, handler, timeout ) );
    }

    else {
      XrdCl::StatInfoVFS *response = 0;
      if( !SyncCall( [&]( XrdCl::ResponseHandler *handler ) {
            return self->filesystem->StatVFS( path, handler, timeout ); }, status, response ) )
        return NULL;
      pyresponse = ConvertType<XrdCl::StatInfoVFS>( response );
      delete response;
    }

    pystatus = ConvertType<XrdCl::XRootDStatus>( &status );
    PyObject *o = ( callback && callback != Py_None ) ?
            Py_BuildValue( "O", pystatus ) :
            Py_BuildValue( "OO", pystatus, pyresponse );
    Py_DECREF( pystatus );
    Py_XDECREF( pyresponse );
    return o;
  }

  //----------------------------------------------------------------------------
  //! Obtain server protocol information
  //----------------------------------------------------------------------------
  PyObject* FileSystem::Protocol( FileSystem *self, PyObject *args, PyObject *kwds )
  {
    static const char  *kwlist[] = { "timeout", "callback", NULL };
    time_t              timeout  = 0;
    PyObject           *callback = NULL, *pyresponse = NULL, *pystatus = NULL;
    XrdCl::XRootDStatus status;

    if ( !PyArg_ParseTupleAndKeywords( args, kwds, "|O&O:protocol",
         (char**) kwlist, ConvertTimeout, &timeout, &callback ) ) return NULL;

    if ( callback && callback != Py_None ) {
      XrdCl::ResponseHandler *handler = GetHandler<XrdCl::ProtocolInfo>( callback );
      if ( !handler ) return NULL;
      async( status = self->filesystem->Protocol( handler, timeout ) );
    }

    else {
      XrdCl::ProtocolInfo *response = 0;
      if( !SyncCall( [&]( XrdCl::ResponseHandler *handler ) {
            return self->filesystem->Protocol( handler, timeout ); }, status, response ) )
        return NULL;
      pyresponse = ConvertType<XrdCl::ProtocolInfo>( response );
      delete response;
    }

    pystatus = ConvertType<XrdCl::XRootDStatus>( &status );
    PyObject *o = ( callback && callback != Py_None ) ?
            Py_BuildValue( "O", pystatus ) :
            Py_BuildValue( "OO", pystatus, pyresponse );
    Py_DECREF( pystatus );
    Py_XDECREF( pyresponse );
    return o;
  }

  //----------------------------------------------------------------------------
  //! List entries of a directory
  //----------------------------------------------------------------------------
  PyObject* FileSystem::DirList( FileSystem *self, PyObject *args, PyObject *kwds )
  {
    static const char         *kwlist[] = { "path", "flags", "timeout",
                                            "callback", NULL };
    const char                *path;
    unsigned int               flags_val =
      static_cast<unsigned int>(XrdCl::DirListFlags::None);
    time_t                     timeout  = 0;
    PyObject                  *callback = NULL, *pyresponse = NULL, *pystatus = NULL;
    XrdCl::XRootDStatus        status;

    if ( !PyArg_ParseTupleAndKeywords( args, kwds, "s|IO&O:dirlist",
         (char**) kwlist, &path, &flags_val, ConvertTimeout, &timeout,
         &callback ) )
      return NULL;

    XrdCl::DirListFlags::Flags flags =
      static_cast<XrdCl::DirListFlags::Flags>(flags_val);

    if ( callback && callback != Py_None ) {
      XrdCl::ResponseHandler *handler = GetHandler<XrdCl::DirectoryList>( callback );
      if ( !handler ) return NULL;
      async( status = self->filesystem->DirList( path, flags, handler, timeout ) );
    }

    else {
      //------------------------------------------------------------------------
      // The dirlist of XrdCl can send many requests, for example a stat of
      // each entry. Thus, it runs in a thread of its own. The thread owns all
      // the objects which it uses, because it continues after a signal.
      //------------------------------------------------------------------------
      struct Listing
      {
        XrdCl::XRootDStatus   status;
        XrdCl::DirectoryList *list = nullptr;
        ~Listing() { delete list; }
      };

      auto listing = std::make_shared<Listing>();
      if( !SyncThread( [fs = self->filesystem, dir = std::string( path ),
                        flags, timeout, listing] {
            listing->status = fs->DirList( dir, flags, listing->list, timeout );
          } ) )
        return NULL;

      status     = listing->status;
      pyresponse = ConvertType<XrdCl::DirectoryList>( listing->list );
    }

    pystatus = ConvertType<XrdCl::XRootDStatus>( &status );
    PyObject *o = ( callback && callback != Py_None ) ?
            Py_BuildValue( "O", pystatus ) :
            Py_BuildValue( "OO", pystatus, pyresponse );
    Py_DECREF( pystatus );
    Py_XDECREF( pyresponse );
    return o;
  }

  //----------------------------------------------------------------------------
  //! Send info to the server (up to 1024 characters)
  //----------------------------------------------------------------------------
  PyObject* FileSystem::SendInfo( FileSystem *self, PyObject *args, PyObject *kwds )
  {
    static const char  *kwlist[] = { "info", "timeout", "callback", NULL };
    const  char        *info;
    time_t              timeout  = 0;
    PyObject           *callback = NULL, *pyresponse = NULL, *pystatus = NULL;
    XrdCl::XRootDStatus status;

    if ( !PyArg_ParseTupleAndKeywords( args, kwds, "s|O&O:sendinfo",
         (char**) kwlist, &info, ConvertTimeout, &timeout,
         &callback ) ) return NULL;

    if ( callback && callback != Py_None ) {
      XrdCl::ResponseHandler *handler = GetHandler<XrdCl::Buffer>( callback );
      if ( !handler ) return NULL;
      async( status = self->filesystem->SendInfo( info, handler, timeout ) );
    }

    else {
      XrdCl::Buffer *response = 0;
      if( !SyncCall( [&]( XrdCl::ResponseHandler *handler ) {
            return self->filesystem->SendInfo( info, handler, timeout ); }, status, response ) )
        return NULL;
      pyresponse = ConvertType<XrdCl::Buffer>( response );
      delete response;
    }

    pystatus = ConvertType<XrdCl::XRootDStatus>( &status );
    PyObject *o = ( callback && callback != Py_None ) ?
            Py_BuildValue( "O", pystatus ) :
            Py_BuildValue( "OO", pystatus, pyresponse );
    Py_DECREF( pystatus );
    Py_XDECREF( pyresponse );
    return o;
  }

  //----------------------------------------------------------------------------
  //! Prepare one or more files for access
  //----------------------------------------------------------------------------
  PyObject* FileSystem::Prepare( FileSystem *self, PyObject *args, PyObject *kwds )
  {
    static const char         *kwlist[] = { "files", "flags", "priority",
                                            "timeout", "callback", NULL };
    unsigned int               flags_val = 0;
    uint8_t                    priority = 0;
    time_t                     timeout  = 0;
    PyObject                  *pyfiles = NULL, *callback = NULL;
    PyObject                  *pyresponse = NULL, *pystatus = NULL;
    XrdCl::XRootDStatus        status;

    if ( !PyArg_ParseTupleAndKeywords( args, kwds, "OI|bO&O:prepare",
         (char**) kwlist, &pyfiles, &flags_val, &priority,
         ConvertTimeout, &timeout, &callback ) )
      return NULL;

    if ( !PyList_Check( pyfiles ) ) {
      PyErr_SetString( PyExc_TypeError, "files parameter must be a list" );
      return NULL;
    }

    std::vector<std::string> files;
    for (int i = 0; i < PyList_Size(pyfiles); ++i) {
      PyObject *item = PyList_GetItem(pyfiles, i);

      if (!PyUnicode_Check(item)) {
        PyErr_SetString(PyExc_TypeError,
          "files parameter must be a list of strings");
        return NULL;
      }

      files.emplace_back(PyUnicode_AsUTF8(item));
    }

    XrdCl::PrepareFlags::Flags flags =
      static_cast<XrdCl::PrepareFlags::Flags>(flags_val);

    if ( callback && callback != Py_None ) {
      XrdCl::ResponseHandler *handler = GetHandler<XrdCl::Buffer>( callback );
      if ( !handler ) return NULL;
      async( status = self->filesystem->Prepare( files, flags, priority,
                                                 handler, timeout ) );
    }

    else {
      XrdCl::Buffer *response = 0;
      if( !SyncCall( [&]( XrdCl::ResponseHandler *handler ) {
            return self->filesystem->Prepare( files, flags, priority, handler,
                                              timeout ); }, status, response ) )
        return NULL;
      pyresponse = ConvertType<XrdCl::Buffer>( response );
      delete response;
    }

    (void) FileSystemType; // Suppress unused variable warning

    pystatus = ConvertType<XrdCl::XRootDStatus>( &status );
    PyObject *o = ( callback && callback != Py_None ) ?
            Py_BuildValue( "O", pystatus ) :
            Py_BuildValue( "OO", pystatus, pyresponse );
    Py_DECREF( pystatus );
    Py_XDECREF( pyresponse );
    return o;
  }

  //----------------------------------------------------------------------------
  //! Get property
  //----------------------------------------------------------------------------
  PyObject* FileSystem::GetProperty( FileSystem *self,
                                     PyObject   *args,
                                     PyObject   *kwds )
  {
    static const char *kwlist[] = { "name", NULL };
    char        *name = 0;
    std::string  value;

    if ( !PyArg_ParseTupleAndKeywords( args, kwds, "s:get_property",
         (char**) kwlist, &name ) ) return NULL;

    bool status = self->filesystem->GetProperty( name, value );
    return status ? Py_BuildValue( "s", value.c_str() ) : Py_None;
  }

  //----------------------------------------------------------------------------
  //! Set property
  //----------------------------------------------------------------------------
  PyObject* FileSystem::SetProperty( FileSystem *self,
                                     PyObject   *args,
                                     PyObject   *kwds )
  {
    static const char *kwlist[] = { "name", "value", NULL };
    char *name  = 0;
    char *value = 0;

    if ( !PyArg_ParseTupleAndKeywords( args, kwds, "ss:set_property",
         (char**) kwlist, &name, &value ) ) return NULL;

    bool status = self->filesystem->SetProperty( name, value );
    return status ? Py_True : Py_False;
  }

  //----------------------------------------------------------------------------
  //! Do a remote cat
  //----------------------------------------------------------------------------
  PyObject* FileSystem::Cat( FileSystem *self,
                             PyObject   *args,
                             PyObject   *kwds )
  {
    static const char *kwlist[] = { "source" , NULL };
    const  char       *source = 0;

    if ( !PyArg_ParseTupleAndKeywords( args, kwds, "s",
         (char**) kwlist, &source ) ) Py_RETURN_NONE;

    XrdCl::CopyProcess process;
    XrdCl::PropertyList props, results;

    props.Set( "source", source );
    props.Set( "target", "stdio://-" );
    props.Set( "dynamicSource", true );

    XrdCl::XRootDStatus st = process.AddJob( props, &results );
    if( !st.IsOK() )
      return ConvertType<XrdCl::XRootDStatus>( &st );

    st = process.Prepare();
    if( !st.IsOK() )
      return ConvertType<XrdCl::XRootDStatus>( &st );

    //--------------------------------------------------------------------------
    // The copy runs in another thread, thus Python can run its signal
    // handlers. If one of them raises an exception, the copy stops.
    //--------------------------------------------------------------------------
    struct CancelHandler: public XrdCl::CopyProgressHandler
    {
      bool ShouldCancel( uint32_t ) override { return cancelled; }
      std::atomic<bool> cancelled{ false };
    } handler;

    if( !CancelThread( [&] { st = process.Run( &handler ); },
                       [&] { handler.cancelled = true; } ) )
      return NULL;

    return ConvertType<XrdCl::XRootDStatus>( &st );
  }

  //----------------------------------------------------------------------------
  //! Set Extended File Attributes
  //----------------------------------------------------------------------------
  PyObject* FileSystem::SetXAttr( FileSystem *self, PyObject *args, PyObject *kwds )
  {
    static const char  *kwlist[] = { "path", "attrs", "timeout", "callback", NULL };

    char *path = 0;
    std::vector<XrdCl::xattr_t>  attrs;
    time_t timeout = 0;
    PyObject    *callback = NULL, *pystatus    = NULL;
    PyObject    *pyattrs  = NULL,  *pyresponse = NULL;
    XrdCl::XRootDStatus status;

    if ( !PyArg_ParseTupleAndKeywords( args, kwds, "sO|O&O:set_xattr",
         (char**) kwlist, &path, &pyattrs, ConvertTimeout, &timeout,
         &callback ) )
      return NULL;

    // it should be a list
    if( !PyList_Check( pyattrs ) )
      return NULL;

    // now parse the input
    Py_ssize_t size = PyList_Size( pyattrs );
    attrs.reserve( size );
    for( ssize_t i = 0; i < size; ++i )
    {
      // get the item at respective index
      PyObject *item = PyList_GetItem( pyattrs, i );
      // make sure the item is a tuple
      if( !item || !PyTuple_Check( item ) )
        return NULL;
      // make sure the tuple size equals to 2
      if( PyTuple_Size( item ) != 2 )
        return NULL;
      // extract the attribute name from the tuple
      PyObject *py_name = PyTuple_GetItem( item, 0 );
      if( !PyUnicode_Check( py_name ) )
        return NULL;
      std::string name = PyUnicode_AsUTF8( py_name );
      // extract the attribute value from the tuple
      PyObject *py_value = PyTuple_GetItem( item, 1 );
      if( !PyUnicode_Check( py_value ) )
        return NULL;
      std::string value = PyUnicode_AsUTF8( py_value );
      // update the C++ list of xattrs
      attrs.push_back( XrdCl::xattr_t( name, value ) );
    }

    if ( callback && callback != Py_None ) {
      XrdCl::ResponseHandler *handler = GetHandler<std::vector<XrdCl::XAttrStatus>>( callback );
      if ( !handler ) return NULL;
      async( status = self->filesystem->SetXAttr( path, attrs, handler, timeout ) );
    }

    else {
      std::vector<XrdCl::XAttrStatus> *result = 0;
      if( !SyncCall( [&]( XrdCl::ResponseHandler *handler ) {
            return self->filesystem->SetXAttr( path, attrs, handler, timeout ); }, status, result ) )
        return NULL;
      std::unique_ptr<std::vector<XrdCl::XAttrStatus>> owner(
          result ? result : new std::vector<XrdCl::XAttrStatus>() );
      pyresponse = ConvertType( owner.get() );
    }

    pystatus = ConvertType<XrdCl::XRootDStatus>( &status );
    PyObject *o = ( callback && callback != Py_None ) ?
            Py_BuildValue( "O", pystatus ) :
            Py_BuildValue( "OO", pystatus, pyresponse );
    Py_DECREF( pystatus );
    Py_XDECREF( pyresponse );
    return o;
  }

  //----------------------------------------------------------------------------
  //! Get Extended File Attributes
  //----------------------------------------------------------------------------
  PyObject* FileSystem::GetXAttr( FileSystem *self, PyObject *args, PyObject *kwds )
  {
    static const char  *kwlist[] = { "path", "attrs", "timeout", "callback", NULL };

    char *path = 0;
    std::vector<std::string>  attrs;
    time_t timeout = 0;
    PyObject    *callback = NULL, *pystatus    = NULL;
    PyObject    *pyattrs  = NULL,  *pyresponse = NULL;
    XrdCl::XRootDStatus status;

    if ( !PyArg_ParseTupleAndKeywords( args, kwds, "sO|O&O:set_xattr",
         (char**) kwlist, &path, &pyattrs, ConvertTimeout, &timeout,
         &callback ) )
      return NULL;

    // it should be a list
    if( !PyList_Check( pyattrs ) )
      return NULL;

    // now parse the input
    Py_ssize_t size = PyList_Size( pyattrs );
    attrs.reserve( size );
    for( ssize_t i = 0; i < size; ++i )
    {
      // get the item at respective index
      PyObject *item = PyList_GetItem( pyattrs, i );
      // make sure the item is a string
      if( !item || !PyUnicode_Check( item ) )
        return NULL;
      std::string name = PyUnicode_AsUTF8( item );
      // update the C++ list of xattrs
      attrs.push_back( name );
    }

    if ( callback && callback != Py_None ) {
      XrdCl::ResponseHandler *handler = GetHandler<std::vector<XrdCl::XAttr>>( callback );
      if ( !handler ) return NULL;
      async( status = self->filesystem->GetXAttr( path, attrs, handler, timeout ) );
    }

    else {
      std::vector<XrdCl::XAttr> *result = 0;
      if( !SyncCall( [&]( XrdCl::ResponseHandler *handler ) {
            return self->filesystem->GetXAttr( path, attrs, handler, timeout ); }, status, result ) )
        return NULL;
      std::unique_ptr<std::vector<XrdCl::XAttr>> owner(
          result ? result : new std::vector<XrdCl::XAttr>() );
      pyresponse = ConvertType( owner.get() );
    }

    pystatus = ConvertType<XrdCl::XRootDStatus>( &status );
    PyObject *o = ( callback && callback != Py_None ) ?
            Py_BuildValue( "O", pystatus ) :
            Py_BuildValue( "OO", pystatus, pyresponse );
    Py_DECREF( pystatus );
    Py_XDECREF( pyresponse );
    return o;
  }

  //----------------------------------------------------------------------------
  //! Delete Extended File Attributes
  //----------------------------------------------------------------------------
  PyObject* FileSystem::DelXAttr( FileSystem *self, PyObject *args, PyObject *kwds )
  {
    static const char  *kwlist[] = { "path", "attrs", "timeout", "callback", NULL };

    char *path = 0;
    std::vector<std::string>  attrs;
    time_t timeout = 0;
    PyObject    *callback = NULL, *pystatus    = NULL;
    PyObject    *pyattrs  = NULL,  *pyresponse = NULL;
    XrdCl::XRootDStatus status;

    if ( !PyArg_ParseTupleAndKeywords( args, kwds, "sO|O&O:set_xattr",
         (char**) kwlist, &path, &pyattrs, ConvertTimeout, &timeout,
         &callback ) )
      return NULL;

    // it should be a list
    if( !PyList_Check( pyattrs ) )
      return NULL;

    // now parse the input
    Py_ssize_t size = PyList_Size( pyattrs );
    attrs.reserve( size );
    for( ssize_t i = 0; i < size; ++i )
    {
      // get the item at respective index
      PyObject *item = PyList_GetItem( pyattrs, i );
      // make sure the item is a string
      if( !item || !PyUnicode_Check( item ) )
        return NULL;
      std::string name = PyUnicode_AsUTF8( item );
      // update the C++ list of xattrs
      attrs.push_back( name );
    }

    if ( callback && callback != Py_None ) {
      XrdCl::ResponseHandler *handler = GetHandler<std::vector<XrdCl::XAttrStatus>>( callback );
      if ( !handler ) return NULL;
      async( status = self->filesystem->DelXAttr( path, attrs, handler, timeout ) );
    }

    else {
      std::vector<XrdCl::XAttrStatus> *result = 0;
      if( !SyncCall( [&]( XrdCl::ResponseHandler *handler ) {
            return self->filesystem->DelXAttr( path, attrs, handler, timeout ); }, status, result ) )
        return NULL;
      std::unique_ptr<std::vector<XrdCl::XAttrStatus>> owner(
          result ? result : new std::vector<XrdCl::XAttrStatus>() );
      pyresponse = ConvertType( owner.get() );
    }

    pystatus = ConvertType<XrdCl::XRootDStatus>( &status );
    PyObject *o = ( callback && callback != Py_None ) ?
            Py_BuildValue( "O", pystatus ) :
            Py_BuildValue( "OO", pystatus, pyresponse );
    Py_DECREF( pystatus );
    Py_XDECREF( pyresponse );
    return o;
  }

  //----------------------------------------------------------------------------
  //! List Extended File Attributes
  //----------------------------------------------------------------------------
  PyObject* FileSystem::ListXAttr( FileSystem *self, PyObject *args, PyObject *kwds )
  {
    static const char  *kwlist[] = { "path", "timeout", "callback", NULL };

    char *path = 0;
    time_t timeout = 0;
    PyObject    *callback = NULL, *pystatus = NULL, *pyresponse = NULL;
    XrdCl::XRootDStatus status;

    if ( !PyArg_ParseTupleAndKeywords( args, kwds, "s|O&O:set_xattr",
         (char**) kwlist, &path, ConvertTimeout, &timeout,
         &callback ) ) return NULL;

    if ( callback && callback != Py_None ) {
      XrdCl::ResponseHandler *handler = GetHandler<std::vector<XrdCl::XAttr>>( callback );
      if ( !handler ) return NULL;
      async( status = self->filesystem->ListXAttr( path, handler, timeout ) );
    }

    else {
      std::vector<XrdCl::XAttr> *result = 0;
      if( !SyncCall( [&]( XrdCl::ResponseHandler *handler ) {
            return self->filesystem->ListXAttr( path, handler, timeout ); }, status, result ) )
        return NULL;
      std::unique_ptr<std::vector<XrdCl::XAttr>> owner(
          result ? result : new std::vector<XrdCl::XAttr>() );
      pyresponse = ConvertType( owner.get() );
    }

    pystatus = ConvertType<XrdCl::XRootDStatus>( &status );
    PyObject *o = ( callback && callback != Py_None ) ?
            Py_BuildValue( "O", pystatus ) :
            Py_BuildValue( "OO", pystatus, pyresponse );
    Py_DECREF( pystatus );
    Py_XDECREF( pyresponse );
    return o;
  }
}
