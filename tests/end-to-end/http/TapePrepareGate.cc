// Copyright (c) 2026 by the XRootD Collaboration. LGPL-3.0-or-later.
// Test-only prepare wrapper. Hold the response after a request is admitted.
#include "XrdOfs/XrdOfsPrepare.hh"
#include "XrdOuc/XrdOucErrInfo.hh"
#include "XrdSfs/XrdSfsInterface.hh"
#include "XrdVersion.hh"

#include <chrono>
#include <fstream>
#include <thread>
#include <utility>
#include <unistd.h>

namespace {
class PrepareGate final : public XrdOfsPrepare {
public:
  PrepareGate(XrdOfsPrepare &inner, std::string directory)
    : inner(inner), directory(std::move(directory)) {}

  int begin(XrdSfsPrep &args, XrdOucErrInfo &error, const XrdSecEntity *client) override {
    const int rc = inner.begin(args, error, client);
    if (rc != SFS_DATA || access((directory + "/armed").c_str(), F_OK)) return rc;
    std::ofstream(directory + "/admitted").put('\n');
    const auto release = directory + "/release";
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(15);
    while (access(release.c_str(), F_OK)) {
      if (std::chrono::steady_clock::now() >= deadline) {
        error.setErrInfo(ETIMEDOUT, "test prepare gate timed out");
        return SFS_ERROR;
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return rc;
  }

  int cancel(XrdSfsPrep &args, XrdOucErrInfo &error, const XrdSecEntity *client) override {
    return inner.cancel(args, error, client);
  }

  int query(XrdSfsPrep &args, XrdOucErrInfo &error, const XrdSecEntity *client) override {
    return inner.query(args, error, client);
  }

private:
  XrdOfsPrepare &inner;
  std::string directory;
};
}

extern "C" XrdOfsPrepare *XrdOfsAddPrepare(XrdOfsAddPrepareArguments) {
  return prepP && parms && *parms ? new PrepareGate(*prepP, parms) : nullptr;
}
XrdVERSIONINFO(XrdOfsAddPrepare, PrepTestGate);
