# The tested code links XrdServer, which a client-only build does not have
if(NOT TARGET XrdServer)
  return()
endif()

add_unit_tests(
  SOURCES
    XrdOssWrapper.cc
  LIBRARIES
    XrdServer
    XrdUtils
)
