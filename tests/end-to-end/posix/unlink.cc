#undef NDEBUG

/* Clang's _FORTIFY_SOURCE breaks XrdPosixPreload */
#if defined(__clang__) && defined(_FORTIFY_SOURCE)
#undef _FORTIFY_SOURCE
#endif

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <unistd.h>

/* Call unlink() on each argument, as /bin/rm calls unlinkat() instead */
int main(int argc, char *argv[])
{
  for (int i = 1; i < argc; ++i) {
    if (unlink(argv[i]) == -1) {
      fprintf(stderr, "%s: %s: %s\n", argv[0], argv[i], strerror(errno));
      exit(EXIT_FAILURE);
    }
  }

  exit(EXIT_SUCCESS);
}
