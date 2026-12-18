add_executable(xrdposix-cat cat.cc)
target_link_libraries(xrdposix-cat XrdPosixPreload)

add_executable(xrdposix-lstat lstat.cc)
target_link_libraries(xrdposix-lstat XrdPosixPreload)

add_executable(xrdposix-mkdir mkdir.cc)
target_link_libraries(xrdposix-mkdir XrdPosixPreload)

add_executable(xrdposix-open open.cc)
target_link_libraries(xrdposix-open XrdPosixPreload)

add_executable(xrdposix-unlink unlink.cc)
target_link_libraries(xrdposix-unlink XrdPosixPreload)

add_executable(xrdposix-writev writev.cc)
target_link_libraries(xrdposix-writev XrdPosixPreload)

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  add_executable(xrdposix-statx statx.cc)
  target_link_libraries(xrdposix-statx XrdPosixPreload)
endif()
add_bats_tests(posix.bats)
