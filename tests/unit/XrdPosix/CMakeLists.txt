# Only compiled, not run: the build fails if XrdPosix.hh cannot be used in C
add_library(tests-unit-xrdposix-c OBJECT XrdPosixC.c)
