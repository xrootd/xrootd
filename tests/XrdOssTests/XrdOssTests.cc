
//
// An OSS meant for unit tests.
//

#include "XrdOss/XrdOssWrapper.hh"
#include "XrdOuc/XrdOucEnv.hh"
#include "XrdVersion.hh"

#include <array>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <unistd.h>
#include <fcntl.h>

namespace {

struct trig_s {
   const char *fn;
   const char *url;
};

// Used by the redirect tests in end-to-end/cluster/cluster.bats: an open for
// read of cluster_redirfile1 redirects to a local file which does not exist,
// and one of cluster_redirfile2 to the URL in XRDOSSTESTS_REDIRECT_URL. The
// test sets that URL, as its servers use free ports. An open of
// tpc_redirfile redirects to the same URL, but only the open of the copy
// program of a third-party copy, which has tpc.key in its CGI. Thus, the
// client which starts the copy can open the source.
constexpr const std::array<trig_s, 2> URLRedirTriggers = {{
    { "cluster_redirfile1",
      "file://localhost//tmp/cluster_redirfile1_local" },
    { "cluster_redirfile2", nullptr }
    }};

// The URL of the redirect, or null for none
const char *RedirectURL(const trig_s &trigger) {
    return trigger.url ? trigger.url : getenv("XRDOSSTESTS_REDIRECT_URL");
}

class File final : public XrdOssWrapDF {
  public:
    File(std::unique_ptr<XrdOssDF> wrapDF)
        : XrdOssWrapDF(*wrapDF), m_wrapped(std::move(wrapDF)) {}

    virtual ~File() {}

    int Open(const char *path, int Oflag, mode_t Mode, XrdOucEnv &env) override {
        std::string path_str(path);
        auto const pos = path_str.find_last_of('/');
        const auto leaf = path_str.substr(pos + 1);

        if (leaf == "no_space.txt") {
            errorCode = ENOSPC;
            m_write_fail_with_offset = true;
        } else if (leaf == "fail_read.txt") {
            errorCode = EIO;
            m_read_fail_with_offset = true;
        } else if (leaf == "out_of_space_quota.txt") {
            errorCode = EDQUOT;
            m_write_fail_with_offset = true;
        } else if (leaf == "file_does_not_exist") {
            return -ENOENT;
        } else if (leaf == "unreadable_file") {
            errorCode = EBADF;
            m_read_fail = true;
        } else if (leaf == "tpc_redirfile" && env.Get("tpc.key")) {
            if (const char *url = getenv("XRDOSSTESTS_REDIRECT_URL")) {
                env.Put("FileURL", url);
                return -EDESTADDRREQ;
            }
        } else {
            if ((Oflag & O_ACCMODE) == O_RDONLY) {
              for(const auto &s: URLRedirTriggers) {
                const char *url = RedirectURL(s);
                if (leaf == s.fn && url) {
                  env.Put("FileURL", url);
                  return -EDESTADDRREQ;
              }
            }
          }
        }

        // If we want to give errors during Read or Write must make sure the
        // server isn't using sendfile(). We need this depend on the particular
        // file, so we can not signal through feature flags. Making getFD()
        // return -1 will also disable sendfile, but will also disable Clone().
        if (m_read_fail  || m_read_fail_with_offset ||
            m_write_fail || m_write_fail_with_offset) {
          m_fdavail = false;
        } else {
          m_fdavail = true;
        }

        return wrapDF.Open(path, Oflag, Mode, env);
    }

    ssize_t Read(void *buffer, off_t offset, size_t size) override {
        if (m_read_fail_with_offset && offset > 0) return -errorCode;
        if (errorCode > 0 && m_read_fail) return -errorCode;

        return wrapDF.Read(buffer, offset, size);
    }

    ssize_t Write(const void *buffer, off_t offset, size_t size) override {
        // having a larger offset before failure to increase the chances to detect midwrite failures
        // the size of 2MB is an arbitrary but reasonable default
        if (m_write_fail_with_offset && offset > 2 * 1048576) return -errorCode;
        if (errorCode >= 0 && m_write_fail) return -errorCode;

        return wrapDF.Write(buffer, offset, size);
    }

    int getFD() override {
        if (m_fdavail) {
          return wrapDF.getFD();
        }
        return -1;
    }

  private:
    bool m_read_fail{false}; //fail on initial read 
    bool m_read_fail_with_offset{false}; //fail for subsequent read chunks
    bool m_write_fail{false}; // fail on initial write 
    bool m_write_fail_with_offset{false}; //fail for subsequent write chunks
    bool m_fdavail{false}; // if we allow return descriptor via getFD
    int errorCode{-1}; //error code to return on failure
    std::unique_ptr<XrdOssDF> m_wrapped;
};

// The last component of a path
std::string Leaf(const char *path) {
    const std::string p(path);
    return p.substr(p.find_last_of('/') + 1);
}

// Used by the listing tests in end-to-end/http: opening unlistable_dir fails.
// fail_stat_dir has no autostat, and its 500th entry is fail_stat, whose stat
// fails, thus its listing fails after the server sent the first parts.
class Dir final : public XrdOssWrapDF {
  public:
    Dir(std::unique_ptr<XrdOssDF> wrapDF)
        : XrdOssWrapDF(*wrapDF), m_wrapped(std::move(wrapDF)) {}

    int Opendir(const char *path, XrdOucEnv &env) override {
        const std::string leaf = Leaf(path);
        if (leaf == "unlistable_dir") return -EACCES;
        m_fail_stat = (leaf == "fail_stat_dir");
        return wrapDF.Opendir(path, env);
    }

    int Readdir(char *buff, int blen) override {
        if (m_fail_stat && ++m_entries == 500) {
            snprintf(buff, blen, "fail_stat");
            return 0;
        }
        return wrapDF.Readdir(buff, blen);
    }

    int StatRet(struct stat *buff) override {
        return m_fail_stat ? -ENOTSUP : wrapDF.StatRet(buff);
    }

  private:
    bool m_fail_stat{false};
    int m_entries{0};
    std::unique_ptr<XrdOssDF> m_wrapped;
};

class FileSystem final : public XrdOssWrapper {
  public:
    FileSystem(XrdOss *oss, XrdSysLogger *log, XrdOucEnv *envP)
        : XrdOssWrapper(*oss), m_oss(oss) {}

    virtual ~FileSystem() {}

    XrdOssDF *newFile(const char *user = 0) override {
        std::unique_ptr<XrdOssDF> wrapped(wrapPI.newFile(user));
        return new File(std::move(wrapped));
    }

    XrdOssDF *newDir(const char *tident) override {
        std::unique_ptr<XrdOssDF> wrapped(wrapPI.newDir(tident));
        return new Dir(std::move(wrapped));
    }

    int Stat(const char *path, struct stat *buff, int opts=0,
             XrdOucEnv *envP=0) override {
        if (Leaf(path) == "fail_stat") return -EIO;
        return wrapPI.Stat(path, buff, opts, envP);
    }

    int Create(const char *tid, const char *path, mode_t mode,
      XrdOucEnv &env, int opts=0) override {
        std::string path_str(path);
        auto const pos = path_str.find_last_of('/');
        const auto filename = path_str.substr(pos + 1);

        if (filename == "no_inode.txt" ) return -ENOSPC;
        else if (filename == "out_of_inode_quota.txt") return -EDQUOT;
        return wrapPI.Create(tid, path, mode, env, opts);
      }



  private:
    std::unique_ptr<XrdOss> m_oss;
};

} // namespace

extern "C" {

XrdOss *XrdOssAddStorageSystem2(XrdOss *curr_oss, XrdSysLogger *logger,
                                const char *config_fn, const char *parms,
                                XrdOucEnv *envP) {
    return new FileSystem(curr_oss, logger, envP);
}

XrdVERSIONINFO(XrdOssAddStorageSystem2, slowfs);

} // extern "C"
