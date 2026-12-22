/******************************************************************************/
/* Copyright (C) 2025, Pelican Project, Morgridge Institute for Research      */
/*                                                                            */
/* This file is part of the XrdClHttp client plugin for XRootD.               */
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
/* The copyright holder's institutional names and contributor's names may not */
/* be used to endorse or promote products derived from this software without  */
/* specific prior written permission of the institution or contributor.       */
/******************************************************************************/

#include "XrdClHttpFile.hh"
#include "XrdClHttpFork.hh"
#include "XrdClHttpOps.hh"
#include "XrdClHttpOptionsCache.hh"
#include "XrdClHttpUtil.hh"
#include "XrdClHttpWorker.hh"

#include <XProtocol/XProtocol.hh>
#include <XrdCl/XrdClDefaultEnv.hh>
#include <XrdCl/XrdClLog.hh>
#include <XrdCl/XrdClURL.hh>
#include <XrdCl/XrdClUtils.hh>
#include <XrdCl/XrdClXRootDResponses.hh>
#include <XrdCks/XrdCksData.hh>
#include <XrdOuc/XrdOucBearerToken.hh>
#include <XrdOuc/XrdOucCRC.hh>
#include <XrdOuc/XrdOucPrivateUtils.hh>
#include <XrdSys/XrdSysPageSize.hh>
#include <XrdVersion.hh>

#include <curl/curl.h>
#include <openssl/bio.h>
#include <openssl/evp.h>

#include <fcntl.h>
#ifdef __APPLE__
#include <pthread.h>
#else
#include <sys/syscall.h>
#include <sys/types.h>
#endif
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <sstream>
#include <stdexcept>
#include <system_error>
#include <utility>

using namespace XrdClHttp;

thread_local std::vector<CURL*> HandlerQueue::m_handles;
std::atomic<unsigned> CurlWorker::m_maintenance_period = 5;
std::vector<std::unique_ptr<XrdClHttp::CurlWorker>> CurlWorker::m_workers;
std::mutex CurlWorker::m_workers_mutex;

// Performance statistics for the worker
std::atomic<uint64_t> CurlWorker::m_conncall_errors = 0;
std::atomic<uint64_t> CurlWorker::m_conncall_req = 0;
std::atomic<uint64_t> CurlWorker::m_conncall_success = 0;
std::atomic<uint64_t> CurlWorker::m_conncall_timeout = 0;
decltype(CurlWorker::m_ops) CurlWorker::m_ops = {};
std::vector<std::atomic<std::chrono::system_clock::rep>*> CurlWorker::m_workers_last_completed_cycle;
std::vector<std::atomic<std::chrono::system_clock::rep>*> CurlWorker::m_workers_oldest_op;
std::mutex CurlWorker::m_worker_stats_mutex;

// Performance statistics for the queue
std::atomic<uint64_t> HandlerQueue::m_ops_consumed = 0; // Count of operations consumed from the queue.
std::atomic<uint64_t> HandlerQueue::m_ops_produced = 0; // Count of operations added to the queue.
std::atomic<uint64_t> HandlerQueue::m_ops_rejected = 0; // Count of operations rejected by the queue.

// shutdown + init trigger, must be last of the static members
CurlWorker::initcontrol CurlWorker::m_initcontrol;

struct WaitingForBroker {
    CURL *curl{nullptr};
    time_t expiry{0};
};

namespace {

pid_t getthreadid() {
#if   defined(__APPLE__)
    uint64_t pth_threadid;
    pthread_threadid_np(pthread_self(), &pth_threadid);
    return pth_threadid;
#elif defined(__linux__)
    // NOTE: glibc 2.30 finally provides a gettid() wrapper; however,
    // we currently support RHEL 8, which is based on glibc 2.28.  Until
    // we drop that platform, it's easier to do the syscall directly on Linux
    // instead of additional ifdef calls.
    return syscall(SYS_gettid);
#else
   return getpid();
#endif
}

}

namespace {

// The month of an HTTP date, from 0 for "Jan" to 11 for "Dec", or -1
int
HttpDateMonth(const char *name)
{
    static const char months[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
    for (int i = 0; i < 12; i++) {
        if (!strncmp(name, months + 3 * i, 3) && name[3] == '\0') {
            return i;
        }
    }
    return -1;
}

}

// The three formats of RFC 7231, section 7.1.1.1. The names of the days and
// the months are in English, thus the parse does not use strptime(), whose
// %a and %b depend on the locale of the program:
//
//   IMF-fixdate  Sun, 06 Nov 1994 08:49:37 GMT
//   RFC 850      Sunday, 06-Nov-94 08:49:37 GMT
//   asctime      Sun Nov  6 08:49:37 1994
bool
XrdClHttp::ParseHttpDate(const char *text, time_t &result)
{
    if (!text) {
        return false;
    }

    char month[4] = {};
    int day, year, hour, min, sec;
    if (sscanf(text, "%*[A-Za-z], %d %3[A-Za-z] %d %d:%d:%d",
               &day, month, &year, &hour, &min, &sec) != 6 &&
        sscanf(text, "%*[A-Za-z], %d-%3[A-Za-z]-%d %d:%d:%d",
               &day, month, &year, &hour, &min, &sec) != 6 &&
        sscanf(text, "%*[A-Za-z] %3[A-Za-z] %d %d:%d:%d %d",
               month, &day, &hour, &min, &sec, &year) != 6) {
        return false;
    }

    // RFC 850 has a year of two digits
    if (year >= 0 && year < 100) {
        year += year < 70 ? 2000 : 1900;
    }

    struct tm tm{};
    tm.tm_mon = HttpDateMonth(month);
    if (tm.tm_mon < 0 || day < 1 || day > 31 || year < 1900 || hour < 0 ||
        hour > 23 || min < 0 || min > 59 || sec < 0 || sec > 60) {
        return false;
    }
    tm.tm_mday = day;
    tm.tm_year = year - 1900;
    tm.tm_hour = hour;
    tm.tm_min = min;
    tm.tm_sec = sec;
    result = timegm(&tm);
    return true;
}

bool XrdClHttp::HTTPStatusIsError(unsigned status) {
     return (status < 100) || (status >= 400);
}

std::string XrdClHttp::GetBearerToken(XrdCl::Log *logger)
{
    auto warn = [logger](const XrdOucBearerToken::Result& result) {
        if (logger && result.status == XrdOucBearerToken::Status::Error)
            logger->Warning(kLogXrdClHttp, "%s", result.Failure().c_str());
    };

    if (auto env = XrdCl::DefaultEnv::GetEnv()) {
        std::string configured;
        if (env->GetString("BearerToken", configured)) {
            auto parsed = XrdOucBearerToken::FromEnvValue(configured.c_str());
            if (parsed.status == XrdOucBearerToken::Status::Found) {
                if (logger)
                    logger->Debug(kLogXrdClHttp, "BearerToken already set");
                return parsed.token;
            }
            if (parsed.status == XrdOucBearerToken::Status::Error) {
                parsed.entry = "BearerToken";
                warn(parsed);
                return {};
            }
        }
    }

    auto result = XrdOucBearerToken::Discover();
    if (result.status == XrdOucBearerToken::Status::Found) {
        if (logger)
            logger->Debug(kLogXrdClHttp, "Bearer token found at %s",
                          result.entry.c_str());
        return result.token;
    }

    warn(result);
    return {};
}

bool XrdClHttp::ShouldUseBearerToken(const std::string &protocols,
                                     bool hasX509Credential,
                                     bool hasBearerToken)
{
    if(protocols.empty()) return hasBearerToken;

    std::vector<std::string> requested;
    XrdCl::Utils::splitString(requested, protocols, ",");
    for(auto protocol : requested)
    {
        XrdCl::Utils::Trim(protocol);
        std::transform(protocol.begin(), protocol.end(), protocol.begin(),
            [](unsigned char c) { return std::tolower(c); });
        if(protocol == "gsi" && hasX509Credential) return false;
        if(protocol == "ztn" && hasBearerToken) return true;
    }
    return false;
}

void XrdClHttp::InjectBearerToken(
    const XrdCl::URL &url,
    std::vector<std::pair<std::string, std::string>> &headers,
    XrdCl::Log *logger)
{
    if(url.GetParams().count("authz")) return;
    for(const auto &header : headers)
    {
        if(header.first == "Authorization") return;
    }

    const std::string token = GetBearerToken(logger);
    if(token.empty()) return;

    bool hasX509Credential = false;
    auto env = XrdCl::DefaultEnv::GetEnv();
    if(env)
    {
        int disableX509 = 0;
        std::string certificate;
        hasX509Credential =
            env->GetInt("HttpDisableX509", disableX509)
            && !disableX509
            && env->GetString("HttpClientCertFile", certificate)
            && !certificate.empty();
    }

    const char *configuredProtocols = std::getenv("XrdSecPROTOCOL");
    if(!ShouldUseBearerToken(configuredProtocols ? configuredProtocols : "",
                             hasX509Credential, true))
    {
        return;
    }

    if(logger)
    {
        logger->Debug(kLogXrdClHttp,
                      "Injecting bearer token for %s",
                      url.GetURL().c_str());
    }
    headers.emplace_back("Authorization", "Bearer " + token);
}

std::pair<uint16_t, uint32_t> XrdClHttp::HTTPStatusConvert(unsigned status) {
    switch (status) {
        case 400: // Bad Request
            return std::make_pair(XrdCl::errErrorResponse, kXR_InvalidRequest);
        case 401: // Unauthorized (needs authentication)
            return std::make_pair(XrdCl::errErrorResponse, kXR_NotAuthorized);
        case 402: // Payment Required
        case 403: // Forbidden (failed authorization)
            return std::make_pair(XrdCl::errErrorResponse, kXR_NotAuthorized);
        case 404:
            return std::make_pair(XrdCl::errErrorResponse, kXR_NotFound);
        case 405: // Method not allowed
            return std::make_pair(XrdCl::errErrorResponse, kXR_Unsupported);
        case 406: // Not acceptable
            return std::make_pair(XrdCl::errErrorResponse, kXR_InvalidRequest);
        case 407: // Proxy Authentication Required
            return std::make_pair(XrdCl::errErrorResponse, kXR_NotAuthorized);
        case 408: // Request timeout
            return std::make_pair(XrdCl::errErrorResponse, kXR_ReqTimedOut);
        case 409: // Conflict
            return std::make_pair(XrdCl::errErrorResponse, kXR_Conflict);
        case 410: // Gone
            return std::make_pair(XrdCl::errErrorResponse, kXR_NotFound);
        case 411: // Length required
        case 412: // Precondition failed
        case 413: // Payload too large
        case 414: // URI too long
        case 415: // Unsupported Media Type
        case 416: // Range Not Satisfiable
        case 417: // Expectation Failed
        case 418: // I'm a teapot
	        return std::make_pair(XrdCl::errErrorResponse, kXR_InvalidRequest);
        case 421: // Misdirected Request
        case 422: // Unprocessable Content
            return std::make_pair(XrdCl::errErrorResponse, kXR_InvalidRequest);
        case 423: // Locked
            return std::make_pair(XrdCl::errErrorResponse, kXR_FileLocked);
        case 424: // Failed Dependency
        case 425: // Too Early
        case 426: // Upgrade Required
        case 428: // Precondition Required
            return std::make_pair(XrdCl::errErrorResponse, kXR_InvalidRequest);
        case 429: // Too Many Requests
            return std::make_pair(XrdCl::errErrorResponse, kXR_Overloaded);
        case 431: // Request Header Fields Too Large
            return std::make_pair(XrdCl::errErrorResponse, kXR_InvalidRequest);
        case 451: // Unavailable For Legal Reasons
            return std::make_pair(XrdCl::errErrorResponse, kXR_Impossible);
        case 500: // Internal Server Error
            return std::make_pair(XrdCl::errErrorResponse, kXR_ServerError);
        case 501: // Not Implemented
            return std::make_pair(XrdCl::errErrorResponse, kXR_Unsupported);
        case 502: // Bad Gateway
            return std::make_pair(XrdCl::errErrorResponse, kXR_ServerError);
        case 503: // Service Unavailable
            return std::make_pair(XrdCl::errErrorResponse, kXR_Overloaded);
        case 504: // Gateway Timeout
            return std::make_pair(XrdCl::errErrorResponse, kXR_ReqTimedOut);
        case 507: // Insufficient Storage
            return std::make_pair(XrdCl::errErrorResponse, kXR_overQuota);
        case 508: // Loop Detected
        case 510: // Not Extended
        case 511: // Network Authentication Required
            return std::make_pair(XrdCl::errErrorResponse, kXR_ServerError);
    }
    return std::make_pair(XrdCl::errUnknown, status);
}

std::pair<uint16_t, uint32_t> CurlCodeConvert(CURLcode res) {
    switch (res) {
        case CURLE_OK:
            return std::make_pair(XrdCl::errNone, 0);
        case CURLE_COULDNT_RESOLVE_PROXY:
        case CURLE_COULDNT_RESOLVE_HOST:
            return std::make_pair(XrdCl::errInvalidAddr, 0);
        case CURLE_LOGIN_DENIED:
        // Commented-out cases are for platforms (RHEL7) where the error
        // codes are undefined.
        //case CURLE_AUTH_ERROR:
        //case CURLE_SSL_CLIENTCERT:
        case CURLE_REMOTE_ACCESS_DENIED:
            return std::make_pair(XrdCl::errLoginFailed, EACCES);
        case CURLE_SSL_CONNECT_ERROR:
        case CURLE_SSL_ENGINE_NOTFOUND:
        case CURLE_SSL_ENGINE_SETFAILED:
        case CURLE_SSL_CERTPROBLEM:
        case CURLE_SSL_CIPHER:
        case 51: // In old curl versions, this is CURLE_PEER_FAILED_VERIFICATION; that constant was changed to be 60 / CURLE_SSL_CACERT
        case CURLE_SSL_SHUTDOWN_FAILED:
        case CURLE_SSL_CRL_BADFILE:
        case CURLE_SSL_ISSUER_ERROR:
        case CURLE_SSL_CACERT: // value is 60; merged with CURLE_PEER_FAILED_VERIFICATION
        //case CURLE_SSL_PINNEDPUBKEYNOTMATCH:
        //case CURLE_SSL_INVALIDCERTSTATUS:
            return std::make_pair(XrdCl::errTlsError, 0);
        case CURLE_SEND_ERROR:
        case CURLE_RECV_ERROR:
            return std::make_pair(XrdCl::errSocketError, EIO);
        case CURLE_COULDNT_CONNECT:
        case CURLE_GOT_NOTHING:
            return std::make_pair(XrdCl::errConnectionError, ECONNREFUSED);
        case CURLE_OPERATION_TIMEDOUT:
#ifdef HAVE_XPROTOCOL_TIMEREXPIRED
            return std::make_pair(XrdCl::errErrorResponse, XErrorCode::kXR_TimerExpired);
#else
            return std::make_pair(XrdCl::errOperationExpired, ESTALE);
#endif
        case CURLE_UNSUPPORTED_PROTOCOL:
        case CURLE_NOT_BUILT_IN:
            return std::make_pair(XrdCl::errNotSupported, ENOSYS);
        case CURLE_FAILED_INIT:
            return std::make_pair(XrdCl::errInternal, 0);
        case CURLE_URL_MALFORMAT:
            return std::make_pair(XrdCl::errInvalidArgs, res);
        //case CURLE_WEIRD_SERVER_REPLY:
        //case CURLE_HTTP2:
        //case CURLE_HTTP2_STREAM:
            return std::make_pair(XrdCl::errCorruptedHeader, res);
        case CURLE_PARTIAL_FILE:
            return std::make_pair(XrdCl::errDataError, res);
        // These two errors indicate a failure in the callback.  That
        // should generate their own failures, meaning this should never
        // get use.
        case CURLE_READ_ERROR:
        case CURLE_WRITE_ERROR:
            return std::make_pair(XrdCl::errInternal, res);
        case CURLE_RANGE_ERROR:
        case CURLE_BAD_CONTENT_ENCODING:
            return std::make_pair(XrdCl::errNotSupported, res);
        case CURLE_TOO_MANY_REDIRECTS:
            return std::make_pair(XrdCl::errRedirectLimit, res);
        default:
            return std::make_pair(XrdCl::errUnknown, res);
    }
}

bool HeaderParser::Base64Decode(
    std::string_view input,
    std::array<unsigned char, g_max_checksum_length> &output) {
    if (input.size() > 4 * ((output.size() + 2) / 3)
        || input.size() % 4 != 0)
        return false;
    if (input.size() == 0) return true;

    std::unique_ptr<BIO, decltype(&BIO_free_all)> b64(BIO_new(BIO_f_base64()), &BIO_free_all);
    BIO_set_flags(b64.get(), BIO_FLAGS_BASE64_NO_NL);
    std::unique_ptr<BIO, decltype(&BIO_free_all)> bmem(
        BIO_new_mem_buf(const_cast<char *>(input.data()), input.size()), &BIO_free_all);
    bmem.reset(BIO_push(b64.release(), bmem.release()));

    // Compute expected length of output; used to verify BIO_read consumes all input
    size_t expectedLen = static_cast<size_t>(input.size() * 0.75);
    if (input[input.size() - 1] == '=') {
        expectedLen -= 1;
        if (input[input.size() - 2] == '=') {
            expectedLen -= 1;
        }
    }

    auto len = BIO_read(bmem.get(), &output[0], output.size());

    if (len == -1 || static_cast<size_t>(len) != expectedLen) return false;

    return true;
}

// Parse a single header line.
//
// Curl promises for its callbacks "The header callback is
// called once for each header and only complete header lines
// are passed on to the callback".
bool HeaderParser::Parse(const std::string &header_line)
{
    if (m_recv_all_headers) {
        m_recv_all_headers = false;
        m_recv_status_line = false;
    }

    if (!m_recv_status_line) {
        m_recv_status_line = true;

        std::stringstream ss(header_line);
        std::string item;
        if (!std::getline(ss, item, ' ')) return false;
        m_resp_protocol = item;
        if (!std::getline(ss, item, ' ')) return false;
        try {
            m_status_code = std::stol(item);
        } catch (...) {
            return false;
        }
        if (m_status_code < 100 || m_status_code >= 600) {
            return false;
        }
        if (!std::getline(ss, item, '\n')) return false;
        auto cr_loc = item.find('\r');
        if (cr_loc != std::string::npos) {
            m_resp_message = item.substr(0, cr_loc);
        } else {
            m_resp_message = item;
        }
        return true;
    }

    if (header_line.empty() || header_line == "\n" || header_line == "\r\n") {
        m_recv_all_headers = true;
        return true;
    }

    auto found = header_line.find(":");
    if (found == std::string::npos) {
        return false;
    }

    std::string header_name = header_line.substr(0, found);
    if (!Canonicalize(header_name)) {
        return false;
    }

    found += 1;
    while (found < header_line.size()) {
        if (header_line[found] != ' ') {break;}
        found += 1;
    }
    std::string header_value = header_line.substr(found);
    // Note: ignoring the fact headers are only supposed to contain ASCII.
    // We should trim out UTF-8.
    header_value.erase(header_value.find_last_not_of(" \r\n\t") + 1);

    // Record the line in our header structure.  Will be returned as part
    // of the response info object.
    auto iter = m_headers.find(header_name);
    if (iter == m_headers.end()) {
        m_headers.insert(iter, {header_name, {header_value}});
    } else {
        iter->second.push_back(header_value);
    }

    if (header_name == "Allow") {
        std::string_view val(header_value);
        while (!val.empty()) {
            auto found = val.find(',');
            auto method = val.substr(0, found);
            if (method == "PROPFIND") {
                auto new_verbs = static_cast<unsigned>(m_allow_verbs) | static_cast<unsigned>(VerbsCache::HttpVerb::kPROPFIND);
                m_allow_verbs = static_cast<VerbsCache::HttpVerb>(new_verbs);
            }
            if (found == std::string_view::npos) break;
            val = val.substr(found + 1);
        }
        if (static_cast<unsigned>(m_allow_verbs) & ~static_cast<unsigned>(VerbsCache::HttpVerb::kUnknown)) {
            m_allow_verbs = static_cast<VerbsCache::HttpVerb>(static_cast<unsigned>(m_allow_verbs) & ~static_cast<unsigned>(VerbsCache::HttpVerb::kUnknown));
        }
    } else if (header_name == "Last-Modified") {
        time_t modtime;
        if (ParseHttpDate(header_value.c_str(), modtime)) {
            m_modtime = modtime;
        }
    } else if (header_name == "Content-Length") {
         try {
             m_content_length = std::stoll(header_value);
         } catch (...) {
             return false;
         }
    }
    else if (header_name == "Content-Type") {
        std::string_view val(header_value);
        auto found = val.find(";");
        auto first_type = val.substr(0, found);
        m_multipart_byteranges = first_type == "multipart/byteranges";
        if (m_multipart_byteranges) {
            auto remainder = val.substr(found + 1);
            found = remainder.find("boundary=");
            if (found != std::string_view::npos) {
                SetMultipartSeparator(remainder.substr(found + 9));
            }
        }
    }
    else if (header_name == "Content-Range") {
        auto found = header_value.find(" ");
        if (found == std::string::npos) {
            return false;
        }
        std::string range_unit = header_value.substr(0, found);
        if (range_unit != "bytes") {
            return false;
        }
        auto range_resp = header_value.substr(found + 1);
        found = range_resp.find("/");
        if (found == std::string::npos) {
            return false;
        }
        auto incl_range = range_resp.substr(0, found);
        found = incl_range.find("-");
        if (found == std::string::npos) {
            return false;
        }
        auto first_pos = incl_range.substr(0, found);
        try {
            m_response_offset = std::stoll(first_pos);
        } catch (...) {
           return false;
        }
        auto last_pos = incl_range.substr(found + 1);
        size_t last_byte;
        try {
           last_byte = std::stoll(last_pos);
        } catch (...) {
           return false;
        }
        m_content_length = last_byte - m_response_offset + 1;
    }
    else if (header_name == "Location") {
        m_location = header_value;
    } else if (header_name == "Digest") {
        ParseDigest(header_value, m_checksums);
    }
    else if (header_name == "Etag")
    {
        // Note, the original hader name is ETag, renamed to Etag in parsing
        // remove additional quotes
        m_etag = header_value;
        m_etag.erase(remove(m_etag.begin(), m_etag.end(), '\"'), m_etag.end());
    }
    else if (header_name == "Cache-Control")
    {
        m_cache_control = header_value;
    }

    return true;
}

// Parse a RFC 3230 header into the checksum info structure
//
// If the parsing fails, the second element of the tuple will be false.
void HeaderParser::ParseDigest(const std::string &digest, XrdClHttp::ChecksumInfo &info) {
    std::string_view view(digest);
    std::array<unsigned char, g_max_checksum_length> checksum_value{};
    std::string digest_lower;
    while (!view.empty()) {
        auto nextsep = view.find(',');
        auto entry = view.substr(0, nextsep);
        if (nextsep == std::string_view::npos) {
            view = "";
        } else {
            view = view.substr(nextsep + 1);
        }
        nextsep = entry.find('=');
        if (nextsep == std::string_view::npos) continue;
        auto name = trim_view(entry.substr(0, nextsep));
        auto value = trim_view(entry.substr(nextsep + 1));
        digest_lower.clear();
        digest_lower.resize(name.size());
        std::transform(name.begin(), name.end(), digest_lower.begin(), [](unsigned char c) {
            return std::tolower(c);
        });
        const auto setHex32 = [&](ChecksumType type) {
            if (value.empty() || value.size() > 8) return;
            std::string padded(8 - value.size(), '0');
            padded.append(value.data(), value.size());
            XrdCksData checksum;
            if (!checksum.Set(padded.c_str(), padded.size())) return;
            std::copy_n(
                reinterpret_cast<const unsigned char *>(checksum.Value),
                GetChecksumLength(type), checksum_value.begin());
            info.Set(type, checksum_value);
        };
        const auto setBase64 = [&](ChecksumType type) {
            const size_t decodedSize = GetChecksumLength(type);
            const size_t encodedSize = 4 * ((decodedSize + 2) / 3);
            if (value.size() == encodedSize
                && Base64Decode(value, checksum_value))
            {
                info.Set(type, checksum_value);
            }
        };
        if (digest_lower == "adler" || digest_lower == "adler32") {
            setHex32(ChecksumType::kADLER32);
        } else if (digest_lower == "crc32") {
            // Accept padded base64 alongside the existing hexadecimal form.
            // Require "==" to distinguish a four-byte base64 checksum from
            // short hexadecimal values, which may also be valid unpadded base64.
            if (value.size() == 8 && value[6] == '=' && value[7] == '=') {
                setBase64(ChecksumType::kCRC32);
                continue;
            }
            setHex32(ChecksumType::kCRC32);
        } else if (digest_lower == "md5") {
            setBase64(ChecksumType::kMD5);
        } else if (digest_lower == "sha" || digest_lower == "sha1") {
            setBase64(ChecksumType::kSHA1);
        } else if (digest_lower == "sha-256" || digest_lower == "sha256") {
            setBase64(ChecksumType::kSHA256);
        } else if (digest_lower == "crc32c") {
            // XRootD currently incorrectly base64-encodes crc32c checksums; see
            // https://github.com/xrootd/xrootd/issues/2456
            // For backward comaptibility, if this looks like base64 encoded (8
            // bytes long and last two bytes are padding), then we base64 decode.
            if (value.size() == 8 && value[6] == '=' && value[7] == '=') {
                setBase64(ChecksumType::kCRC32C);
                continue;
            }
            setHex32(ChecksumType::kCRC32C);
        }
    }
}

// Convert the checksum type to a RFC 3230 digest name as recorded by IANA here:
// https://www.iana.org/assignments/http-dig-alg/http-dig-alg.xhtml
std::string HeaderParser::ChecksumTypeToDigestName(XrdClHttp::ChecksumType type) {
    switch (type) {
        case XrdClHttp::ChecksumType::kADLER32:
            return "adler32";
        case XrdClHttp::ChecksumType::kCRC32:
            return "crc32";
        case XrdClHttp::ChecksumType::kMD5:
            return "MD5";
        case XrdClHttp::ChecksumType::kCRC32C:
            return "CRC32c";
        case XrdClHttp::ChecksumType::kSHA1:
            return "SHA";
        case XrdClHttp::ChecksumType::kSHA256:
            return "SHA-256";
        case XrdClHttp::ChecksumType::kAll: {
            std::string result;
            for (int value = 0;
                 value < static_cast<int>(XrdClHttp::ChecksumType::kAll);
                 ++value) {
                if (!result.empty()) result += ',';
                result += ChecksumTypeToDigestName(
                    static_cast<XrdClHttp::ChecksumType>(value));
            }
            return result;
        }
        default:
            return "";
    }
}

// This clever approach was inspired by golang's net/textproto
bool HeaderParser::validHeaderByte(unsigned char c)
{
    const static uint64_t mask_lower = 0 |
        uint64_t((1<<10)-1) << '0' |
        uint64_t(1) << '!' |
        uint64_t(1) << '#' |
        uint64_t(1) << '$' |
        uint64_t(1) << '%' |
        uint64_t(1) << '&' |
        uint64_t(1) << '\'' |
        uint64_t(1) << '*' |
        uint64_t(1) << '+' |
        uint64_t(1) << '-' |
        uint64_t(1) << '.';

    const static uint64_t mask_upper = 0 |
        uint64_t((1<<26)-1) << ('a'-64) |
        uint64_t((1<<26)-1) << ('A'-64) |
        uint64_t(1) << ('^'-64) |
        uint64_t(1) << ('_'-64) |
        uint64_t(1) << ('`'-64) |
        uint64_t(1) << ('|'-64) |
        uint64_t(1) << ('~'-64);

    if (c >= 128) return false;
    if (c >= 64) return (uint64_t(1)<<(c-64)) & mask_upper;
    return (uint64_t(1) << c) & mask_lower;
}

bool HeaderParser::Canonicalize(std::string &headerName)
{
    auto upper = true;
    const static int toLower = 'a' - 'A';
    for (size_t idx=0; idx<headerName.size(); idx++) {
        char c = headerName[idx];
        if (!validHeaderByte(c)) {
            return false;
        }
        if (upper && 'a' <= c && c <= 'z') {
            c -= toLower;
        } else if (!upper && 'A' <= c && c <= 'Z') {
            c += toLower;
        }
        headerName[idx] = c;
        upper = c == '-';
    }
    return true;
}

HandlerQueue::HandlerQueue(unsigned max_pending_ops) :
    m_max_pending_ops(max_pending_ops)
{
    int filedes[2];
    auto result = pipe(filedes);
    if (result == -1) {
        throw std::system_error(errno, std::generic_category(),
                                "failed to create HTTP worker pipe");
    }
    if (fcntl(filedes[0], F_SETFL, O_NONBLOCK | O_CLOEXEC) == -1 || fcntl(filedes[1], F_SETFL, O_NONBLOCK | O_CLOEXEC) == -1) {
        const int error = errno;
        close(filedes[0]);
        close(filedes[1]);
        throw std::system_error(error, std::generic_category(),
                                "failed to configure HTTP worker pipe");
    }
    m_read_fd = filedes[0];
    m_write_fd = filedes[1];
};

namespace {

bool EnableCurlHeaderDump() {
    auto *log = XrdCl::DefaultEnv::GetLog();
    if (log && log->GetLevel() >= XrdCl::Log::DumpMsg)
        return true;

    return false;
}

// Debug callback for libcurl headers; enabled with XRD_LOGLEVEL=Dump
int DumpHeader(CURL *handle, curl_infotype type, char *data, size_t size, void *clientp) {
    (void)handle;
    auto *logger = static_cast<XrdCl::Log *>(clientp);
    if (!logger || !data || size == 0) {
        return 0;
    }

    const char *direction = nullptr;
    switch (type) {
    case CURLINFO_HEADER_OUT:
        direction = ">";
        break;
    case CURLINFO_HEADER_IN:
        direction = "<";
        break;
    default:
        return 0;
    }

    const std::string redacted = obfuscateAuth(std::string(data, size));
    logger->Debug(kLogXrdClHttp, "%s %s", direction, redacted.c_str());
    return 0;
}

}

// Trim left and right side of a string_view for space characters
std::string_view XrdClHttp::trim_view(const std::string_view &input_view) {
    auto view = XrdClHttp::ltrim_view(input_view);
    for (size_t idx = 0; idx < view.size(); idx++) {
        if (!isspace(static_cast<unsigned char>(view[view.size() - 1 - idx]))) {
            return view.substr(0, view.size() - idx);
        }
    }
    return "";
}

// Trim the left side of a string_view for space
std::string_view XrdClHttp::ltrim_view(const std::string_view &input_view) {
    for (size_t idx = 0; idx < input_view.size(); idx++) {
        if (!isspace(static_cast<unsigned char>(input_view[idx]))) {
            return input_view.substr(idx);
        }
    }
    return "";
}

void
XrdClHttp::ConfigureHandle(CURL *curl, bool verbose) {
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "xrdcl-http/" XrdVERSION);
    curl_easy_setopt(curl, CURLOPT_DEBUGFUNCTION, DumpHeader);
    curl_easy_setopt(curl, CURLOPT_DEBUGDATA, XrdCl::DefaultEnv::GetLog());
    if (verbose)
        curl_easy_setopt(curl, CURLOPT_VERBOSE, 1L);

    auto env = XrdCl::DefaultEnv::GetEnv();
    std::string ca_file;
    if (!env->GetString("HttpCertFile", ca_file) || ca_file.empty()) {
        char *x509_ca_file = getenv("X509_CERT_FILE");
        if (x509_ca_file) {
            ca_file = std::string(x509_ca_file);
        }
    }
    if (!ca_file.empty()) {
        curl_easy_setopt(curl, CURLOPT_CAINFO, ca_file.c_str());
    }
    std::string ca_dir;
    if (!env->GetString("HttpCertDir", ca_dir) || ca_dir.empty()) {
        char *x509_ca_dir = getenv("X509_CERT_DIR");
        if (x509_ca_dir) {
            ca_dir = std::string(x509_ca_dir);
        }
    }
    if (!ca_dir.empty()) {
        curl_easy_setopt(curl, CURLOPT_CAPATH, ca_dir.c_str());
    }

    curl_easy_setopt(curl, CURLOPT_BUFFERSIZE, 32*1024);
}

CURL *
XrdClHttp::GetHandle(bool verbose) {
    auto result = curl_easy_init();
    if (result == nullptr) {
        return result;
    }

    XrdClHttp::ConfigureHandle(result, verbose);

    return result;
}

CURL *
HandlerQueue::GetHandle() {
    if (m_handles.size()) {
        auto result = m_handles.back();
        m_handles.pop_back();
        return result;
    }

    return ::GetHandle(EnableCurlHeaderDump());
}

void
HandlerQueue::RecycleHandle(CURL *curl) {
    m_handles.push_back(curl);
}

void
HandlerQueue::Expire()
{
    std::unique_lock<std::mutex> lk(m_mutex);
    auto now = std::chrono::steady_clock::now();

    // Iterate through the paused transfers, checking if they are done.
    for (auto &op : m_ops) {
        if (!op->IsPaused()) continue;

        if (op->TransferStalled(0, now)) {
            op->ContinueHandle();
        }
    }

    std::vector<decltype(m_ops)::value_type> expired_ops;
    unsigned expired_count = 0;
    auto it = std::remove_if(m_ops.begin(), m_ops.end(),
        [&](const std::shared_ptr<CurlOperation> &handler) {
            auto expired = handler->GetOperationExpiry() < now;
            if (expired) {
                expired_ops.push_back(handler);
                expired_count++;
            }
            return expired;
        });
    m_ops.erase(it, m_ops.end());

    // The contents of our pipe and the in-memory queue are now off by expired_count.
    // Read exactly that many bytes from the pipe and throw them away.
    char throwaway[64];
    unsigned bytes_to_read = expired_count;
    while (bytes_to_read > 0) {
        size_t chunk = std::min<size_t>(sizeof(throwaway), bytes_to_read);
        ssize_t n = read(m_read_fd, throwaway, chunk);
        if (n > 0) {
            bytes_to_read -= n;
        } else if (n == -1) {
            if (errno == EINTR) {
                continue;
            } else {
                // EWOULDBLOCK is a possibility if there's a synchronization error;
                // for now, just continue on as if we were successful in reading out
                // the missing bytes
                break;
            }
        } else {
            break;
        }
    }

    // Note: the failure handler may trigger new operations submitted to the queue
    // (which requires the lock to be held) such as a prefetch operation that gets split
    // into multiple sub-operations.
    //
    // Thus, we must unlock the mutex protecting the queue and avoid touching the shared state of
    // m_ops.
    lk.unlock();
    for (auto &handler : expired_ops) {
        if (handler) handler->Fail(XrdCl::errOperationExpired, 0, "Operation expired while in queue");
    }
}

void
HandlerQueue::Produce(std::shared_ptr<CurlOperation> handler)
{
    auto handler_expiry = handler->GetOperationExpiry();
    std::unique_lock<std::mutex> lk{m_mutex};
    m_producer_cv.wait_until(lk,
        handler_expiry,
        [&]{return m_ops.size() < m_max_pending_ops;}
    );
    if (std::chrono::steady_clock::now() > handler_expiry) {
        lk.unlock();
        handler->Fail(XrdCl::errOperationExpired, 0, "Operation expired while waiting for worker");
        m_ops_rejected.fetch_add(1, std::memory_order_relaxed);
        return;
    }

    m_ops.push_back(handler);
    char ready[] = "1";
    while (true) {
        auto result = write(m_write_fd, ready, 1);
        if (result == -1) {
            if (errno == EINTR) {
                continue;
            } else if (errno == EAGAIN || errno == EWOULDBLOCK) {
                // This should never happen, but if it does, just continue
                // as if we successfully wrote the notification to the pipe.
                break;
            }
            throw std::system_error(errno, std::generic_category(),
                                    "failed to notify HTTP worker");
        }
        break;
    }

    lk.unlock();
    m_consumer_cv.notify_one();
    m_ops_produced.fetch_add(1, std::memory_order_relaxed);
}

std::shared_ptr<CurlOperation>
HandlerQueue::Consume(std::chrono::steady_clock::duration dur)
{
    std::unique_lock<std::mutex> lk(m_mutex);
    m_consumer_cv.wait_for(lk, dur, [&]{return m_ops.size() > 0 || m_shutdown;});
    if (m_shutdown || m_ops.empty()) {
        return {};
    }

    std::shared_ptr<CurlOperation> result = m_ops.front();
    m_ops.pop_front();

    char ready[1];
    while (true) {
        auto result = read(m_read_fd, ready, 1);
        if (result == -1) {
            if (errno == EINTR) {
                continue;
            } else if (errno == EAGAIN || errno == EWOULDBLOCK) {
                // This should never happen, but if it does, just continue
                // as if we successfully read the byte.
                break;
            }
            throw std::system_error(errno, std::generic_category(),
                                    "failed to consume HTTP worker notification");
        }
        break;
    }

    lk.unlock();
    m_producer_cv.notify_one();
    m_ops_consumed.fetch_add(1, std::memory_order_relaxed);

    return result;
}

std::string
HandlerQueue::GetMonitoringJson()
{
    auto consumed = m_ops_consumed.load(std::memory_order_relaxed);
    auto produced = m_ops_produced.load(std::memory_order_relaxed);
    return "{"
            "\"produced\":" + std::to_string(produced) + ","
            "\"consumed\":" + std::to_string(consumed) + ","
            "\"pending\":" + std::to_string(produced - consumed) + ","
            "\"rejected\":" + std::to_string(m_ops_rejected.load(std::memory_order_relaxed)) +
        "}";
}

std::shared_ptr<CurlOperation>
HandlerQueue::TryConsume()
{
    std::unique_lock<std::mutex> lk(m_mutex);
    if (m_ops.size() == 0) {
        std::shared_ptr<CurlOperation> result;
        return result;
    }

    std::shared_ptr<CurlOperation> result = m_ops.front();
    m_ops.pop_front();

    char ready[1];
    while (true) {
        auto result = read(m_read_fd, ready, 1); 
        if (result == -1) {
            if (errno == EINTR) {
                continue;
            } else if (errno == EAGAIN || errno == EWOULDBLOCK) {
                // This should never happen, but if it does, just continue
                // as if we successfully read the byte.
                break;
            }
            throw std::system_error(errno, std::generic_category(),
                                    "failed to consume HTTP worker notification");
        }   
        break;
    }

    lk.unlock();
    m_producer_cv.notify_one();
    m_ops_consumed.fetch_add(1, std::memory_order_relaxed);

    return result;
}

void
HandlerQueue::Shutdown()
{
    std::unique_lock lock(m_mutex);
    m_shutdown = true;
    m_consumer_cv.notify_all();
}

void
HandlerQueue::ReleaseHandles()
{
    for (auto handle : m_handles) {
        curl_easy_cleanup(handle);
    }
    m_handles.clear();
}

CurlWorker::CurlWorker(std::shared_ptr<HandlerQueue> queue, VerbsCache &cache, XrdCl::Log* logger) :
    m_cache(cache),
    m_queue(queue),
    m_logger(logger)
{
    {
        std::unique_lock lk(m_worker_stats_mutex);
        m_stats_offset = m_workers_last_completed_cycle.size();
        m_workers_last_completed_cycle.push_back(&m_last_completed_cycle);
        m_workers_oldest_op.push_back(&m_oldest_op);
    }
    int pipeInfo[2];
    if ((pipe(pipeInfo) == -1) || (fcntl(pipeInfo[0], F_SETFD, FD_CLOEXEC)) || (fcntl(pipeInfo[1], F_SETFD, FD_CLOEXEC))) {
        throw std::runtime_error("Failed to create shutdown monitoring pipe for curl worker");
    }
    m_shutdown_pipe_r = pipeInfo[0];
    m_shutdown_pipe_w = pipeInfo[1];

    // Handle setup of the X509 authentication
    auto env = XrdCl::DefaultEnv::GetEnv();
    env->GetString("HttpClientCertFile", m_x509_client_cert_file);
    env->GetString("HttpClientKeyFile", m_x509_client_key_file);
}

std::tuple<std::string, std::string> CurlWorker::ClientX509CertKeyFile() const
{
    return std::make_tuple(m_x509_client_cert_file, m_x509_client_key_file);
}

std::string
CurlWorker::GetMonitoringJson()
{
    auto now = std::chrono::system_clock::now().time_since_epoch().count();
    auto oldest_op = now;
    auto oldest_cycle = now;
    {
        std::unique_lock lk(m_worker_stats_mutex);
        for (const auto &entry : m_workers_last_completed_cycle) {
            if (!entry) {continue;}
            auto cycle = entry->load(std::memory_order_relaxed);
            if (cycle < oldest_cycle) oldest_cycle = cycle;
        }
        for (const auto &entry : m_workers_oldest_op) {
            if (!entry) {continue;}
            auto op = entry->load(std::memory_order_relaxed);
            if (op < oldest_op) oldest_op = op;
        }
    }
    auto oldest_op_dbl = std::chrono::duration<double>(std::chrono::system_clock::time_point(std::chrono::system_clock::duration(oldest_op)).time_since_epoch()).count();
    auto oldest_cycle_dbl = std::chrono::duration<double>(std::chrono::system_clock::time_point(std::chrono::system_clock::duration(oldest_cycle)).time_since_epoch()).count();
    std::string retval = "{"
        "\"oldest_op\":" + std::to_string(oldest_op_dbl) + ","
        "\"oldest_cycle\":" + std::to_string(oldest_cycle_dbl) + ","
    ;

    for (size_t verb_idx = 0; verb_idx < static_cast<int>(XrdClHttp::CurlOperation::HttpVerb::Count); verb_idx++) {
        const auto &verb_str = XrdClHttp::CurlOperation::GetVerbString(static_cast<XrdClHttp::CurlOperation::HttpVerb>(verb_idx));
        for (size_t op_idx = 0; op_idx < 402; op_idx++) {
            if (op_idx == 401) continue;

            auto &op_stats = m_ops[verb_idx][op_idx];
            auto duration = op_stats.m_duration.load(std::memory_order_relaxed);
            if (duration == 0) continue;

            std::string prefix = "http_" + verb_str + "_" + ((op_idx == 402) ? "invalid" : std::to_string(200 + op_idx)) + "_";

            auto duration_dbl = std::chrono::duration<double>(std::chrono::steady_clock::duration(duration)).count();
            retval += "\"" + prefix + "duration\":" + std::to_string(duration_dbl) + ",";

            duration = op_stats.m_pause_duration.load(std::memory_order_relaxed);
            if (duration > 0) {
                duration_dbl = std::chrono::duration<double>(std::chrono::steady_clock::duration(duration)).count();
                retval += "\"" + prefix + "pause_duration\":" + std::to_string(duration_dbl) + ",";
            }

            auto count = op_stats.m_bytes.load(std::memory_order_relaxed);
            if (count) retval += "\"" + prefix + "bytes\":" + std::to_string(count) + ",";
            count = op_stats.m_error.load(std::memory_order_relaxed);
            if (count) retval += "\"" + prefix + "error\":" + std::to_string(count) + ",";
            count = op_stats.m_finished.load(std::memory_order_relaxed);
            if (count) retval += "\"" + prefix + "finished\":" + std::to_string(count) + ",";
            count = op_stats.m_client_timeout.load(std::memory_order_relaxed);
            if (count) retval += "\"" + prefix + "client_timeout\":" + std::to_string(count) + ",";
            count = op_stats.m_server_timeout.load(std::memory_order_relaxed);
            if (count) retval += "\"" + prefix + "server_timeout\":" + std::to_string(count) + ",";
        }
        {
            auto &op_stats = m_ops[verb_idx][401];
            auto duration = op_stats.m_duration.load(std::memory_order_relaxed);
            if (duration == 0) continue;

            std::string prefix = "http_" + verb_str + "_";

            auto duration_dbl = std::chrono::duration<double>(std::chrono::steady_clock::duration(duration)).count();
            retval += "\"" + prefix + "preheader_duration\":" + std::to_string(duration_dbl) + ",";

            auto count = op_stats.m_started.load(std::memory_order_relaxed);
            if (count) retval += "\"" + prefix + "started\":" + std::to_string(count) + ",";
            count = op_stats.m_error.load(std::memory_order_relaxed);
            if (count) retval += "\"" + prefix + "preheader_error\":" + std::to_string(count) + ",";
            count = op_stats.m_finished.load(std::memory_order_relaxed);
            if (count) retval += "\"" + prefix + "preheader_finished\":" + std::to_string(count) + ",";
            count = op_stats.m_server_timeout.load(std::memory_order_relaxed);
            if (count) retval += "\"" + prefix + "preheader_timeout\":" + std::to_string(count) + ",";
            count = op_stats.m_conncall_timeout.load(std::memory_order_relaxed);
            if (count) retval += "\"" + prefix + "conncall_timeout\":" + std::to_string(count) + ",";
        }
    }

    retval +=
        "\"conncall_error\":" + std::to_string(m_conncall_errors.load(std::memory_order_relaxed)) + ","
        "\"conncall_started\":" + std::to_string(m_conncall_req.load(std::memory_order_relaxed)) + ","
        "\"conncall_success\":" + std::to_string(m_conncall_success.load(std::memory_order_relaxed)) + ","
        "\"conncall_timeout\":" + std::to_string(m_conncall_timeout.load(std::memory_order_relaxed)) +
        "}";

    return retval;
}

void
CurlWorker::OpRecord(XrdClHttp::CurlOperation &op, OpKind kind)
{
    int sc = op.GetStatusCode();
    // - We encode everything pre-header as integer "401".  We include a 100-continue request as "pre-header".
    // - Status codes out of the acceptable range are labeled "402"
    // - Otherwise, we store it in the array shifted by 200 (to avoid more sparsity)
    if (sc < 0 || kind == OpKind::Start || sc == 100) {
        sc = 401;
    } else if (sc < 200 || sc >= 600) {
        sc = 402;
    } else {
        sc -= 200;
    }
    auto [bytes, pre_headers, post_headers, pause_duration] = op.StatisticsReset();
    auto &op_stats = m_ops[static_cast<int>(op.GetVerb())][sc];
    op_stats.m_bytes.fetch_add(bytes, std::memory_order_relaxed);
    op_stats.m_duration.fetch_add((sc == 401) ? pre_headers.count() : post_headers.count(), std::memory_order_relaxed);
    op_stats.m_pause_duration.fetch_add(pause_duration.count(), std::memory_order_relaxed);
    if (pre_headers != std::chrono::steady_clock::duration::zero() && sc != 401) {
        auto &old_stats = m_ops[static_cast<int>(op.GetVerb())][401];
        old_stats.m_duration.fetch_add(pre_headers.count(), std::memory_order_relaxed);
    }
    switch (kind) {
    case OpKind::ConncallTimeout:
        op_stats.m_conncall_timeout.fetch_add(1, std::memory_order_relaxed);
        break;
    case OpKind::ClientTimeout:
        op_stats.m_client_timeout.fetch_add(1, std::memory_order_relaxed);
        break;
    case OpKind::Error:
        op_stats.m_error.fetch_add(1, std::memory_order_relaxed);
        break;
    case OpKind::Finish:
        op_stats.m_finished.fetch_add(1, std::memory_order_relaxed);
        break;
    case OpKind::Start:
        op_stats.m_started.fetch_add(1, std::memory_order_relaxed);
        break;
    case OpKind::ServerTimeout:
        op_stats.m_server_timeout.fetch_add(1, std::memory_order_relaxed);
        break;
    case OpKind::Update:
        break;
    }
}

void
CurlWorker::Start(std::unique_ptr<XrdClHttp::CurlWorker> self, std::thread tid)
{
    {
        std::unique_lock lock(m_workers_mutex);
        m_workers.emplace_back(std::move(self));
        m_self_tid = std::move(tid);
        m_pid = getpid();
        m_workers_pid = m_pid;
    }
    std::unique_lock lock(m_start_lock);
    m_start_complete = true;
    m_start_complete_cv.notify_one();
}

void
CurlWorker::RunStatic(CurlWorker *myself)
{
    {
        std::unique_lock lock(myself->m_start_lock);
        myself->m_start_complete_cv.wait(lock, [&]{return myself->m_start_complete;});
    }
    try {
        myself->Run();
    } catch (...) {
        myself->m_logger->Warning(kLogXrdClHttp, "Curl worker got an exception");
        {
            std::unique_lock lock(m_workers_mutex);
            auto iter = std::remove_if(m_workers.begin(), m_workers.end(), [&](std::unique_ptr<XrdClHttp::CurlWorker> &worker){return worker.get() == myself;});
            m_workers.erase(iter);
        }
    }
}

void
CurlWorker::Run() {
    // The factory checked the limit of the global queue. The entry in the
    // environment can still hold an invalid value from the shell, because
    // PutInt does not change an imported entry.
    auto &queue = *m_queue.get();
    m_continue_queue.reset(new HandlerQueue(queue.GetMaxPendingOps()));
    m_logger->Debug(kLogXrdClHttp, "Started a curl worker");

    CURLM *multi_handle = curl_multi_init();
    if (multi_handle == nullptr) {
        throw std::runtime_error("Failed to create curl multi-handle");
    }

    int running_handles = 0;
    time_t last_maintenance = time(NULL);
    CURLMcode mres = CURLM_OK;

    // Map from a file descriptor that has an outstanding broker request
    // to the corresponding CURL handle.
    std::unordered_map<int, WaitingForBroker> broker_reqs;
    std::vector<struct curl_waitfd> waitfds;

    // Detach the handle before clearing the operation's curl callbacks.  The
    // caller may still hold the operation after this worker stops using it.
    auto release_handle = [&](const std::shared_ptr<CurlOperation> &op, CURL *handle) {
        if (!handle) return;
        curl_multi_remove_handle(multi_handle, handle);
        if (op->GetCurlHandle()) op->ReleaseHandle();
        curl_easy_cleanup(handle);
    };
    auto remove_op = [&](CURL *handle) {
        auto iter = m_op_map.find(handle);
        if (iter == m_op_map.end()) return;
        const auto &[op, started_at] = iter->second;
        release_handle(op, handle);
        m_op_map.erase(iter);
        running_handles -= 1;
        for (auto req = broker_reqs.begin(); req != broker_reqs.end();) {
            if (req->second.curl == handle) {
                req = broker_reqs.erase(req);
            } else {
                ++req;
            }
        }
    };
    auto start_options = [&](CURL *parent_handle, const std::shared_ptr<CurlOperation> &parent_op,
                             const std::string &target) {
        std::shared_ptr<CurlOptionsOp> options_op;
        CURL *options_handle = nullptr;
        try {
            std::string modified_url;
            options_op = std::make_shared<CurlOptionsOp>(parent_handle, parent_op,
                std::string(VerbsCache::GetUrlKey(target, modified_url)),
                m_logger, parent_op->GetConnCalloutFunc());
            options_handle = queue.GetHandle();
            if (!options_handle || !options_op->Setup(options_handle, *this)) {
                throw std::runtime_error("Failed to setup the curl handle for OPTIONS");
            }
        } catch (...) {
            m_logger->Debug(kLogXrdClHttp, "Failed to setup the curl handle for OPTIONS");
            if (options_op) {
                options_op->Fail(XrdCl::errInternal, ENOMEM,
                    "Failed to setup the curl handle for the OPTIONS operation");
                release_handle(options_op, options_handle);
            }
            parent_op->Fail(XrdCl::errInternal, ENOMEM,
                "Failed to setup the curl handle for the OPTIONS operation");
            OpRecord(*parent_op, OpKind::Error);
            return false;
        }
        m_op_map[options_handle] = {options_op, std::chrono::system_clock::now()};
        OpRecord(*options_op, OpKind::Start);
        running_handles += 1;
        auto options_res = curl_multi_add_handle(multi_handle, options_handle);
        if (options_res == CURLM_OK) return true;
        options_op->Fail(XrdCl::errInternal, options_res,
            "Unable to add OPTIONS operation to the curl multi-handle");
        OpRecord(*options_op, OpKind::Error);
        parent_op->Fail(XrdCl::errInternal, options_res,
            "Unable to add OPTIONS operation to the curl multi-handle");
        OpRecord(*parent_op, OpKind::Error);
        remove_op(options_handle);
        return false;
    };
    auto reactivate_parent = [&](const std::shared_ptr<CurlOptionsOp> &options_op) {
        auto parent_op = options_op->GetOperation();
        auto parent_handle = options_op->GetParentCurlHandle();
        if (parent_op->IsDone()) {
            remove_op(parent_handle);
            return false;
        }
        // OPTIONS is advisory, including for redirect targets.  Resolve a
        // pending redirect before adding the parent's handle back to libcurl.
        if (parent_op->IsRedirect()) {
            std::string target;
            auto action = parent_op->Redirect(target);
            if (action == CurlOperation::RedirectAction::Fail) {
                OpRecord(*parent_op, OpKind::Error);
                remove_op(parent_handle);
                return false;
            }
            if (action == CurlOperation::RedirectAction::ReinvokeAfterAllow) {
                if (start_options(parent_handle, parent_op, target)) return true;
                remove_op(parent_handle);
                return false;
            }
        }
        OpRecord(*parent_op, OpKind::Start);
        auto callout_socket = parent_op->WaitSocket();
        if (callout_socket >= 0) {
            broker_reqs[callout_socket] = {parent_handle, time(nullptr) + 20};
            m_conncall_req.fetch_add(1, std::memory_order_relaxed);
            return true;
        }
        auto parent_res = curl_multi_add_handle(multi_handle, parent_handle);
        if (parent_res == CURLM_OK) return true;
        m_logger->Debug(kLogXrdClHttp,
            "Unable to re-add the parent operation to the curl multi-handle: %s",
            curl_multi_strerror(parent_res));
        parent_op->Fail(XrdCl::errInternal, parent_res,
            "Unable to re-add the parent operation to the curl multi-handle");
        OpRecord(*parent_op, OpKind::Error);
        remove_op(parent_handle);
        return false;
    };

    bool want_shutdown = false;
    while (!want_shutdown) {
        m_last_completed_cycle.store(std::chrono::system_clock::now().time_since_epoch().count());
        auto oldest_op = std::chrono::system_clock::now();
        for (const auto &[handle, entry] : m_op_map) {
            const auto &[op, started_at] = entry;
            OpRecord(*op, OpKind::Update);
            if (started_at < oldest_op) {
                oldest_op = started_at;
            }
        }
        m_oldest_op.store(oldest_op.time_since_epoch().count());

        // Try continuing any available handles that have more data
        while (true) {
            auto op = m_continue_queue->TryConsume();
            if (!op) {
                break;
            }
            // Avoid race condition where external thread added a continue operation to queue
            // while the curl worker thread failed the transfer.
            if (op->IsDone()) {
                m_logger->Debug(kLogXrdClHttp, "Ignoring continuation of operation that has already completed");
                continue;
            }
            m_logger->Debug(kLogXrdClHttp, "Continuing the curl handle from op %p on thread %d", op.get(), getthreadid());
            auto curl = op->GetCurlHandle();
            if (!op->ContinueHandle()) {
                op->Fail(XrdCl::errInternal, 0, "Failed to continue the curl handle for the operation");
                OpRecord(*op, OpKind::Error);
                remove_op(curl);
                continue;
            } else {
                auto iter = m_op_map.find(curl);
                if (iter != m_op_map.end()) {
                    auto &[operation, started_at] = iter->second;
                    started_at = std::chrono::system_clock::now();
                }
            }
		}
        // Consume from the shared new operation queue
        while (running_handles < static_cast<int>(m_max_ops)) {
            auto op = running_handles == 0 ? queue.Consume(std::chrono::seconds(1)) : queue.TryConsume();
            if (!op) {
                break;
            }
            auto curl = queue.GetHandle();
            if (curl == nullptr) {
                m_logger->Debug(kLogXrdClHttp, "Unable to allocate a curl handle");
                op->Fail(XrdCl::errInternal, ENOMEM, "Unable to get allocate a curl handle");
                continue;
            }
            try {
                auto rv = op->Setup(curl, *this);
                if (!rv) {
                    m_logger->Debug(kLogXrdClHttp, "Failed to setup the curl handle");
                    op->Fail(XrdCl::errInternal, ENOMEM, "Failed to setup the curl handle for the operation");
                    release_handle(op, curl);
                    continue;
                }
                if (!op->FinishSetup(curl)) {
                    m_logger->Debug(kLogXrdClHttp, "Failed to finish setup of the curl handle");
                    op->Fail(XrdCl::errInternal, ENOMEM, "Failed to finish setup of the curl handle for the operation");
                    release_handle(op, curl);
                    continue;
                }
            } catch (...) {
                m_logger->Debug(kLogXrdClHttp, "Unable to setup the curl handle");
                op->Fail(XrdCl::errInternal, ENOMEM, "Failed to setup the curl handle for the operation");
                release_handle(op, curl);
                continue;
            }
            op->SetContinueQueue(m_continue_queue);

            if (op->IsDone()) {
                op->ReleaseHandle();
                queue.RecycleHandle(curl);
                continue;
            }
            m_op_map[curl] = {op, std::chrono::system_clock::now()};
            running_handles += 1;

            // If the operation requires the result of the OPTIONS verb to function, then
            // we add that to the multi-handle instead, chaining the two calls together.
            if (op->RequiresOptions()) {
                if (!start_options(curl, op, op->GetUrl())) {
                    remove_op(curl);
                    continue;
                }
            } else {
                OpRecord(*op, OpKind::Start);
                auto add_res = curl_multi_add_handle(multi_handle, curl);
                if (add_res != CURLM_OK) {
                    m_logger->Debug(kLogXrdClHttp, "Unable to add operation to the curl multi-handle");
                    op->Fail(XrdCl::errInternal, add_res, "Unable to add operation to the curl multi-handle");
                    OpRecord(*op, OpKind::Error);
                    remove_op(curl);
                    continue;
                }
            }
            m_logger->Debug(kLogXrdClHttp, "Added request for URL %s to worker thread for processing", op->GetUrl().c_str());
        }

        // Maintain the periodic reporting of thread activity and fail any operations
        // that have expired / timed out.
        time_t now = time(NULL);
        time_t next_maintenance = last_maintenance + m_maintenance_period.load(std::memory_order_relaxed);
        if (now >= next_maintenance) {
            m_queue->Expire();
            m_continue_queue->Expire();
            m_logger->Debug(kLogXrdClHttp, "Curl worker thread %d is running %d operations",
                getthreadid(), running_handles);
            last_maintenance = now;

            // Timeout all the pending broker requests.
            std::vector<std::pair<int, CURL *>> expired_ops;
            for (const auto &[fd, request] : broker_reqs) {
                if (request.expiry < now) {
                    expired_ops.emplace_back(fd, request.curl);
                }
            }
            for (const auto &[fd, handle] : expired_ops) {
                auto iter = m_op_map.find(handle);
                if (iter == m_op_map.end()) {
                    m_logger->Warning(kLogXrdClHttp, "Found an expired curl handle with no corresponding operation!");
                } else {
                    auto [op, started_at] = iter->second;
                    op->Fail(XrdCl::errConnectionError, 1, "Timeout: connection never provided for request");
                    OpRecord(*op, OpKind::ConncallTimeout);
                    if (auto options_op = std::dynamic_pointer_cast<CurlOptionsOp>(op))
                        reactivate_parent(options_op);
                    remove_op(handle);
                }
                broker_reqs.erase(fd);
                m_conncall_timeout.fetch_add(1, std::memory_order_relaxed);
            }

            // Cleanup the fake connection cache entries.
            XrdClHttp::CurlOperation::CleanupDnsCache();
        }

        waitfds.clear();
        waitfds.resize(3 + broker_reqs.size());

        waitfds[0].fd = queue.PollFD();
        waitfds[0].events = CURL_WAIT_POLLIN;
        waitfds[0].revents = 0;
        waitfds[1].fd = m_continue_queue->PollFD();
        waitfds[1].events = CURL_WAIT_POLLIN;
        waitfds[1].revents = 0;
        waitfds[2].fd = m_shutdown_pipe_r;
        waitfds[2].revents = 0;
        waitfds[2].events = CURL_WAIT_POLLIN | CURL_WAIT_POLLPRI;

        int idx = 3;
        for (const auto &[fd, request] : broker_reqs) {
            waitfds[idx].fd = fd;
            waitfds[idx].events = CURL_WAIT_POLLIN|CURL_WAIT_POLLPRI;
            waitfds[idx].revents = 0;
            idx += 1;
        }

        long timeo;
        curl_multi_timeout(multi_handle, &timeo);
        // These commented-out lines are purposely left; will need to revisit after the 0.9.1 release;
        // for now, they are too verbose on RHEL7.
        //m_logger->Debug(kLogXrdClHttp, "Curl advises a timeout of %ld ms", timeo);
        if (running_handles && timeo == -1) {
            // Bug workaround: we've seen RHEL7 libcurl have a race condition where it'll not
            // set a timeout while doing the DNS lookup; assume that if there are running handles
            // but no timeout, we've hit this bug.
            //m_logger->Debug(kLogXrdClHttp, "Will sleep for up to 50ms");
            mres = curl_multi_wait(multi_handle, &waitfds[0], waitfds.size(), 50, nullptr);
        } else {
            //m_logger->Debug(kLogXrdClHttp, "Will sleep for up to %d seconds", max_sleep_time);
            //mres = curl_multi_wait(multi_handle, &waitfds[0], waitfds.size(), max_sleep_time*1000, nullptr);
            // Temporary test: we've been seeing DNS lookups timeout on additional platforms.  Switch to always
            // poll as curl_multi_wait doesn't seem to get notified when DNS lookups are done.
            mres = curl_multi_wait(multi_handle, &waitfds[0], waitfds.size(), 50, nullptr);
        }
        if (mres != CURLM_OK) {
            m_logger->Warning(kLogXrdClHttp, "Failed to wait on multi-handle: %d", mres);
        }

        // Iterate through the waiting broker callbacks.
        for (const auto &entry : waitfds) {
            // Ignore the queue's poll fd.
            if (waitfds[0].fd == entry.fd || waitfds[1].fd == entry.fd) {
                continue;
            }
            // Handle shutdown requests
            if ((waitfds[2].fd == entry.fd) && entry.revents) {
                want_shutdown = true;
                break;
            }
            if ((entry.revents & CURL_WAIT_POLLIN) != CURL_WAIT_POLLIN) {
                continue;
            }
            auto request = broker_reqs.find(entry.fd);
            if (request == broker_reqs.end()) continue;
            auto handle = request->second.curl;
            auto iter = m_op_map.find(handle);
            if (iter == m_op_map.end()) {
                m_logger->Warning(kLogXrdClHttp, "Internal error: broker responded on FD %d but no corresponding curl operation", entry.fd);
                broker_reqs.erase(entry.fd);
                m_conncall_errors.fetch_add(1, std::memory_order_relaxed);
                continue;
            }
            std::string err;
            auto [op, started_at] = iter->second;
            auto result = op->WaitSocketCallback(err);
            if (result == -1) {
                m_logger->Warning(kLogXrdClHttp, "Error when invoking the broker callback: %s", err.c_str());
                op->Fail(XrdCl::errErrorResponse, 1, err);
                OpRecord(*op, OpKind::Error);
                if (auto options_op = std::dynamic_pointer_cast<CurlOptionsOp>(op))
                    reactivate_parent(options_op);
                remove_op(handle);
                broker_reqs.erase(entry.fd);
                m_conncall_errors.fetch_add(1, std::memory_order_relaxed);
            } else {
                broker_reqs.erase(entry.fd);
                auto add_res = curl_multi_add_handle(multi_handle, handle);
                if (add_res != CURLM_OK) {
                    op->Fail(XrdCl::errInternal, add_res,
                        "Unable to add operation to the curl multi-handle after the broker callback");
                    OpRecord(*op, OpKind::Error);
                    if (auto options_op = std::dynamic_pointer_cast<CurlOptionsOp>(op))
                        reactivate_parent(options_op);
                    remove_op(handle);
                    m_conncall_errors.fetch_add(1, std::memory_order_relaxed);
                    continue;
                }
                m_conncall_success.fetch_add(1, std::memory_order_relaxed);
            }
        }

        // Do maintenance on the multi-handle
        int still_running;
        mres = curl_multi_perform(multi_handle, &still_running);
        if (mres == CURLM_CALL_MULTI_PERFORM) {
            mres = CURLM_OK;
            continue;
        } else if (mres != CURLM_OK) {
            m_logger->Warning(kLogXrdClHttp, "Failed to perform multi-handle operation: %d", mres);
            break;
        }

        CURLMsg *msg;
        do {
            int msgq = 0;
            msg = curl_multi_info_read(multi_handle, &msgq);
            if (msg && (msg->msg == CURLMSG_DONE)) {
                if (!msg->easy_handle) {
                    m_logger->Warning(kLogXrdClHttp, "Logic error: got a callback for a null handle");
                    mres = CURLM_BAD_EASY_HANDLE;
                    break;
                }
                CURL *const easy_handle = msg->easy_handle;
                auto iter = m_op_map.find(easy_handle);
                if (iter == m_op_map.end()) {
                    m_logger->Error(kLogXrdClHttp, "Logic error: got a callback for an entry that doesn't exist");
                    mres = CURLM_BAD_EASY_HANDLE;
                    break;
                }
                auto [op, started_at] = iter->second;
                auto res = msg->data.result;
                // Completion callbacks may reconfigure or release their handle.
                // Stop libcurl from owning it before invoking operation methods.
                curl_multi_remove_handle(multi_handle, easy_handle);
                bool keep_handle = false;
                bool waiting_on_callout = false;
                bool options_pending = false;
                if (res == CURLE_OK) {
                    auto sc = op->GetStatusCode();
                    OpRecord(*op, OpKind::Finish);
                    if (HTTPStatusIsError(sc)) {
                        auto [code, number] = HTTPStatusConvert(sc);
                        op->Fail(code, number, op->GetStatusMessage());
                        op->ReleaseHandle();
                        // If this was a failed CurlOptionsOp, then we re-activate the parent handle.
                        // If the parent handle was stopped at a redirect that now returns failure, then
                        // we'll clean it up.
                        if (auto options_op = std::dynamic_pointer_cast<CurlOptionsOp>(op))
                            reactivate_parent(options_op);
                        // The curl operation was successful, it's just the HTTP request failed; recycle the handle.
                        queue.RecycleHandle(easy_handle);
                    } else {
                        // The child and suspended parent own distinct handles.
                        // Complete the child, then resume or fail the parent without
                        // treating the parent's redirect as a child request.
                        if (auto options_op = std::dynamic_pointer_cast<CurlOptionsOp>(op)) {
                            options_op->Success();
                            options_op->ReleaseHandle();
                            if (!options_op->GetOperation()->IsDone()) {
                                options_op->GetOperation()->OptionsDone();
                            }
                            reactivate_parent(options_op);
                            queue.RecycleHandle(easy_handle);
                        } else {
                            if (op->IsRedirect()) {
                                std::string target;
                                switch (op->Redirect(target)) {
                                    case CurlOperation::RedirectAction::Fail:
                                        keep_handle = false;
                                        break;
                                    case CurlOperation::RedirectAction::Reinvoke:
                                        keep_handle = true;
                                        OpRecord(*op, OpKind::Start);
                                        break;
                                    case CurlOperation::RedirectAction::ReinvokeAfterAllow:
                                    {
                                        // The redirect resulted in a new endpoint where the cache lookup failed;
                                        // we need to know what HTTP verbs are in the server's Allow list before this
                                        // operation can continue.  Inject a new CurlOptionsOp and chain it to the one
                                        // being processed.  Once the OPTIONS request is done, then we'll restart this
                                        // operation.
                                        if (!start_options(easy_handle, op, target)) {
                                            keep_handle = false;
                                            break;
                                        }
                                        m_logger->Debug(kLogXrdClHttp, "Invoking the OPTIONS operation before redirect to %s", target.c_str());
                                        // The original curl operation needs to be kept around without re-adding its handle
                                        // to the multi-handle until the OPTIONS operation completes.
                                        options_pending = true;
                                        keep_handle = true;
                                    }
                                }
                                int callout_socket = op->WaitSocket();
                                if ((waiting_on_callout = keep_handle && !options_pending && callout_socket >= 0)) {
                                    auto expiry = time(nullptr) + 20;
                                    m_logger->Debug(kLogXrdClHttp, "Creating a callout wait request on socket %d", callout_socket);
                                    broker_reqs[callout_socket] = {easy_handle, expiry};
                                    m_conncall_req.fetch_add(1, std::memory_order_relaxed);
                                }
                            }
                            if (keep_handle) {
                                if (!waiting_on_callout && !options_pending) {
                                    auto redirect_res = curl_multi_add_handle(multi_handle, easy_handle);
                                    if (redirect_res != CURLM_OK) {
                                        op->Fail(XrdCl::errInternal, redirect_res,
                                            "Unable to add redirected operation to the curl multi-handle");
                                        OpRecord(*op, OpKind::Error);
                                        op->ReleaseHandle();
                                        queue.RecycleHandle(easy_handle);
                                        keep_handle = false;
                                    }
                                }
                            } else {
                                if (!op->IsDone()) {
                                    op->Success();
                                }
                                if (op->IsDone()) {
                                    op->ReleaseHandle();
                                    // If the handle was successful, then we can recycle it.
                                    queue.RecycleHandle(easy_handle);
                                } else {
                                    // Multi-step operations may configure their easy handle
                                    // for another request from Success().  Keep ownership of
                                    // the handle and run the next request through this worker's
                                    // multi-handle like any other operation.
                                    auto next_res = curl_multi_add_handle(multi_handle, easy_handle);
                                    if (next_res == CURLM_OK) {
                                        keep_handle = true;
                                        OpRecord(*op, OpKind::Start);
                                    } else {
                                        op->Fail(XrdCl::errInternal, next_res,
                                            "Unable to add the next operation request to the curl multi-handle");
                                        OpRecord(*op, OpKind::Error);
                                        op->ReleaseHandle();
                                        queue.RecycleHandle(easy_handle);
                                    }
                                }
                            }
                        }
                    }
                } else if (res == CURLE_COULDNT_CONNECT && op->UseConnectionCallout() && !op->GetTriedBoker()) {
                    // In this case, we need to use the broker and the curl handle couldn't reuse
                    // an existing socket.
                    keep_handle = true;
                    op->SetTriedBoker(); // Flag to ensure we try a connection only once per operation.
                    std::string err;
                    int wait_socket = -1;
                    if (!op->StartConnectionCallout(err) || (wait_socket=op->WaitSocket()) == -1) {
                        m_logger->Error(kLogXrdClHttp, "Failed to start broker-based connection: %s", err.c_str());
                        if (!op->IsDone())
                            op->Fail(XrdCl::errConnectionError, 1, err);
                        OpRecord(*op, OpKind::Error);
                        if (auto options_op = std::dynamic_pointer_cast<CurlOptionsOp>(op))
                            reactivate_parent(options_op);
                        op->ReleaseHandle();
                        keep_handle = false;
                    } else {
                        curl_multi_remove_handle(multi_handle, easy_handle);
                        auto expiry = time(nullptr) + 20;
                        m_logger->Debug(kLogXrdClHttp, "Curl operation requires a new TCP socket; waiting for callout to respond on socket %d", wait_socket);
                        broker_reqs[wait_socket] = {easy_handle, expiry};
                        m_conncall_req.fetch_add(1, std::memory_order_relaxed);
                    }
                } else {
                    if (res == CURLE_ABORTED_BY_CALLBACK || res == CURLE_WRITE_ERROR) {
                        // We cannot invoke the failure from within a callback as the curl thread and
                        // original thread of execution may fight over the ownership of the handle memory.
                        switch (op->GetError()) {
                        case CurlOperation::OpError::ErrHeaderTimeout:
#ifdef HAVE_XPROTOCOL_TIMEREXPIRED
                            op->Fail(XrdCl::errOperationExpired, 0, "Origin did not respond with headers within timeout");
#else
                            op->Fail(XrdCl::errOperationExpired, 0, "Origin did not respond within timeout");
#endif
                            OpRecord(*op, OpKind::Error);
                            break;
                        case CurlOperation::OpError::ErrCallback: {
                            auto [ecode, emsg] = op->GetCallbackError();
                            op->Fail(XrdCl::errErrorResponse, ecode, emsg);
                            OpRecord(*op, OpKind::Error);
                            break;
                        }
                        case CurlOperation::OpError::ErrOperationTimeout:
                            op->Fail(XrdCl::errOperationExpired, 0, "Operation timed out");
                            OpRecord(*op, op->IsPaused() ? OpKind::ClientTimeout : OpKind::ServerTimeout);
                            break;
                        case CurlOperation::OpError::ErrTransferSlow:
                            op->Fail(XrdCl::errOperationExpired, 0, "Transfer speed below minimum threshold");
                            OpRecord(*op, OpKind::ServerTimeout);
                            break;
                        case CurlOperation::OpError::ErrTransferClientStall:
                            op->Fail(XrdCl::errOperationExpired, 0, "Transfer stalled for too long");
                            OpRecord(*op, OpKind::ClientTimeout);
                            break;
                        case CurlOperation::OpError::ErrTransferStall:
                            op->Fail(XrdCl::errOperationExpired, 0, "Transfer stalled for too long");
                            OpRecord(*op, OpKind::ServerTimeout);
                            break;
                        case CurlOperation::OpError::ErrNone:
                            op->Fail(XrdCl::errInternal, 0, "Operation was aborted without recording an abort reason");
                            OpRecord(*op, OpKind::Error);
                            break;
                        };
                        if (auto options_op = std::dynamic_pointer_cast<CurlOptionsOp>(op))
                            reactivate_parent(options_op);
                    } else {
                        auto [code, number] = CurlCodeConvert(res);
                        const auto curl_err = op->GetCurlErrorMessage();
                        const char *curl_easy_err = curl_easy_strerror(res);
                        const std::string fail_err = !curl_err.empty() ? curl_err : curl_easy_err;
                        m_logger->Debug(kLogXrdClHttp, "Curl generated an error: %s (%d)", fail_err.c_str(), res);
                        op->Fail(code, number, fail_err);
                        OpRecord(*op, OpKind::Error);
                        if (auto options_op = std::dynamic_pointer_cast<CurlOptionsOp>(op))
                            reactivate_parent(options_op);
                    }
                    op->ReleaseHandle();
                }
                if (!keep_handle) {
                    curl_multi_remove_handle(multi_handle, easy_handle);
                    if (res != CURLE_OK) {
                        curl_easy_cleanup(easy_handle);
                    }
                    for (auto req = broker_reqs.begin(); req != broker_reqs.end();) {
                        if (req->second.curl == easy_handle) {
                            m_logger->Warning(kLogXrdClHttp, "Curl handle finished while a broker operation was outstanding");
                            m_conncall_errors.fetch_add(1, std::memory_order_relaxed);
                            req = broker_reqs.erase(req);
                        } else {
                            ++req;
                        }
                    }
                    m_op_map.erase(easy_handle);
                    running_handles -= 1;
                }
            }
        } while (msg);
        if (mres != CURLM_OK) break;
    }

    for (const auto &[handle, entry] : m_op_map) {
        const auto &[op, started_at] = entry;
        if (!op->IsDone()) {
            const auto err_num = mres == CURLM_OK ? ECANCELED : static_cast<int>(mres);
            const std::string err_msg = mres == CURLM_OK
                ? "Curl worker shut down before the operation completed"
                : curl_multi_strerror(mres);
            op->Fail(XrdCl::errInternal, err_num, err_msg);
            OpRecord(*op, OpKind::Error);
        }
        release_handle(op, handle);
    }
    m_op_map.clear();

    m_queue->ReleaseHandles();
    curl_multi_cleanup(multi_handle);
}

void
HandlerQueue::ResetInForkChild()
{
    XrdClHttp::ResetInForkChild(m_consumer_cv);
    XrdClHttp::ResetInForkChild(m_producer_cv);
}

void
CurlWorker::Shutdown()
{
    if (ReleaseInForkChild(m_self_tid, m_pid))
        return;
    m_queue->Shutdown();
    if (m_shutdown_pipe_w == -1) {
        m_logger->Debug(kLogXrdClHttp, "Curl worker shutdown prior to launch of thread");
        return;
    }
    close(m_shutdown_pipe_w);
    m_shutdown_pipe_w = -1;

    // wait for worker thread to exit
    m_self_tid.join();

    {
        std::unique_lock lk(m_worker_stats_mutex);
        m_workers_last_completed_cycle[m_stats_offset] = nullptr;
        m_workers_oldest_op[m_stats_offset] = nullptr;
    }
    m_logger->Debug(kLogXrdClHttp, "Curl worker thread shutdown has completed.");
}

void
CurlWorker::ShutdownAll()
{
    // In the child of a fork, the workers run only in the parent, and their
    // lock can be a copy which a thread of the parent held
    pid_t starter = m_workers_pid;
    if (starter != 0 && starter != getpid()) {
        for (auto &worker : m_workers)
            ReleaseInForkChild(worker->m_self_tid, worker->m_pid);
        return;
    }
    std::unique_lock lock(m_workers_mutex);
    for (auto &worker : m_workers) {
        worker->Shutdown();
    }
}

CurlWorker::initcontrol::initcontrol()
{
    curl_global_init(CURL_GLOBAL_DEFAULT);
}

CurlWorker::initcontrol::~initcontrol()
{
    ShutdownAll();
    curl_global_cleanup();
}
