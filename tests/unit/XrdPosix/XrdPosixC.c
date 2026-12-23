/* XrdPosix.hh is also for programs written in C. Check that this file, which
 * uses it in the same way as such a program, can be compiled as C. */

#include "XrdPosix/XrdPosix.hh"

#include <fcntl.h>
#include <sys/stat.h>

/* With XrdPosix.hh, these calls are redirected to the ones of XrdPosix */
int XrdPosixC_ReadFirst(const char *path, char *byte)
{
  struct stat info;

  if (stat(path, &info) != 0 || info.st_size == 0)
    return -1;

  int fd = open(path, O_RDONLY);
  if (fd < 0)
    return -1;

  int rc = lseek(fd, 0, SEEK_SET) == 0 && read(fd, byte, 1) == 1 ? 0 : -1;
  close(fd);
  return rc;
}

/* XrdSysStatx must be a type name in C too, not only a struct tag */
int XrdPosixC_Statx(const char *path, unsigned int mask, XrdSysStatx *info)
{
  return XrdPosix_Statx(AT_FDCWD, path, 0, mask, info);
}
