/**
 * state.hh:
 *
 * Helper class for managing the state of a single TPC request.
 */
#ifndef __XRD_TPC_STATE_HH__
#define __XRD_TPC_STATE_HH__

#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "XrdSys/XrdSysRAtomic.hh"

// Forward dec'ls
class XrdSfsFile;
class XrdHttpExtReq;
typedef void CURL;
struct curl_slist;

namespace TPC {
class Stream;

class State {
public:

    // Error codes recorded on a transfer state.  They are exposed so that the
    // TPC handler is able to tell the various failure modes apart when it
    // composes the error sent back to the client.
    enum ErrorCode {
        errNone    = 0,
        errWrite   = 1,  // Failure while writing the received data to the local file.
        errFlush   = 2,  // Failure while flushing the local file.
        errClose   = 3,  // Failure while closing the local file.
        errTimeout = 10  // The transfer did not make any progress within the timeout.
    };

    State() :
        m_push(true),
        m_recv_status_line(false),
        m_recv_all_headers(false),
        m_offset(0),
        m_start_offset(0),
        m_status_code(-1),
        m_error_code(0),
        m_content_length(-1),
        m_stream(NULL),
        m_curl(NULL),
        m_headers(NULL),
        m_is_transfer_state(true)
    {}

    /**
     * Don't use that constructor if you want to do some transfers.
     * @param curl the curl handle
     * @param tpcForwardCreds set to true if the credentials needs to be forwarded for this request, false otherwise
     * @param push set to true if this HEAD request is for a push transfer, false otherwise
     */
    State(CURL * curl, bool tpcForwardCreds):
      m_push(true),
      m_recv_status_line(false),
      m_recv_all_headers(false),
      m_offset(0),
      m_start_offset(0),
      m_status_code(-1),
      m_error_code(0),
      m_content_length(-1),
      m_push_length(-1),
      m_stream(NULL),
      m_curl(curl),
      m_headers(NULL),
      m_is_transfer_state(false),
      m_close_redirect_hop(true),
      tpcForwardCreds(tpcForwardCreds)
    {
        InstallHandlers(curl);
    }

    // Note that we are "borrowing" a reference to the curl handle;
    // it is not owned / freed by the State object.  However, we use it
    // as if there's only one handle per State.
    State (off_t start_offset, Stream &stream, CURL *curl, bool push, bool tpcForwardCreds) :
      m_push(push),
      m_recv_status_line(false),
      m_recv_all_headers(false),
      m_offset(0),
      m_start_offset(start_offset),
      m_status_code(-1),
      m_error_code(0),
      m_content_length(-1),
      m_push_length(-1),
      m_stream(&stream),
      m_curl(curl),
      m_headers(NULL),
      m_is_transfer_state(true),
      tpcForwardCreds(tpcForwardCreds)
    {
        InstallHandlers(curl);
    }

    ~State();

    void SetTransferParameters(off_t offset, size_t size);

    void SetupHeaders(XrdHttpExtReq &req);

    void SetupHeadersForHEAD(XrdHttpExtReq & req);

    // Close the connection of a redirect response while libcurl is still
    // handling it, so a pull through a redirector does not keep that socket
    // for the rest of the transfer.  When reuse_final is set, the final
    // non-3xx response clears the forbid so a later range on this handle
    // can reuse the data connection.
    void CloseRedirectHops(bool reuse_final = false) {
        m_close_redirect_hop = true;
        m_reuse_final_after_redirect = reuse_final;
    }

    off_t BytesTransferred() const {return const_cast<XrdSys::RAtomic<off_t> &>(m_offset).load();}

    void SetContentLength(const off_t content_length) { m_content_length = content_length; }

    off_t GetContentLength() const {return m_content_length;}

    const std::map<std::string, std::string> & GetReprDigest() const { return m_repr_digests; }

    int GetErrorCode() const {return m_error_code;}

    void SetErrorCode(int error_code) {m_error_code = error_code;}

    int GetStatusCode() const {return m_status_code;}

    std::string GetErrorMessage() const {return m_error_buf;}

    void SetErrorMessage(const std::string &error_msg) {m_error_buf = error_msg;}

    // Error recorded while flushing and closing the local file at the end of the
    // transfer (see Flush() and Finalize()).  It is deliberately kept apart from
    // the transfer error above: a failure to flush or close the file must not
    // hide the reason why the transfer itself failed, e.g. a libcurl error or a
    // stalled transfer.
    int GetFinalizeErrorCode() const {return m_finalize_error_code;}

    std::string GetFinalizeErrorMessage() const {return m_finalize_error_buf;}

    void ResetAfterRequest();

    CURL *GetHandle() const {return m_curl;}

    int AvailableBuffers() const;

    void DumpBuffers() const;

    // Returns true if at least one byte of the response has been received,
    // but not the entire contents of the response.
    bool BodyTransferInProgress() const {
        const off_t offset = const_cast<XrdSys::RAtomic<off_t> &>(m_offset).load();
        return offset && (offset != m_content_length);
    }

    // Duplicate the current state; all settings are copied over, but those
    // related to the transient state are reset as if from a constructor.
    State *Duplicate();

    // Move the contents of a State object.  To be replaced by a move
    // constructor once C++11 is allowed in XRootD.
    void Move (State &other);

    // Flush and finalize a transfer state.  Eventually calls close() on the underlying
    // file handle, which should hopefully synchronize the file metadata across
    // all readers (even other load-balanced servers on the same distributed file
    // system).
    //
    // Returns true on success; false otherwise.  Failures can happen, for example, if
    // not all buffers have been reordered by the underlying stream.  A failure is
    // recorded in the finalization error (GetFinalizeErrorCode()), not in the
    // transfer error.
    bool Finalize();

    // Flush the data in memory to disk, even if it may cause unaligned or short
    // writes.  Typically, only done while shutting down the transfer (note some
    // backends may be unable to handle unaligned writes unless it's the last write).
    // Returns -1 on failure, in which case the error is recorded in the
    // finalization error (GetFinalizeErrorCode()), not in the transfer error.
    int Flush();

    // Publish the description gathered by the worker that owns the curl handle.
    // An empty string means the worker has no peer yet.  GetConnectionDescription
    // then returns that string and does not call libcurl.
    void SetConnectionDescription(const std::string &desc);

    // Retrieve the description of the remote connection; is of the form:
    //   tcp:129.93.3.4:1234
    //   tcp:[2600:900:6:1301:268a:7ff:fef6:a590]:2345
    // This is meant to facilitate the monitoring via the performance markers.
    std::string GetConnectionDescription();

private:
    bool InstallHandlers(CURL *curl);

    // Record a failure that happened while flushing or closing the local file.
    // Only the first failure is kept: the ones that follow are almost always a
    // consequence of it.
    void RecordFinalizeError(int error_code, const std::string &error_msg);

    State(const State&);
    // Add back once C++11 is available
    //State(State &&) noexcept;

    // libcurl callback functions, along with the corresponding class methods.
    static size_t HeaderCB(char *buffer, size_t size, size_t nitems,
                           void *userdata);
    int Header(const std::string &header);
    static size_t WriteCB(void *buffer, size_t size, size_t nitems, void *userdata);
    ssize_t Write(char *buffer, size_t size);
    /**
    * This callback is used to give users the error message returns by the passive server of
    * the TPC PUSH
    */
    static size_t PushRespCB(void *buffer, size_t size, size_t nitems, void *userdata);
    static size_t ReadCB(void *buffer, size_t size, size_t nitems, void *userdata);
    int Read(char *buffer, size_t size);

    bool m_push;  // whether we are transferring in "push-mode"
    bool m_recv_status_line;  // whether we have received a status line in the response from the remote host.
    bool m_recv_all_headers;  // true if we have seen the end of headers.
    XrdSys::RAtomic<off_t> m_offset;  // number of bytes we have received.
    off_t m_start_offset;  // offset where we started in the file.
    int m_status_code;  // status code from HTTP response.
    int m_error_code; // error code from underlying stream operations.
    off_t m_content_length;  // value of Content-Length header, if we received one.
    off_t m_push_length; // For push transfers, the size of the file on our server.
    Stream *m_stream;  // stream corresponding to this transfer.
    CURL *m_curl;  // libcurl handle
    std::mutex m_conn_mutex;
    std::string m_conn_desc; // worker-published RemoteConnections value
    // Set once the worker owns the handle.  Empty m_conn_desc is then "no peer
    // yet", and the marker must not call curl_easy_getinfo on this handle.
    bool m_conn_from_worker{false};
    struct curl_slist *m_headers; // any headers we set as part of the libcurl request.
    std::vector<std::string> m_headers_copy; // Copies of custom headers.
    std::string m_resp_protocol;  // Response protocol in the HTTP status line.
    std::string m_error_buf;  // Any error associated with a response.
    int m_finalize_error_code = 0; // error code from flushing / closing the local file.
    std::string m_finalize_error_buf; // error message from flushing / closing the local file.
    bool m_is_transfer_state; // If set to true, this state will be used to perform some transfers
    // When set, a 3xx marks the curl handle so that hop's connection is
    // closed instead of cached.  Single-stream copies, multi-stream copies,
    // and the HEAD probe set it.
    bool m_close_redirect_hop{false};
    // Clear the forbid once the final response begins, so the data
    // connection can be reused.  Multi-stream copies set this.  The HEAD
    // probe does not: its easy-handle cache would otherwise stay open
    // until the handle is destroyed.
    bool m_reuse_final_after_redirect{false};
    bool m_forbid_for_redirect{false};
    bool tpcForwardCreds = false; // if set to true, the redirection will send user credentials to the redirection host
    std::map<std::string, std::string> m_repr_digests; // Repr-Digest values received from the passive server (PULL)
};

};

#endif
