add_subdirectory(header)

if(NOT BUILD_HTTP)
  return()
endif()

add_subdirectory(put)

add_bats_tests(cors.bats)
add_bats_tests(digest.bats)
add_bats_tests(headers.bats)
add_bats_tests(html.bats)
add_bats_tests(limits.bats)
add_bats_tests(login.bats)
add_bats_tests(pipeline.bats)
add_bats_tests(port.bats)
add_bats_tests(redirect.bats)
add_bats_tests(rfc9112.bats)
add_bats_tests(range.bats)
add_bats_tests(smuggling.bats)
add_bats_tests(trailers.bats)

if(TARGET xrdfs AND TARGET XrdHttpTapeApi-${PLUGIN_VERSION}
    AND TARGET XrdOfsPrepPersist-${PLUGIN_VERSION})
  find_package(Python3 COMPONENTS Interpreter)
  if(Python3_Interpreter_FOUND)
    add_library(XrdOfsPrepTestAuth MODULE TapePrepareAuth.cc)
    target_link_libraries(XrdOfsPrepTestAuth PRIVATE XrdUtils)
    add_library(XrdOfsPrepTestHttpHandler MODULE TapePrepareHandler.cc)
    target_link_libraries(XrdOfsPrepTestHttpHandler PRIVATE XrdHttpUtils)
    add_library(XrdOfsPrepTestGate MODULE TapePrepareGate.cc)
    target_link_libraries(XrdOfsPrepTestGate PRIVATE XrdUtils Threads::Threads)

    add_bats_tests(tape-prepare.bats)
    set_property(TEST end-to-end.http.tape-prepare APPEND PROPERTY ENVIRONMENT
      "TAPE_PREPARE_PYTHON=${Python3_EXECUTABLE}"
      "TAPE_PREPARE_FIXTURES=${PROJECT_SOURCE_DIR}/tests/integration/XrdOfs/prepare"
      "TAPE_PREPARE_AUTH=$<TARGET_FILE:XrdOfsPrepTestAuth>"
      "TAPE_PREPARE_HANDLER=$<TARGET_FILE:XrdOfsPrepTestHttpHandler>"
      "TAPE_PREPARE_GATE=$<TARGET_FILE:XrdOfsPrepTestGate>")
    set_tests_properties(end-to-end.http.tape-prepare PROPERTIES TIMEOUT 120)
  endif()
endif()

# The tests of the client use the XrdClHttp plugin, which only exists when
# libcurl was found
if(TARGET XrdClHttpObj)
  add_bats_tests(dav.bats)
  add_bats_tests(errors.bats)

  find_package(CURL REQUIRED)
  add_executable(xrdhttp-stress HttpStress.cc)
  target_link_libraries(xrdhttp-stress GTest::gtest GTest::gtest_main CURL::libcurl)
  add_bats_tests(stress.bats)
endif()

if(BUILD_HTTP AND TARGET XrdClHttpObj AND TARGET xrootd AND TARGET xrdfs)
  add_subdirectory(worker)
endif()
