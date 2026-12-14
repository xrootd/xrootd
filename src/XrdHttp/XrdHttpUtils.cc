//------------------------------------------------------------------------------
// This file is part of XrdHTTP: A pragmatic implementation of the
// HTTP/WebDAV protocol for the Xrootd framework
//
// Copyright (c) 2013 by European Organization for Nuclear Research (CERN)
// Author: Fabrizio Furano <furano@cern.ch>
// File Date: Apr 2013
//------------------------------------------------------------------------------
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
//------------------------------------------------------------------------------








/** @file  XrdHttpUtils.cc
 * @brief  Utility functions for XrdHTTP
 * @author Fabrizio Furano
 * @date   April 2013
 * 
 * 
 * 
 */


#include "XrdHttpUtils.hh"

#include <cstring>
#include <openssl/crypto.h>
#include <openssl/hmac.h>
#include <openssl/bio.h>
#include <openssl/buffer.h>
#include <openssl/err.h>
#include <openssl/ssl.h>
# include "sys/param.h"

#include <pthread.h>
#include <memory>
#include <string>
#include <vector>
#include <algorithm>

#include "XrdSec/XrdSecEntity.hh"
#include "XrdOuc/XrdOucString.hh"

// Encode an array of bytes to base64

void Tobase64(const unsigned char *input, int length, char *out) {
  BIO *bmem, *b64;
  BUF_MEM *bptr;

  if (!out) return;

  out[0] = '\0';

  b64 = BIO_new(BIO_f_base64());
  BIO_set_flags(b64, BIO_FLAGS_BASE64_NO_NL);
  bmem = BIO_new(BIO_s_mem());
  BIO_push(b64, bmem);
  BIO_write(b64, input, length);

  if (BIO_flush(b64) <= 0) {
    BIO_free_all(b64);
    return;
  }

  BIO_get_mem_ptr(b64, &bptr);


  memcpy(out, bptr->data, bptr->length);
  out[bptr->length] = '\0';

  BIO_free_all(b64);

  return;
}

void Tobase64(const std::vector<uint8_t> & input, std::string & base64Output) {
  BIO *bmem, *b64;
  BUF_MEM *bptr;

  base64Output.clear();

  if(input.empty()) {
    return;
  }

  b64 = BIO_new(BIO_f_base64());
  BIO_set_flags(b64, BIO_FLAGS_BASE64_NO_NL);
  bmem = BIO_new(BIO_s_mem());
  BIO_push(b64, bmem);
  BIO_write(b64, input.data(), input.size());

  if (BIO_flush(b64) <= 0) {
    BIO_free_all(b64);
    return;
  }

  BIO_get_mem_ptr(b64, &bptr);

  base64Output.assign(bptr->data,bptr->length);

  BIO_free_all(b64);
}

void base64ToBytes(const std::string & base64digest, std::vector<uint8_t> & outputBytes) {
  outputBytes.clear();

  if (base64digest.empty()) {
    return;
  }

  BIO *b64 = BIO_new(BIO_f_base64());
  BIO_set_flags(b64, BIO_FLAGS_BASE64_NO_NL); // match your encoder

  BIO *bmem = BIO_new_mem_buf(base64digest.data(), static_cast<int>(base64digest.size()));
  bmem = BIO_push(b64, bmem);

  // Estimate maximum size (base64 expands data by ~33%)
  std::vector<uint8_t> buffer(base64digest.size());

  int decodedLen = BIO_read(bmem, buffer.data(), static_cast<int>(buffer.size()));
  if (decodedLen > 0) {
    buffer.resize(decodedLen);
    outputBytes.swap(buffer);
  } else {
    outputBytes.clear(); // decoding failed
  }

  BIO_free_all(bmem);
}

void bytesToHex(const std::vector<uint8_t> & bytes, std::string & output) {
  static const char* lut = "0123456789abcdef";
  output.clear();
  output.reserve(bytes.size() * 2);
  for (uint8_t b : bytes) {
    output.push_back(lut[b >> 4]);
    output.push_back(lut[b & 0x0F]);
  }
}

void base64DecodeHex(const std::string & base64, std::string & hexOutput) {
  std::vector<uint8_t> bytes;
  base64ToBytes(base64,bytes);
  bytesToHex(bytes, hexOutput);
}


static int
char_to_int(int ch)
{
  unsigned char c = static_cast<unsigned char>(ch);
  if (std::isdigit(c)) {
    return c - '0';
  } else {
    c = ::tolower(c);
    if (c >= 'a' && c <= 'f') {
      return c - 'a' + 10;
    }
    return -1;
  }
}

bool Fromhexdigest(const std::string & hex, std::vector<uint8_t> & outputBytes) {
  if(hex.size() % 2 != 0) {
    return false;
  }

  outputBytes.reserve(hex.size() / 2);

  for(size_t i = 0; i < hex.size(); i += 2) {
    int upper = char_to_int(hex[i]);
    int lower = char_to_int(hex[i + 1]);
    if (upper < 0 || lower < 0) return false;
    outputBytes.push_back(static_cast<uint8_t>((upper << 4) + lower));
  }
  return true;
}


// Simple itoa function
std::string itos(long i) {
  char buf[128];
  sprintf(buf, "%ld", i);

  return buf;
}



// Home made implementation of strchrnul
char *mystrchrnul(const char *s, int c) {
  char *ptr = strchr((char *)s, c);

  if (!ptr)
    return strchr((char *)s, '\0');

  return ptr;
}



// Calculates the hash of the token of a redirect to cleartext HTTP. The
// target server applies each field of the token to the identity of the
// client, thus the hash covers each of them.
//
// - hash: filled with the hash in base64, or empty after an error
// - fn: the path of the request
// - request: the type of the request
// - secent: the identity of the client
// - tim: the time at which the token is made
// - key: the secret which the servers share
//
// Each field goes into the digest with a tag and its length. Thus a value
// cannot move to another field. The URL of the redirect cannot carry an empty
// value, because XrdOucEnv drops it. Thus an empty field is a field which is
// not there, on the two servers. The first bytes give the version of the
// format, so a token of an earlier format does not validate.

namespace {

// The bytes of the credentials which XrdHttpReq::appendOpaque() sends: up to
// the length of the credentials, or up to the first null byte
size_t tokenCredsSize(const XrdSecEntity &secent) {
  if (!secent.creds || secent.credslen <= 0) return 0;
  return strnlen(secent.creds, secent.credslen);
}

template <typename Update>
void hashTokenFields(Update update, const char *fn, kXR_int16 request,
                     const XrdSecEntity &secent, time_t tim) {
  static const char version[] = "xrdhttptk2";
  update(version, sizeof(version));

  auto field = [&update](char tag, const void *value, size_t size) {
    const unsigned char header[] = {
      static_cast<unsigned char>(tag),
      static_cast<unsigned char>(size >> 24), static_cast<unsigned char>(size >> 16),
      static_cast<unsigned char>(size >> 8), static_cast<unsigned char>(size)
    };
    update(header, sizeof(header));
    update(value, size);
  };

  auto text = [&field](char tag, const char *value) {
    if (value && *value) field(tag, value, strlen(value));
  };

  const unsigned char req[] = {
    static_cast<unsigned char>(static_cast<uint16_t>(request) >> 8),
    static_cast<unsigned char>(request)
  };
  const std::string time = std::to_string(static_cast<long long>(tim));

  text('p', fn);
  field('q', req, sizeof(req));
  text('n', secent.name);
  text('v', secent.vorg);
  text('h', secent.host);
  text('m', secent.moninfo);
  text('r', secent.role);
  text('g', secent.grps);
  text('e', secent.endorsements);
  if (const size_t size = tokenCredsSize(secent)) field('c', secent.creds, size);
  field('t', time.data(), time.size());
}

} // namespace

void calcHashes(
        char *hash,

        const char *fn,

        kXR_int16 request,

        XrdSecEntity *secent,

        time_t tim,

        const char *key) {

  unsigned char mdbuf[EVP_MAX_MD_SIZE];

  if (!hash) {
    return;
  }
  hash[0] = '\0';

  if (!key || !fn || !secent) {
    return;
  }

#if OPENSSL_VERSION_NUMBER >= 0x30000000L
  EVP_MAC *mac = EVP_MAC_fetch(nullptr, "HMAC", nullptr);
  if (!mac) {
    return;
  }

  EVP_MAC_CTX *ctx = EVP_MAC_CTX_new(mac);
  if (!ctx) {
    EVP_MAC_free(mac);
    return;
  }

  OSSL_PARAM params[2] = {
    OSSL_PARAM_construct_utf8_string("digest", (char*)"SHA256", 0),
    OSSL_PARAM_construct_end()
  };

  size_t len = 0;
  bool ok = EVP_MAC_init(ctx, (const unsigned char *) key, strlen(key), params);
  if (ok) {
    hashTokenFields([ctx](const void *data, size_t size) {
      EVP_MAC_update(ctx, static_cast<const unsigned char *>(data), size);
    }, fn, request, *secent, tim);
    ok = EVP_MAC_final(ctx, mdbuf, &len, EVP_MAX_MD_SIZE);
  }

  EVP_MAC_CTX_free(ctx);
  EVP_MAC_free(mac);
#else
  HMAC_CTX *ctx = HMAC_CTX_new();
  if (!ctx) {
    return;
  }

  unsigned int len = 0;
  bool ok = HMAC_Init_ex(ctx, (const void *) key, strlen(key), EVP_sha256(), 0);
  if (ok) {
    hashTokenFields([ctx](const void *data, size_t size) {
      HMAC_Update(ctx, static_cast<const unsigned char *>(data), size);
    }, fn, request, *secent, tim);
    ok = HMAC_Final(ctx, mdbuf, &len);
  }

  HMAC_CTX_free(ctx);
#endif

  if (ok) {
    Tobase64(mdbuf, len / 2, hash);
  }
}

int compareHash(
        const char *h1,
        const char *h2) {

  // An empty hash is the result of an error, thus it matches nothing
  if (!h1 || !h2 || !*h1)
    return 1;

  const size_t len = strlen(h1);
  if (len != strlen(h2))
    return 1;

  // The time of the comparison must not tell how much of a guess is right
  return CRYPTO_memcmp(h1, h2, len) ? 1 : 0;
}

// unquote a string and return a new one

char *unquote(char *str) {
  int l = strlen(str);
  char *r = (char *) malloc(l + 1);
  r[0] = '\0';
  int i, j = 0;

  for (i = 0; i < l; i++) {
    if (str[i] == '%') {
      if (i + 3 > l) {
        r[j] = '\0';
        return r;
      }
      char savec = str[i + 3];
      str[i + 3] = '\0';

      r[j] = strtol(str + i + 1, 0, 16);
      str[i + 3] = savec;

      i += 2;
    } else r[j] = str[i];

    j++;
  }

  r[j] = '\0';

  return r;

}

// Quote a string and return a new one

char *quote(const char *str) {
  int l = strlen(str);
  char *r = (char *) malloc(l*3 + 1);
  r[0] = '\0';
  int i, j = 0;

  for (i = 0; i < l; i++) {
    char c = str[i];

    switch (c) {
      case ' ':
        strcpy(r + j, "%20");
        j += 3;
        break;
      case '[':
        strcpy(r + j, "%5B");
        j += 3;
        break;
      case ']':
        strcpy(r + j, "%5D");
        j += 3;
        break;
      case ':':
        strcpy(r + j, "%3A");
        j += 3;
        break;
      // case '/':
      //   strcpy(r + j, "%2F");
      //   j += 3;
      //   break;
      case '#':
         strcpy(r + j, "%23");
         j += 3;
         break;
      case '\n':
        strcpy(r + j, "%0A");
        j += 3;
        break;
      case '\r':
        strcpy(r + j, "%0D");
        j += 3;
        break;
      case '=':
        strcpy(r + j, "%3D");
        j += 3;
        break;
      default:
        r[j++] = c;
    }
  }

  r[j] = '\0';

  return r;
}


// Escape a string and return a new one

char *escapeXML(const char *str) {
  int l = strlen(str);
  char *r = (char *) malloc(l*6 + 1);
  r[0] = '\0';
  int i, j = 0;
  
  for (i = 0; i < l; i++) {
    char c = str[i];
    
    switch (c) {
      case '"':
        strcpy(r + j, "&quot;");
        j += 6;
        break;
      case '&':
        strcpy(r + j, "&amp;");
        j += 5;
        break;
      case '<':
        strcpy(r + j, "&lt;");
        j += 4;
        break;
      case '>':
        strcpy(r + j, "&gt;");
        j += 4;
        break;
      case '\'':
        strcpy(r + j, "&apos;");
        j += 6;
        break;
      
      default:
        r[j++] = c;
    }
  }
  
  r[j] = '\0';
  
  return r;
}

int mapXrdErrToHttp(XErrorCode xrdError) {

  int errNo = XProtocol::toErrno(xrdError);
  return mapErrNoToHttp(errNo);

}

int mapErrNoToHttp(int errNo) {

  switch (errNo) {

    case EACCES:
    case EROFS:
    case EPERM:
      return HTTP_FORBIDDEN;

    case EAUTH:
      return HTTP_UNAUTHORIZED;

    case ENOENT:
      return HTTP_NOT_FOUND;

    case EEXIST:
    case EISDIR:
    case ENOTDIR:
    case ENOTEMPTY:
      return HTTP_CONFLICT;

    case EXDEV:
      return HTTP_UNPROCESSABLE_ENTITY;

    case ENAMETOOLONG:
      return HTTP_URI_TOO_LONG;

    case ELOOP:
      return HTTP_LOOP_DETECTED;

    case ENOSPC:
    case EDQUOT:
      return HTTP_INSUFFICIENT_STORAGE;

    case EFBIG:
      return HTTP_PAYLOAD_TOO_LARGE;

    case EINVAL:
    case EBADF:
    case EFAULT:
    case ENXIO:
    case ESPIPE:
    case EOVERFLOW:
      return HTTP_BAD_REQUEST;

    case ENOTSUP: // EOPNOTSUPP
      return HTTP_NOT_IMPLEMENTED;

    case EBUSY:
    case EAGAIN:
    case EINTR:
    case ENOMEM:
    case EMFILE:
    case ENFILE:
    case ETXTBSY:
      return HTTP_SERVICE_UNAVAILABLE;

    case ETIMEDOUT:
      return HTTP_GATEWAY_TIMEOUT;

    case ECONNREFUSED:
    case ECONNRESET:
    case ENETDOWN:
    case ENETUNREACH:
    case EHOSTUNREACH:
    case EPIPE:
      return HTTP_BAD_GATEWAY;

    default:
      return HTTP_INTERNAL_SERVER_ERROR;
  }
}

std::string httpStatusToString(int status) {
  switch (status) {
    // 1xx Informational
    case 100: return "Continue";
    case 101: return "Switching Protocols";
    case 102: return "Processing";
    case 103: return "Early Hints";

    // 2xx Success
    case 200: return "OK";
    case 201: return "Created";
    case 202: return "Accepted";
    case 203: return "Non-Authoritative Information";
    case 204: return "No Content";
    case 205: return "Reset Content";
    case 206: return "Partial Content";
    case 207: return "Multi-Status";
    case 208: return "Already Reported";
    case 226: return "IM Used";

    // 3xx Redirection
    case 300: return "Multiple Choices";
    case 301: return "Moved Permanently";
    case 302: return "Found";
    case 303: return "See Other";
    case 304: return "Not Modified";
    case 305: return "Use Proxy";
    case 307: return "Temporary Redirect";
    case 308: return "Permanent Redirect";

    // 4xx Client Errors
    case 400: return "Bad Request";
    case 401: return "Unauthorized";
    case 402: return "Payment Required";
    case 403: return "Forbidden";
    case 404: return "Not Found";
    case 405: return "Method Not Allowed";
    case 406: return "Not Acceptable";
    case 407: return "Proxy Authentication Required";
    case 408: return "Request Timeout";
    case 409: return "Conflict";
    case 410: return "Gone";
    case 411: return "Length Required";
    case 412: return "Precondition Failed";
    case 413: return "Payload Too Large";
    case 414: return "URI Too Long";
    case 415: return "Unsupported Media Type";
    case 416: return "Range Not Satisfiable";
    case 417: return "Expectation Failed";
    case 418: return "I'm a teapot";
    case 421: return "Misdirected Request";
    case 422: return "Unprocessable Entity";
    case 423: return "Locked";
    case 424: return "Failed Dependency";
    case 425: return "Too Early";
    case 426: return "Upgrade Required";
    case 428: return "Precondition Required";
    case 429: return "Too Many Requests";
    case 431: return "Request Header Fields Too Large";
    case 451: return "Unavailable For Legal Reasons";

    // 5xx Server Errors
    case 500: return "Internal Server Error";
    case 501: return "Not Implemented";
    case 502: return "Bad Gateway";
    case 503: return "Service Unavailable";
    case 504: return "Gateway Timeout";
    case 505: return "HTTP Version Not Supported";
    case 506: return "Variant Also Negotiates";
    case 507: return "Insufficient Storage";
    case 508: return "Loop Detected";
    case 510: return "Not Extended";
    case 511: return "Network Authentication Required";

    default:
      switch (status) {
        case 100 ... 199: return "Informational";
        case 200 ... 299: return "Success";
        case 300 ... 399: return "Redirection";
        case 400 ... 499: return "Client Error";
        case 500 ... 599: return "Server Error";
        default: return "Unknown";
      }
  }
}

std::string httpPathFromAbsoluteUrl(const char *hname) {
  std::string path = "/";
  if (hname) {
    if (const char *scheme = strstr(hname, "://")) {
      if (const char *urlPath = strchr(scheme + 3, '/'))
        path = urlPath;
    }
  }
  return path;
}

std::string httpCollapseSlashes(std::string path) {
  // Erase one character at a time without advancing, so "///a" becomes "/a".
  for (size_t pos = 0; (pos = path.find("//", pos)) != std::string::npos; )
    path.erase(pos, 1);
  return path;
}

std::string httpBuildRedirectLocation(bool destHttps, int port, const char *hname,
                                      const char *encodedResource) {
  std::string out;
  // Same rule as XRootD: port < 0 => hname is a full scheme://… URL.
  const bool fullUrl = (port < 0);
  if (fullUrl)
    out = "Location: ";
  else if (destHttps)
    out = "Location: https://";
  else
    out = "Location: http://";

  if (hname)
    out += hname;

  if (port > 0) {
    out += ':';
    out += std::to_string(port);
  }

  if (!fullUrl && encodedResource)
    out += encodedResource;

  return out;
}
