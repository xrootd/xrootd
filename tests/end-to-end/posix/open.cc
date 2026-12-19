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
#include <sys/stat.h>
#include <unistd.h>

/* Open path for writing, with O_CREAT and O_TRUNC, and write a line to it.
 * -x adds O_EXCL, -n adds O_NOFOLLOW, -a calls openat() with AT_FDCWD
 * instead of open(), -d dir calls openat() below the directory dir, and
 * -C dir changes to the directory dir first, through chdir(). -t opens an
 * unnamed file in the directory path with O_TMPFILE and mode 0640 instead,
 * and prints the mode which the file got, in octal. */
int main(int argc, char *argv[])
{
  int flags = O_WRONLY | O_CREAT | O_TRUNC;
  int dirfd = AT_FDCWD;
  mode_t mode = 0644;
  bool at = false, tmpfile = false;
  int i = 1;

  for (; i < argc - 1; ++i) {
    if (!strcmp(argv[i], "-x")) flags |= O_EXCL;
    else if (!strcmp(argv[i], "-n")) flags |= O_NOFOLLOW;
    else if (!strcmp(argv[i], "-a")) at = true;
    else if (!strcmp(argv[i], "-t")) {
#ifdef O_TMPFILE
      flags = O_WRONLY | O_TMPFILE;
      mode = 0640;
      tmpfile = true;
#else
      fprintf(stderr, "%s: O_TMPFILE is not supported\n", argv[0]);
      exit(EXIT_FAILURE);
#endif
    }
    else if (!strcmp(argv[i], "-C") && i < argc - 2) {
      ++i;
      if (chdir(argv[i]) == -1) {
        fprintf(stderr, "%s: %s: %s\n", argv[0], argv[i], strerror(errno));
        exit(EXIT_FAILURE);
      }
    }
    else if (!strcmp(argv[i], "-d") && i < argc - 2) {
      at = true;
      ++i;
      if ((dirfd = open(argv[i], O_RDONLY | O_DIRECTORY)) == -1) {
        fprintf(stderr, "%s: %s: %s\n", argv[0], argv[i], strerror(errno));
        exit(EXIT_FAILURE);
      }
    }
    else break;
  }

  if (i != argc - 1) {
    fprintf(stderr, "usage: %s [-C dir] [-x] [-n] [-t] [-a | -d dir] path\n",
            argv[0]);
    exit(EXIT_FAILURE);
  }

  const char *path = argv[i];
  int fd = at ? openat(dirfd, path, flags, mode) : open(path, flags, mode);
  if (fd == -1) {
    if (tmpfile && errno == EOPNOTSUPP) {
      fprintf(stderr, "%s: %s: O_TMPFILE is not supported here\n",
              argv[0], path);
      exit(3);
    }
    fprintf(stderr, "%s: %s: %s\n", argv[0], path, strerror(errno));
    exit(EXIT_FAILURE);
  }

  if (tmpfile) {
    struct stat st;
    if (fstat(fd, &st) == -1) {
      fprintf(stderr, "%s: %s: %s\n", argv[0], path, strerror(errno));
      exit(EXIT_FAILURE);
    }
    printf("%o\n", (unsigned int)(st.st_mode & 07777));
  }

  const char hello[] = "Hello, world.\n";
  if (write(fd, hello, strlen(hello)) != (ssize_t)strlen(hello) ||
      close(fd) == -1) {
    fprintf(stderr, "%s: %s: %s\n", argv[0], path, strerror(errno));
    exit(EXIT_FAILURE);
  }

  exit(EXIT_SUCCESS);
}
