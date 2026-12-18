#undef NDEBUG

/* Clang's _FORTIFY_SOURCE breaks XrdPosixPreload */
#if defined(__clang__) && defined(_FORTIFY_SOURCE)
#undef _FORTIFY_SOURCE
#endif

/* With 64-bit offsets, glibc calls openat64(), which the preload library does
 * not interpose: call open() and openat() as a program without them does */
#undef _FILE_OFFSET_BITS

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <fcntl.h>
#include <unistd.h>

/* Open path for writing, with O_CREAT and O_TRUNC, and write a line to it.
 * -x adds O_EXCL, -n adds O_NOFOLLOW, and -a calls openat() with AT_FDCWD
 * instead of open(). */
int main(int argc, char *argv[])
{
  int flags = O_WRONLY | O_CREAT | O_TRUNC;
  bool at = false;
  int i = 1;

  for (; i < argc - 1; ++i) {
    if (!strcmp(argv[i], "-x")) flags |= O_EXCL;
    else if (!strcmp(argv[i], "-n")) flags |= O_NOFOLLOW;
    else if (!strcmp(argv[i], "-a")) at = true;
    else break;
  }

  if (i != argc - 1) {
    fprintf(stderr, "usage: %s [-x] [-n] [-a] path\n", argv[0]);
    exit(EXIT_FAILURE);
  }

  const char *path = argv[i];
  int fd = at ? openat(AT_FDCWD, path, flags, 0644) : open(path, flags, 0644);
  if (fd == -1) {
    fprintf(stderr, "%s: %s: %s\n", argv[0], path, strerror(errno));
    exit(EXIT_FAILURE);
  }

  const char hello[] = "Hello, world.\n";
  if (write(fd, hello, strlen(hello)) != (ssize_t)strlen(hello) ||
      close(fd) == -1) {
    fprintf(stderr, "%s: %s: %s\n", argv[0], path, strerror(errno));
    exit(EXIT_FAILURE);
  }

  exit(EXIT_SUCCESS);
}
