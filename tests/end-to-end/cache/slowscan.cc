// A preload library for cache/scan.bats: a stat of a directory entry named
// slow-* takes 10 ms, as on a file system with slow metadata operations, so
// that the initial scan of the cache takes long. The scan opens subdirectories
// with XrdOssAt, below the OSS plugins, thus a plugin cannot slow it down.
//
// No <sys/stat.h>: with _FILE_OFFSET_BITS=64 it renames fstatat to fstatat64.
// glibc before 2.33 has the stat functions as wrappers of __fxstatat*.

#include <dlfcn.h>
#include <string.h>
#include <unistd.h>

struct stat;
struct stat64;

namespace {

void slow_down(const char *name)
{
    if (name && strncmp(name, "slow-", 5) == 0)
        usleep(10000);
}

template <typename F>
F next(const char *symbol)
{
    return reinterpret_cast<F>(dlsym(RTLD_NEXT, symbol));
}

} // namespace

extern "C" int fstatat(int fd, const char *name, struct stat *buf, int flags)
{
    static auto real = next<int (*)(int, const char *, struct stat *, int)>("fstatat");
    slow_down(name);
    return real(fd, name, buf, flags);
}

extern "C" int fstatat64(int fd, const char *name, struct stat64 *buf, int flags)
{
    static auto real = next<int (*)(int, const char *, struct stat64 *, int)>("fstatat64");
    slow_down(name);
    return real(fd, name, buf, flags);
}

extern "C" int __fxstatat(int ver, int fd, const char *name, struct stat *buf, int flags)
{
    static auto real = next<int (*)(int, int, const char *, struct stat *, int)>("__fxstatat");
    slow_down(name);
    return real(ver, fd, name, buf, flags);
}

extern "C" int __fxstatat64(int ver, int fd, const char *name, struct stat64 *buf, int flags)
{
    static auto real = next<int (*)(int, int, const char *, struct stat64 *, int)>("__fxstatat64");
    slow_down(name);
    return real(ver, fd, name, buf, flags);
}
