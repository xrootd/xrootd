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

/* Print the type of path as lstat() gives it: link, file, directory or other.
 * -a calls fstatat() with AT_FDCWD and AT_SYMLINK_NOFOLLOW instead. */
int main(int argc, char *argv[])
{
  bool at = (argc == 3 && !strcmp(argv[1], "-a"));

  if (argc != 2 && !at) {
    fprintf(stderr, "usage: %s [-a] path\n", argv[0]);
    exit(EXIT_FAILURE);
  }

  const char *path = argv[argc - 1];
  struct stat st;
  int rc = at ? fstatat(AT_FDCWD, path, &st, AT_SYMLINK_NOFOLLOW)
              : lstat(path, &st);
  if (rc == -1) {
    fprintf(stderr, "%s: %s: %s\n", argv[0], path, strerror(errno));
    exit(EXIT_FAILURE);
  }

  printf("%s\n", S_ISLNK(st.st_mode) ? "link"
               : S_ISREG(st.st_mode) ? "file"
               : S_ISDIR(st.st_mode) ? "directory" : "other");
  exit(EXIT_SUCCESS);
}
