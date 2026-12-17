
#include <string>
#include <utility>
#include <vector>
#include <memory>
#include <chrono>
#include <mutex>
#include <system_error>
#ifdef XRD_PREP_GPI_TESTING
#include <functional>
#endif

#include <stdio.h>
#include <poll.h>
#include <sys/wait.h>
#include <unistd.h>

#include "Xrd/XrdJob.hh"
#include "Xrd/XrdScheduler.hh"

#include "XrdOfs/XrdOfsPrepare.hh"

#include "XrdOss/XrdOss.hh"

#include "XrdOuc/XrdOuca2x.hh"
#include "XrdOuc/XrdOucBuffer.hh"
#include "XrdOuc/XrdOucEnv.hh"
#include "XrdOuc/XrdOucErrInfo.hh"
#include "XrdOuc/XrdOucGatherConf.hh"
#include "XrdOuc/XrdOucProg.hh"
#include "XrdOuc/XrdOucStream.hh"
#include "XrdOuc/XrdOucString.hh"
#include "XrdOuc/XrdOucTList.hh"

#include "XrdSec/XrdSecEntity.hh"

#include "XrdSfs/XrdSfsInterface.hh"

#include "XrdSys/XrdSysError.hh"
#include "XrdSys/XrdSysE2T.hh"
#include "XrdSys/XrdSysPthread.hh"
#include "XrdSys/XrdSysTrace.hh"

#include "XrdVersion.hh"

/******************************************************************************/
/*                                M a c r o s                                 */
/******************************************************************************/

#define DEBUG(usr,x) if (Debug) SYSTRACE(SysTrace.,usr,EPName,0,x)

#define EPNAME(x) const char *EPName=x
  
/******************************************************************************/
/*                     X r d O f s P r e p G P I R e a l                      */
/******************************************************************************/
/******************************************************************************/
/*                         L o c a l   S t a t i c s                          */
/******************************************************************************/

namespace XrdOfsPrepGPIReal
{
XrdSysMutex      gpiMutex;

XrdOucBuffPool  *bPool    = nullptr;

XrdOss          *ossP     = 0;
XrdScheduler    *schedP   = 0;
XrdSysError     *eLog     = 0;
XrdOucProg      *pgmObj   = 0;

// Use a monotonic pthread wait even on standard libraries whose timed
// condition_variable falls back to CLOCK_REALTIME.
//
static std::chrono::nanoseconds QueryTime()
{
   timespec now;
   if (clock_gettime(CLOCK_MONOTONIC, &now))
      throw std::system_error(errno, std::generic_category(), "prepare query clock");
   return std::chrono::seconds(now.tv_sec) + std::chrono::nanoseconds(now.tv_nsec);
}

class QueryCondition
{
public:
   QueryCondition()
   {
#ifdef __APPLE__
      const int rc = pthread_cond_init(&condition, nullptr);
#else
      pthread_condattr_t attrs;
      int rc = pthread_condattr_init(&attrs);
      if (rc) throw std::system_error(rc, std::generic_category(), "prepare query wait");
      rc = pthread_condattr_setclock(&attrs, CLOCK_MONOTONIC);
      if (!rc) rc = pthread_cond_init(&condition, &attrs);
      pthread_condattr_destroy(&attrs);
#endif
      if (rc) throw std::system_error(rc, std::generic_category(), "prepare query wait");
   }

   ~QueryCondition() {pthread_cond_destroy(&condition);}

   int WaitUntil(std::mutex &mutex, std::chrono::nanoseconds deadline)
   {
#ifdef __APPLE__
      // Darwin exposes a relative monotonic wait. Recompute the remainder
      // against the same deadline after each wakeup.
      const auto time = deadline - QueryTime();
      if (time <= std::chrono::nanoseconds::zero()) return ETIMEDOUT;
#else
      const auto time = deadline;
#endif
      const auto seconds = std::chrono::duration_cast<std::chrono::seconds>(time);
      const timespec until{static_cast<time_t>(seconds.count()),
                           static_cast<long>((time - seconds).count())};
#ifdef __APPLE__
      return pthread_cond_timedwait_relative_np(&condition, mutex.native_handle(), &until);
#else
      return pthread_cond_timedwait(&condition, mutex.native_handle(), &until);
#endif
   }

   void Signal() {pthread_cond_signal(&condition);}

#ifdef XRD_PREP_GPI_TESTING
   void Broadcast() {pthread_cond_broadcast(&condition);}
#endif

private:
   pthread_cond_t condition;
};

std::mutex       qryMutex;
static QueryCondition qryCond;
int              qryAllow = 8;   // Protected by qryMutex
static int       qryMaxWT = 33;  // Maximum query admission wait (seconds)
static const int defaultRunWait = 60;
static int       runWait = defaultRunWait; // Maximum helper execution time (seconds)
#ifdef XRD_PREP_GPI_TESTING
int              qryWait = 0;
void WakeQueryWaitersForTest() {qryCond.Broadcast();}
#endif

int              maxFiles = 48;
int              maxResp  = XrdOucEI::Max_Error_Len;

bool             addCGI   = false;
bool             Debug    = false;
bool             initialized = false;
#ifdef XRD_PREP_GPI_TESTING
void (*BeforeTraceForTest)() = nullptr;
std::function<void()> BeforeIdleReturnForTest;
#endif
bool             usePFN   = false;
char             okReq    = 0;

static const int okCancel = 0x01;
static const int okEvict  = 0x02;
static const int okPrep   = 0x04;
static const int okQuery  = 0x08;
static const int okStage  = 0x10;
static const int okAll    = 0x1f;

XrdSysTrace SysTrace("PrepGPI");
}
  
using namespace XrdOfsPrepGPIReal;
  
/******************************************************************************/
/*                           P r e p R e q u e s t                            */
/******************************************************************************/

namespace XrdOfsPrepGPIReal
{
struct PrepRequest
      {       PrepRequest *next;
       static PrepRequest *First;
       static PrepRequest *Last;


       static const int envSZ = 4;
       static const int argSZ = 12;

       const char  *argVec[argSZ];
       int          argCnt;
       int          envCnt;
       const char  *envVec[envSZ];

             char  *reqID;
       const char  *reqName;
       const char  *tID;

       std::vector<std::string> argMem;
       std::vector<std::string> envMem;

       const char *Info(char *bP, int bL)
                   {snprintf(bP, bL, "%s %s %s", tID, reqName, reqID);
                    return bP;
                   }

       PrepRequest() : next(0), argCnt(0), envCnt(0), reqID(0),
                       reqName("?"), tID("anon") {}
      ~PrepRequest() {if (reqID) free(reqID);}
};

PrepRequest *PrepRequest::First = 0;
PrepRequest *PrepRequest::Last  = 0;

}
  
/******************************************************************************/
/*                              P r e p G R u n                               */
/******************************************************************************/
  
namespace XrdOfsPrepGPIReal
{
class PrepGRun : public XrdJob
{
public:

void      DoIt() override;

void      Run(PrepRequest &req) {Run(req, nullptr, 0);}
int       Run(PrepRequest &req, char *bP, int bL);

void      Sched(PrepRequest *rP) {reqP = rP;
                                  schedP->Schedule(this);
                                 }

          PrepGRun(XrdOucProg &pgm) : prepProg(pgm) {}
         ~PrepGRun() override = default; // Pooled workers live until process exit;
                                         // the query owner deletes its runner.

       PrepGRun *next;
static PrepGRun *Q;

private:

using Clock = std::chrono::steady_clock;

int       Capture(PrepRequest &req, XrdOucStream &cmd, char *bP, int bL,
                  Clock::time_point deadline);
void      makeArgs(PrepRequest &req, const char *argVec[]);

PrepRequest *reqP = nullptr;
XrdOucProg  &prepProg;
};

PrepGRun *PrepGRun::Q = 0;

// A killed child can still be in the kernel. Reap it without holding a
// prepare worker or query slot while the kernel releases it.
class PrepChildReaper : public XrdJob
{
public:
   explicit PrepChildReaper(pid_t pid) : child(pid) {}

   void DoIt() override
   {
      const pid_t rc = waitpid(child, nullptr, WNOHANG);
      if (!rc || (rc < 0 && errno == EINTR))
         schedP->Schedule(this, time(nullptr) + 1);
      else delete this;
   }

private:
   pid_t child;
};
}

/******************************************************************************/
/* Private:            P r e p G R u n : : C a p t u r e                      */
/******************************************************************************/

namespace XrdOfsPrepGPIReal
{
int PrepGRun::Capture(PrepRequest &req, XrdOucStream &cmd, char *bP, int bL,
                      Clock::time_point deadline)
{
   EPNAME("Capture");
   static const int bReserve = 40;
   const int fd = cmd.FDNum();

// Make sure the buffer length is the minimum we need and the stream is valid.
//
   if ((bP && bL < 256) || fd < 0)
      {char ib[512];
       eLog->Emsg("PrepGRun","Prep exec for",req.Info(ib,sizeof(ib)),
                             "failed; invalid buffer size or stream.");
       return -EINVAL;
      }

// Keep the historical reserved tail in query response buffers.
//
   const int capacity = bP ? bL - bReserve : 0;
   int captured = 0;
   bool isTrunc = false;
   char drainBuf[1024];

// Echo captured and discarded lines without modifying the response bytes.
// Bound partial debug lines so even unbounded output cannot grow this buffer.
//
   std::string traceLine;
   const char *traceMarker = bP ? " +=> " : " ==> ";
   auto flushTrace = [&]() {
       DEBUG(req.tID, traceMarker << traceLine);
       traceLine.clear();
   };
   auto traceOutput = [&](const char *data, size_t size) {
       if (!Debug) return;
       for (size_t i = 0; i < size; ++i) {
           if (data[i] == '\n') flushTrace();
           else {
               traceLine += data[i];
               if (traceLine.size() == sizeof(drainBuf)) flushTrace();
           }
       }
   };

// Capture raw output, preserving whitespace and the last byte. Drain the
// rest so the child can finish, and trace any discarded query output.
//
   while (true)
      {const auto remaining = deadline - Clock::now();
       if (remaining <= Clock::duration::zero()) return -ETIMEDOUT;
       const auto wait = std::chrono::ceil<std::chrono::milliseconds>(remaining);
       pollfd output{fd, POLLIN, 0};
       const int ready = poll(&output, 1, static_cast<int>(wait.count()));
       if (!ready) return -ETIMEDOUT;
       if (ready < 0)
          {if (errno == EINTR) continue;
           return -errno;
          }
       if (!(output.revents & (POLLIN | POLLHUP))) return -EIO;

       const bool capture = captured < capacity;
       char *dest = capture ? bP + captured : drainBuf;
       const size_t available = capture ? capacity - captured : sizeof(drainBuf);
       const ssize_t n = read(fd, dest, available);
       if (n < 0)
          {if (errno == EINTR) continue;
           return -errno;
          }
       if (n == 0) break;

       if (capture) captured += n;
          else if (bP && !isTrunc)
                  {if (!traceLine.empty()) flushTrace();
                   traceMarker = " -=> ";
                   isTrunc = true;
                  }
       traceOutput(dest, n);
      }
   if (!traceLine.empty()) flushTrace();

   if (!bP) return 0;

// Fail rather than returning a partial response as successful.
//
   DEBUG(req.tID, "captured " << captured << " bytes of output" << (isTrunc ? " (truncated)" : ""));
   if (isTrunc) return -EOVERFLOW;

// Append the terminator after the payload and include it in the wire length.
// Raw capture does not insert a newline to replace.
//
   if (!captured) captured = snprintf(bP, bL, "No information available.");
   bP[captured] = 0;
   return captured + 1;
}
}
  
/******************************************************************************/
/*                        P r e p G R u n : : D o I t                         */
/******************************************************************************/
  
namespace XrdOfsPrepGPIReal
{
void PrepGRun::DoIt()
{
// Run as many requests as we can. Once this runner goes back to the free
// list a submitter may overwrite reqP before DoIt returns. Keep the dequeued
// request local to this invocation.
//
   PrepRequest *request = std::exchange(reqP, nullptr);
   do
      {Run(*request);
       delete request;

       gpiMutex.Lock();
       if ((request = PrepRequest::First))
          {PrepRequest::First = request->next;
           if (!PrepRequest::First) PrepRequest::Last = nullptr;
          } else {
           next = Q;
           Q = this;
          }
       gpiMutex.UnLock();
      } while (request);
#ifdef XRD_PREP_GPI_TESTING
   if (BeforeIdleReturnForTest) BeforeIdleReturnForTest();
#endif
}
}

/******************************************************************************/
/* Private:           P r e p G R u n : : m a k e A r g s                     */
/******************************************************************************/
  
namespace XrdOfsPrepGPIReal
{
void PrepGRun::makeArgs(PrepRequest &req, const char *argVec[])
{

// Copy front arguments
//
   memcpy(argVec, req.argVec, req.argCnt*sizeof(char*));

// Copy over all the allocated arguments
//
   int j = req.argCnt;
   for (int i = 0; i < (int)req.argMem.size(); i++)
       argVec[j++] = req.argMem[i].c_str();
}
}
  
/******************************************************************************/
/*                         P r e p G R u n : : R u n                          */
/******************************************************************************/
  
namespace XrdOfsPrepGPIReal
{
int PrepGRun::Run(PrepRequest &req, char *bP, int bL)
{
   EPNAME("Run");
   XrdOucStream cmd;
   int bytes = 0;

// Allocate a arg vector of appropriate size
//
   int n = req.argCnt + req.argMem.size();
   const char **argVec = (const char **)alloca((n+2) * sizeof(char*));

// Fill the vector
//
   makeArgs(req, argVec);

// Do some debugging
//
   DEBUG(req.tID,"Starting prep for "<<req.reqName<<' '<<req.reqID);

// Invoke the program
//
   const auto deadline = Clock::now() + std::chrono::seconds(runWait);
   int rc = prepProg.Run(&cmd, argVec, n, req.envVec);

// Drain or capture any output
//
   if (!rc)
      {DEBUG(req.tID, req.reqName<<' '<<req.reqID<<" output:");
       // GPI sends data in argv and the environment. Close the child's stdin
       // before reading stdout so a helper waiting for input can see EOF.
       cmd.CloseInput();
       bytes = Capture(req, cmd, bP, bL, deadline);
       if (bytes >= 0 || bytes == -EOVERFLOW)
          {const int status = cmd.WaitUntil(deadline);
           if (status < 0) rc = status;
              else if (WIFSIGNALED(status))
                      {eLog->Emsg("PrepGRun", "Prepare helper killed by signal",
                                  std::to_string(WTERMSIG(status)).c_str());
                       rc = -ECANCELED;
                      }
              else if (WIFEXITED(status) && WEXITSTATUS(status))
                      {eLog->Emsg("PrepGRun", "Prepare helper exited with status",
                                  std::to_string(WEXITSTATUS(status)).c_str());
                       rc = -ECANCELED;
                      }
              else if (bytes < 0) rc = bytes;
          }
          else rc = bytes;
      }

// Document unsuccessful end
//
   if (rc)
      {char ib[512];
       const pid_t child = cmd.Terminate();
       if (child > 0) (new PrepChildReaper(child))->DoIt();
       eLog->Emsg("PrepGRun", -rc, "execute prepare helper for", req.Info(ib,sizeof(ib)));
      }
   cmd.Close();

// Return the error, success or number of bytes
//
   return rc ? rc : bytes;
}
}

/******************************************************************************/
/*                               P r e p G P I                                */
/******************************************************************************/
  
namespace XrdOfsPrepGPIReal
{
class PrepGPI : public XrdOfsPrepare
{
public:

int            begin(      XrdSfsPrep      &pargs,
                           XrdOucErrInfo   &eInfo,
                     const XrdSecEntity    *client = 0) override;

int            cancel(      XrdSfsPrep     &pargs,
                            XrdOucErrInfo  &eInfo,
                      const XrdSecEntity   *client = 0) override;

int            query(      XrdSfsPrep      &pargs,
                           XrdOucErrInfo   &eInfo,
                     const XrdSecEntity    *client = 0) override;

               PrepGPI(PrepGRun &gRun) : qryRunner(gRun) {}

virtual       ~PrepGPI() {delete &qryRunner;}

private:
const char  *ApplyN2N(const char *tid, const char *path, char *buff, int blen);
std::unique_ptr<PrepRequest> Assemble(XrdOucErrInfo &eInfo, const char *tid,
                                      const char *reqName, XrdSfsPrep &pargs,
                                      const char *xOpt);
bool         reqFind(const char *reqid, PrepRequest *&rPP, PrepRequest *&rP,
                     bool del=false, bool locked=false);
int          RetErr(XrdOucErrInfo &eInfo, int rc, const char *txt1,
                                                  const char *txt2);
int          Xeq(std::unique_ptr<PrepRequest> request);

PrepGRun    &qryRunner;
};
}

/******************************************************************************/
/* Private:            P r e p G P I : : A p p l y N 2 N                      */
/******************************************************************************/

namespace XrdOfsPrepGPIReal
{
const char *PrepGPI::ApplyN2N(const char *tid, const char *path, char *buff,
                              int blen)
{
   int rc;

// Translate this path
//
   const char *pfn = ossP->Lfn2Pfn(path, buff, blen, rc);

// Diagnose any errors
//
   if (rc)
      {char buff[1024];
       snprintf(buff, sizeof(buff), "handle %s path", tid);
       eLog->Emsg("PrepGPI", rc, buff, path);
       pfn = 0;
      }

// Return result
//
   return pfn;
}
}
  
/******************************************************************************/
/* Private:            P r e p G P I : : A s s e m b l e                      */
/******************************************************************************/
  
namespace XrdOfsPrepGPIReal
{
std::unique_ptr<PrepRequest> PrepGPI::Assemble(XrdOucErrInfo &eInfo, const char *tid,
                                                const char *reqName, XrdSfsPrep &pargs,
                                                const char *xOpt)
{
   int n;
   char buff[1024];

// Count the number of paths and size the vector to hold all of them
//
   XrdOucTList *pP = pargs.paths;
   n = 0;
   const char *excessPath = 0;
   while(pP) {if (++n == maxFiles + 1) excessPath = pP->text;
              pP = pP->next;
             }

// Make sure we don't have too many files here
//
   if (n > maxFiles)
      {snprintf(buff, sizeof(buff), "%d files (limit %d; first excess path %s)",
                n, maxFiles, excessPath);
       RetErr(eInfo, E2BIG, reqName, buff);
       return nullptr;
      }

// Size the vector to accommodate the file arguments
//
   auto rP = std::make_unique<PrepRequest>();
   rP->argMem.reserve(n);

// Add trace ID to the environment, this is always the first element.
//                               0123456789012
   snprintf(buff, sizeof(buff), "XRDPREP_TID=%s", tid);
   rP->envMem.emplace_back(buff);

// Insert options and envars for request:
//  -a -C -n {fin | rdy} -p <n> -w -- <rid> <reqname> [<file> [...]]
//   1  2  3  4           5 6   7  8  9     10
//
//  Envars: XRDPREP_COLOC XRDPREP_NOTIFY XRDPREP_TID
//
   while(*xOpt)
        {switch(*xOpt)
            {case 'a': if (pargs.opts & Prep_FRESH)
                          rP->argVec[rP->argCnt++] = "-a";
                       break;
             case 'C': if (!(pargs.opts & Prep_COLOC)
                       ||  !pargs.paths || !pargs.paths->next) break;
                       snprintf(buff, sizeof(buff), "XRDPREP_COLOC=%s",
                                      pargs.paths->text);
                       rP->envMem.emplace_back(buff);
                       rP->argVec[rP->argCnt++] = "-C";
                       break;
             case 'n': if (!pargs.notify || !*pargs.notify) break;
                       snprintf(buff, sizeof(buff), "XRDPREP_NOTIFY=%s",
                                      pargs.notify);
                       rP->envMem.emplace_back(buff);
                       rP->argVec[rP->argCnt++] = "-n";
                       rP->argVec[rP->argCnt++] = (pargs.opts & Prep_SENDERR ?
                                                                "fin" : "rdy");
                       break;
             case 'p': n = pargs.opts & Prep_PMASK;
                       rP->argVec[rP->argCnt++] = "-p";
                            if (n == 0) rP->argVec[rP->argCnt++] = "0";
                       else if (n == 1) rP->argVec[rP->argCnt++] = "1";
                       else if (n == 2) rP->argVec[rP->argCnt++] = "2";
                       else             rP->argVec[rP->argCnt++] = "3";
                       break;
             case 'w': if (pargs.opts & Prep_WMODE)
                          rP->argVec[rP->argCnt++] = "-w";
                       break;
             default:  break;
            }
         xOpt++;
        }

// Complete the envVec as now no objects will be relocated in envMem
//
   for (n = 0; n < (int)rP->envMem.size(); n++)
       rP->envVec[n] = rP->envMem[n].c_str();
   rP->envVec[n] = 0;

// Extract out the trace ID
//
   rP->tID = rP->envMem[0].c_str() + 12;

// Add request id to the argument list
//
   rP->argVec[rP->argCnt++] = "--";
   rP->reqID = strdup(pargs.reqid);
   rP->argVec[rP->argCnt++] = rP->reqID;

// Add request name in the argument list
//
   rP->reqName = reqName;
   rP->argVec[rP->argCnt++] = reqName;

// A query or cancel may carry only a request ID. begin() separately requires
// paths for prepare, stage and evict.
//
   if (!pargs.paths) return rP;

// CGI is optional. With -cgi, keep its entries aligned with the path list,
// including empty and missing values.
//
   XrdOucTList *cP = addCGI ? pargs.oinfo : nullptr;
   char pBuff[8192];
   for (pP = pargs.paths; pP; pP = pP->next)
      {const char *path = usePFN ? ApplyN2N(tid, pP->text, buff, sizeof(buff))
                                 : pP->text;
       if (!path)
          {RetErr(eInfo, EINVAL, reqName, pP->text);
           return nullptr;
          }
       if (cP && cP->text && *cP->text)
          {const int length = snprintf(pBuff, sizeof(pBuff), "%s?%s", path, cP->text);
           if (length < 0 || length >= static_cast<int>(sizeof(pBuff)))
              {snprintf(buff, sizeof(buff),
                        "path %s (path and CGI exceed %zu bytes)",
                        pP->text, sizeof(pBuff) - 1);
               RetErr(eInfo, E2BIG, reqName, buff);
               return nullptr;
              }
           path = pBuff;
          }
       rP->argMem.emplace_back(path);
       if (cP) cP = cP->next;
      }

// All done return the request object
//
   return rP;
}
}

/******************************************************************************/
/*                        P r e p G P I : : b e g i n                         */
/******************************************************************************/

namespace XrdOfsPrepGPIReal
{
int PrepGPI::begin(      XrdSfsPrep      &pargs,
                         XrdOucErrInfo   &eInfo,
                   const XrdSecEntity    *client)
{
   const char *reqName, *reqOpts, *tid = (client ? client->tident : "anon");
   bool ignore;

// Establish the actual request
//
        if (pargs.opts & Prep_EVICT)
           {reqName = "evict";
            reqOpts = "";
            ignore  = (okReq & okEvict) == 0;
           }
   else if (pargs.opts & Prep_STAGE)
           {reqName = "stage";
            reqOpts = "Cnpw";
            ignore  = (okReq & okStage) == 0;
           }
   else    {reqName = "prep";
            reqOpts = "Cnpw";
            ignore  = (okReq & okPrep)  == 0;
           }

// Check if this operation is supported
//
   if (ignore) return RetErr(eInfo, ENOTSUP, "process", reqName);

// Get a request request object
//
   auto request = Assemble(eInfo, tid, reqName, pargs, reqOpts);

// If we didn't get one or if there are no paths selected, complain
//
   if (!request) return SFS_ERROR;
   if (request->argMem.empty()) return RetErr(eInfo, EINVAL, reqName, "files");

// Either run or queue this request and return
//
   return Xeq(std::move(request));
}
}

/******************************************************************************/
/*                       P r e p G P I : : c a n c e l                        */
/******************************************************************************/

namespace XrdOfsPrepGPIReal
{
int PrepGPI::cancel(      XrdSfsPrep      &pargs,
                          XrdOucErrInfo   &eInfo,
                    const XrdSecEntity    *client)
{
   const char *tid = (client ? client->tident : "anon");

// If the attached program does no know how to handle cancel, do the minimal
// thing and remove the request from the waiting queue if it is there.
//
   if (!(okReq & okCancel))
      {PrepRequest *rPP, *rP;
       int bL;
       char *bP = eInfo.getMsgBuff(bL);
       if (reqFind(pargs.reqid, rPP, rP, true))
          {bL = snprintf(bP, bL, "Request %s cancelled.", pargs.reqid);
          } else {
           bL = snprintf(bP, bL, "Request %s not cancellable.", pargs.reqid);
          }
       eInfo.setErrCode(bL);
       return SFS_DATA;
      }

// Get a request request object
//
   auto request = Assemble(eInfo, tid, "cancel", pargs, "n");

// A request ID alone is enough to cancel. Assembly reports any errors.
//
   if (!request) return SFS_ERROR;

// Either run or queue this request and return
//
   return Xeq(std::move(request));
}
}
  
/******************************************************************************/
/*                        P r e p G P I : : q u e r y                         */
/******************************************************************************/

namespace XrdOfsPrepGPIReal
{
int PrepGPI::query(      XrdSfsPrep      &pargs,
                         XrdOucErrInfo   &eInfo,
                   const XrdSecEntity    *client)
{
   EPNAME("Query");
   struct OucBuffer {XrdOucBuffer *pBuff;
                                   OucBuffer() : pBuff(0) {}
                                  ~OucBuffer() {if (pBuff) pBuff->Recycle();}
                    } OucBuff;
   const char *tid = (client ? client->tident : "anon");
   int rc, bL;
   char *bP = eInfo.getMsgBuff(bL);

// If the attached program does no know how to handle cancel, do the minimal
// thing and remove the request from the waiting queue if it is there.
//
   if (!(okReq & okQuery))
      {PrepRequest *rPP, *rP;
       if (reqFind(pargs.reqid, rPP, rP))
          {bL = snprintf(bP, bL, "Request %s queued.", pargs.reqid)+1;
          } else {
           bL = snprintf(bP, bL, "Request %s not queued.", pargs.reqid)+1;
          }
       eInfo.setErrCode(bL);
       return SFS_DATA;
      }

// Get a request object. A query may consist of a request ID alone.
//
   auto request = Assemble(eInfo, tid, "query", pargs, "");
   if (!request) return SFS_ERROR;

// Wait for a slot using one deadline across all wakeups. Even if a slot
// becomes free while we reacquire the mutex, reject an expired waiter.
//
   {
      std::unique_lock<std::mutex> lock(qryMutex);
      if (!qryAllow)
         {const auto deadline = QueryTime() + std::chrono::seconds(qryMaxWT);
          DEBUG(tid, "Waiting to launch query " << request->reqID);
#ifdef XRD_PREP_GPI_TESTING
          ++qryWait;
#endif
          int waitError = 0;
          while (!qryAllow && !waitError && QueryTime() < deadline)
             waitError = qryCond.WaitUntil(qryMutex, deadline);
#ifdef XRD_PREP_GPI_TESTING
          --qryWait;
#endif
          if (waitError || QueryTime() >= deadline)
             {if (qryAllow) qryCond.Signal();
              return RetErr(eInfo, waitError ? waitError : ETIMEDOUT, "query", "request");
             }
         }
      --qryAllow;
   }

   struct QuerySlot {
       ~QuerySlot() {
           std::lock_guard<std::mutex> lock(qryMutex);
           ++qryAllow;
           qryCond.Signal();
       }
   } slot;

// Allocate a large response buffer only after admission. A smaller buffer
// would silently lower the configured response limit.
//
   if (bPool)
      {OucBuff.pBuff = bPool->Alloc(maxResp);
       if (!OucBuff.pBuff) return RetErr(eInfo, ENOMEM, "allocate", "query response");
       bP = OucBuff.pBuff->Buffer();
       bL = maxResp;
      }

// Run the query.
//
   rc = qryRunner.Run(*request, bP, bL);

// See if this ended in an error
//
   if (rc <= 0) return RetErr(eInfo, rc == -ETIMEDOUT ? ETIMEDOUT : ECANCELED,
                              "query", "request");

// Return response
//
   if (!OucBuff.pBuff) eInfo.setErrCode(rc);
      else {OucBuff.pBuff->SetLen(rc);
            eInfo.setErrInfo(rc, OucBuff.pBuff);
            OucBuff.pBuff = 0;
           }
   return SFS_DATA;
}
}

/******************************************************************************/
/* Private:             P r e p G P I : : r e q F i n d                       */
/******************************************************************************/

namespace XrdOfsPrepGPIReal
{
bool PrepGPI::reqFind(const char *reqid, PrepRequest *&rPP, PrepRequest *&rP,
                    bool del, bool locked)
{
// Even thougth "*' requestid's can be queued they cannot be subject to find
//
   if (!strcmp("*", reqid)) return false;

// Handle locking
//
   if (!locked) gpiMutex.Lock();

// Find the element
//
   rPP = 0;
   rP = PrepRequest::First;
   while(rP && strcmp(reqid, rP->reqID)) {rPP = rP; rP = rP->next;}

// Check if we found the element and if we must delete it
//
   if (rP && del)
      {if (rPP) rPP->next           = rP->next;
          else  PrepRequest::First  = rP->next;
       if (rP == PrepRequest::Last) PrepRequest::Last = rPP;
       delete rP;
      }

// Return result
//
   if (!locked) gpiMutex.UnLock();
   return rP != 0;
}
}
  
/******************************************************************************/
/* Private:              P r e p G P I : : R e t E r r                        */
/******************************************************************************/

namespace XrdOfsPrepGPIReal
{
int PrepGPI::RetErr(XrdOucErrInfo &eInfo, int rc, const char *txt1,
                                                  const char *txt2)
{
   int bL;
   char *bP = eInfo.getMsgBuff(bL);

// Format messages
//
   snprintf(bP, bL, "Unable to %s %s; %s", txt1, txt2, XrdSysE2T(rc));
   eInfo.setErrCode(rc);
   return SFS_ERROR;
}
}
  
/******************************************************************************/
/* Private:                 P r e p G P I : : X e q                           */
/******************************************************************************/

namespace XrdOfsPrepGPIReal
{
int PrepGPI::Xeq(std::unique_ptr<PrepRequest> request)
{
   EPNAME("Xeq");
   PrepGRun *grP;
   const std::string tid = Debug ? request->tID : "";
   const char *reqName = request->reqName;
   char reqID[64];

// If we are debugging we need to copy some stuff before it escapes
//
   if (Debug) snprintf(reqID, sizeof(reqID), "%s", request->reqID);
      else *reqID = 0;

// Run or queue this request
//
   gpiMutex.Lock();
   PrepRequest *rP = request.release();
   if ((grP = PrepGRun::Q))
      {PrepGRun::Q = PrepGRun::Q->next;
       grP->Sched(rP);
      } else {
       if (PrepRequest::First) PrepRequest::Last->next = rP;
          else PrepRequest::First = rP;
       PrepRequest::Last = rP;
     }
   gpiMutex.UnLock();

// Do some debugging
//
#ifdef XRD_PREP_GPI_TESTING
   if (BeforeTraceForTest) BeforeTraceForTest();
#endif
   DEBUG(tid.c_str(), reqName<<" request "<<reqID<<(grP ? " scheduled" : " queued"));

// All Done
//
   return SFS_OK;
}
}
  
/******************************************************************************/
/*                      X r d O f s g e t P r e p a r e                       */
/******************************************************************************/

// Parameters: -admit <reqlist> [-cgi] [-maxfiles <n> [-maxreq <n>]
//             [-maxquery <n>] [-maxresp <sz>] [-qrywait <seconds>] [-pfn] -run <pgm>
//
// <request>: cancel | evict | prep | query | stage
// <reqlist>: <request>[,<request>]
  
extern "C"
{
XrdOfsPrepare *XrdOfsgetPrepare(XrdOfsgetPrepareArguments)
{
   XrdOucGatherConf gpiConf("prepgpi.parms", eDest);
   XrdOucString RunPgm, Token;
   char *tokP;
   int maxReq = 4;

// Asynchronous requests require an environment and a scheduler. Validate each
// pointer before use, without publishing configuration on a failed load.
//
   if (!envP)
      {eDest->Emsg("PrepGPI", "Environment not supplied.");
       return 0;
      }
   XrdScheduler *scheduler = (XrdScheduler *)envP->GetPtr("XrdScheduler*");
   if (!scheduler)
      {eDest->Emsg("PrepGPI", "XrdScheduler* not supplied in environment.");
       return 0;
      }

// This plugin owns process-wide runners. Loading a second instance is not a
// reload operation: old jobs and queries may still be using those objects.
// Serialize initialization and publish configuration only after validation.
//
   XrdSysMutexHelper initialization(gpiMutex);
   if (initialized)
      {eDest->Emsg("PrepGPI", "Already initialized; restart to reconfigure.");
       return 0;
      }
   XrdSysError *eLog = eDest;
   int qryAllow = 8, qryMaxWT = 33, runWait = defaultRunWait, maxFiles = 48;
   int maxResp = XrdOucEI::Max_Error_Len;
   char okReq = 0;
   bool addCGI = false, usePFN = false, Debug = false;

// If parameters specified on the preplib directive, use them. Otherwise,
// get them from the config file.
//
   if (!gpiConf.useData(parms)
   &&  gpiConf.Gather(confg, XrdOucGatherConf::only_body) < 0) return 0;

// Verify we actually have parameters (there is only one line of them).
//
   if (!(tokP = gpiConf.GetLine()) || !*tokP)
      {eLog->Emsg("PrepGPI", "Parameters not specified.");
       return 0;
      }

// Parse the parameters, they are space delimited
//
   while((tokP = gpiConf.GetToken()))
        {Token = tokP;
              if (Token == "-admit")
                 {if (!(tokP = gpiConf.GetToken()) || *tokP == '-')
                     {eLog->Emsg("PrepGPI", "-admit argument not specified.");
                      return 0;
                     }
                  XrdOucString Args(tokP);
                  int argPos = 0;
                  bool argOK = false;
                  while((argPos = Args.tokenize(Token, argPos, ',')) != -1)
                       {     if (Token ==  "cancel") okReq |= okCancel;
                        else if (Token ==  "evict")  okReq |= okEvict;
                        else if (Token ==  "prep")   okReq |= okPrep;
                        else if (Token ==  "query")  okReq |= okQuery;
                        else if (Token ==  "stage")  okReq |= okStage;
                        else if (Token ==  "all")    okReq |= okAll;
                        else {eLog->Emsg("PrepGPI", "Invalid -admit request -",
                                                     Token.c_str());
                              return 0;
                             }
                        argOK = true;
                       }
                  if (!argOK)
                     {eLog->Emsg("PrepGPI", "invalid -admit request list");
                      return 0;
                     }
                 }
         else if (Token == "-cgi")   addCGI= true;
         else if (Token == "-debug") Debug = true;
         else if (Token == "-maxfiles")
                 {if (!(tokP = gpiConf.GetToken()) || *tokP == '-')
                     {eLog->Emsg("PrepGPI", "-maxfiles argument not specified.");
                      return 0;
                     }
                  if (XrdOuca2x::a2i(*eLog, "PrepPGI -maxfiles", tokP,
                                            &maxFiles, 1, 1024)) return 0;
                 }
         else if (Token == "-maxquery")
                 {if (!(tokP = gpiConf.GetToken()) || *tokP == '-')
                     {eLog->Emsg("PrepGPI", "-maxquery argument not specified.");
                      return 0;
                     }
                  if (XrdOuca2x::a2i(*eLog, "PrepPGI -maxquery", tokP,
                                            &qryAllow, 1, 64)) return 0;
                 }
         else if (Token == "-maxreq")
                 {if (!(tokP = gpiConf.GetToken()) || *tokP == '-')
                     {eLog->Emsg("PrepGPI", "-maxreq argument not specified.");
                      return 0;
                     }
                  if (XrdOuca2x::a2i(*eLog, "PrepPGI -maxreq", tokP,
                                            &maxReq, 1, 64)) return 0;
                 }
         else if (Token == "-maxresp")
                 {if (!(tokP = gpiConf.GetToken()) || *tokP == '-')
                     {eLog->Emsg("PrepGPI", "-maxresp argument not specified.");
                      return 0;
                     }
                  long long rspsz;
                  if (XrdOuca2x::a2sz(*eLog, "PrepPGI -maxresp", tokP,
                                            &rspsz, 2048, 16777216)) return 0;
                  maxResp = static_cast<int>(rspsz);
                 }
         else if (Token == "-qrywait")
                 {if (!(tokP = gpiConf.GetToken()) || *tokP == '-')
                     {eLog->Emsg("PrepGPI", "-qrywait argument not specified.");
                      return 0;
                     }
                  if (XrdOuca2x::a2i(*eLog, "PrepPGI -qrywait", tokP,
                                            &qryMaxWT, 1, 600)) return 0;
                 }
         else if (Token == "-runwait")
                 {if (!(tokP = gpiConf.GetToken()) || *tokP == '-')
                     {eLog->Emsg("PrepGPI", "-runwait argument not specified.");
                      return 0;
                     }
                  if (XrdOuca2x::a2i(*eLog, "PrepGPI -runwait", tokP,
                                           &runWait, 1, 3600)) return 0;
                 }
         else if (Token == "-pfn")   usePFN = true;
         else if (Token == "-run")
                 {if (!(tokP = gpiConf.GetToken()) || *tokP == '-')
                     {eLog->Emsg("PrepGPI", "-run argument not specified.");
                      return 0;
                     }
                  RunPgm = tokP;
                 }
         else {eLog->Emsg("PrepGPI", "Invalid option -", Token.c_str());
               return 0;
              }
        }

// Make sure at least one request was enabled
//
   if (!(okReq & okAll))
      {eLog->Emsg("PrepGPI", "'-admit' was not specified.");
       return 0;
      }

// Make sure the prepare program was specified
//
   if (!RunPgm.length())
      {eLog->Emsg("PrepGPI", "prepare program not specified.");
       return 0;
      }

// Obtain an instance of the program object for this command. All runners
// share this program, which is thread safe in this read-only context.
// Validate it before publishing any configuration.
//
   std::unique_ptr<XrdOucProg> program(new XrdOucProg(eLog, 0));
   if (program->Setup(RunPgm.c_str()))
      {eLog->Emsg("PrepGPI", "Unable to use prepare program", RunPgm.c_str());
       return 0;
      }
// Save the arguments and validated options that we need later.
//
   using namespace XrdOfsPrepGPIReal;
   XrdOfsPrepGPIReal::eLog = eLog;
   ossP = theOss;
   schedP = scheduler;
   XrdOfsPrepGPIReal::qryAllow = qryAllow;
   XrdOfsPrepGPIReal::qryMaxWT = qryMaxWT;
   XrdOfsPrepGPIReal::runWait = runWait;
   XrdOfsPrepGPIReal::maxFiles = maxFiles;
   XrdOfsPrepGPIReal::maxResp = maxResp;
   XrdOfsPrepGPIReal::okReq = okReq;
   XrdOfsPrepGPIReal::addCGI = addCGI;
   XrdOfsPrepGPIReal::usePFN = usePFN;
// Set final debug flags.
//
   XrdOfsPrepGPIReal::Debug = Debug || getenv("XRDDEBUG");
   SysTrace.SetLogger(eLog->logger());
   pgmObj = program.release();
// Create a buffer pool for query responses if we need to.
//
   if (maxResp > (int)XrdOucEI::Max_Error_Len)
      bPool = new XrdOucBuffPool(maxResp, maxResp);
   initialized = true;

// Create as many run object as we need
//
   PrepGRun *gRun;
   while(maxReq--)
        {gRun = new PrepGRun(*pgmObj);
         gRun->next  = PrepGRun::Q;
         PrepGRun::Q = gRun;
        }

// Create one additional such object for queries to pass to the plugin
//
   gRun = new PrepGRun(*pgmObj);

// Return an instance of the prepare plugin
//
   return new PrepGPI(*gRun);
}
}
XrdVERSIONINFO(XrdOfsgetPrepare,PrepGPI);

#ifdef XRD_PREP_GPI_TESTING
// Test fixtures join all queries and drain the scheduler before calling this.
// Production deliberately provides no reload/reset entry point.
namespace XrdOfsPrepGPIReal {
void ResetForTest() {
   while (PrepGRun::Q) {
      auto *runner = PrepGRun::Q;
      PrepGRun::Q = runner->next;
      delete runner;
   }
   delete pgmObj; pgmObj = nullptr;
   delete bPool; bPool = nullptr;
   initialized = false;
}
}
#endif
