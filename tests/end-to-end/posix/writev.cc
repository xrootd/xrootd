#undef NDEBUG

/* Clang's _FORTIFY_SOURCE breaks XrdPosixPreload */
#if defined(__clang__) && defined(_FORTIFY_SOURCE)
#undef _FORTIFY_SOURCE
#endif

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <fcntl.h>
#include <sys/uio.h>
#include <unistd.h>

/* Write "Hello, world.\n" with writev() in three segments, the second one
 * empty, and print the result. With -r, open the file for reading only and
 * write only the two segments which are not empty, so that only the failure
 * of a write can fail the call. A failure of writev() exits with 2, so that a
 * test can tell it from a failure of open(). */
int main(int argc, char *argv[])
{
  bool readOnly = (argc > 2 && !strcmp(argv[1], "-r"));
  const char *path = argv[argc-1];

  if (argc < 2) {
    fprintf(stderr, "usage: %s [-r] path\n", argv[0]);
    exit(EXIT_FAILURE);
  }

  int fd = readOnly ? open(path, O_RDONLY)
                    : open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if (fd == -1) {
    fprintf(stderr, "%s: %s: %s\n", argv[0], path, strerror(errno));
    exit(EXIT_FAILURE);
  }

  char hello[] = "Hello, ", empty[] = "", world[] = "world.\n";
  struct iovec iov[3] = {{hello, strlen(hello)}, {empty, 0},
                         {world, strlen(world)}};

  int iovcnt = 3;
  if (readOnly) {
    iov[1] = iov[2];
    iovcnt = 2;
  }

  ssize_t n = writev(fd, iov, iovcnt);
  if (n == -1) {
    fprintf(stderr, "%s: %s: %s\n", argv[0], path, strerror(errno));
    close(fd);
    exit(2);
  }
  printf("%zd\n", n);

  if (close(fd) == -1) {
    fprintf(stderr, "%s: %s: %s\n", argv[0], path, strerror(errno));
    exit(EXIT_FAILURE);
  }
  exit(EXIT_SUCCESS);
}
