# add_bats_tests(<script> [PROPERTIES <property> <value>...]) names the test
# end-to-end.<subdir>.<name> for the file tests/end-to-end/<subdir>/<name>.bats,
# with . for each / in <subdir>.
# A name has no ':': CMake (4.5 on the CI) warns about it, as the Makefile
# generator cannot make the target test_prep/<test> for such a name.
# add_bats_tests(<name> <script> [PROPERTIES ...]) gives the name explicitly.
#
# PROPERTIES sets the properties of the test, as set_tests_properties() does:
# one argument for each value, with ';' between the items of a list, for
# example PROPERTIES TIMEOUT 600 LABELS "slow;cache". The values of
# ENVIRONMENT and FIXTURES_REQUIRED add to the values of all tests.
# The credentials which all tests share, see setup/credentials.sh
set(CREDENTIALS_DIR ${CMAKE_BINARY_DIR}/tests/credentials)

# setup/pmark.cfg turns on UDP firefly. The server also sends each datagram
# to the peer on UDP port 10514. xroot.bats binds that port and reads every
# datagram that arrives, so every test that loads the snippet takes this lock.
set(PMARK_PEER_LOCK firefly-peer-10514)

function(add_bats_tests)
  # PARSE_ARGV keeps a value with ';' as one item of BATS_PROPERTIES
  cmake_parse_arguments(PARSE_ARGV 0 BATS "" "" "PROPERTIES")
  list(LENGTH BATS_UNPARSED_ARGUMENTS argc)
  if(argc EQUAL 1)
    list(GET BATS_UNPARSED_ARGUMENTS 0 script)
    file(RELATIVE_PATH subdir ${PROJECT_SOURCE_DIR}/tests/end-to-end ${CMAKE_CURRENT_SOURCE_DIR})
    string(REPLACE "/" "." subdir "${subdir}")
    get_filename_component(stem ${script} NAME_WE)
    set(name "end-to-end.${subdir}.${stem}")
  elseif(argc EQUAL 2)
    list(GET BATS_UNPARSED_ARGUMENTS 0 name)
    list(GET BATS_UNPARSED_ARGUMENTS 1 script)
  else()
    message(FATAL_ERROR "add_bats_tests: give [<name>] <script> [PROPERTIES ...], not: ${ARGV}")
  endif()

  list(LENGTH BATS_PROPERTIES count)
  math(EXPR odd "${count} % 2")
  if(odd)
    message(FATAL_ERROR "add_bats_tests(${name}): PROPERTIES needs one value for each property")
  endif()

  set(environment
    "BATS_LIB_PATH=${PROJECT_SOURCE_DIR}/vendor/bats/lib/bats"
    "BINARY_DIR=${CMAKE_BINARY_DIR}"
    "CREDENTIALS=${CREDENTIALS_DIR}"
  )

  add_test(NAME ${name}
    COMMAND ${PROJECT_SOURCE_DIR}/vendor/bats/bin/bats --setup-suite-file ${PROJECT_SOURCE_DIR}/tests/end-to-end/setup_suite.bash
            ${CMAKE_CURRENT_SOURCE_DIR}/${script})

  set_tests_properties(${name} PROPERTIES
    ENVIRONMENT "${environment}"
    FIXTURES_REQUIRED credentials)

  if(count GREATER 0)
    math(EXPR last "${count} - 1")
    foreach(i RANGE 0 ${last} 2)
      math(EXPR j "${i} + 1")
      list(GET BATS_PROPERTIES ${i} property)
      list(GET BATS_PROPERTIES ${j} value)
      if(property STREQUAL "ENVIRONMENT" OR property STREQUAL "FIXTURES_REQUIRED")
        set_property(TEST ${name} APPEND PROPERTY ${property} ${value})
      else()
        set_property(TEST ${name} PROPERTY ${property} ${value})
      endif()
    endforeach()
  endif()
endfunction()

add_subdirectory(setup)

add_subdirectory(apps)
add_subdirectory(authz)
add_subdirectory(cache)
add_subdirectory(cks)
add_subdirectory(cluster)
add_subdirectory(config)
add_subdirectory(diglib)
add_subdirectory(example)
add_subdirectory(fuse)
add_subdirectory(http)
add_subdirectory(tpc)
add_subdirectory(mirage)
add_subdirectory(monitoring)
add_subdirectory(posix)
add_subdirectory(protocol)
add_subdirectory(redirect)
add_subdirectory(scitags)
add_subdirectory(sec)
add_subdirectory(xrdclhttp)
add_subdirectory(xrdcl)
add_subdirectory(xrdcp)
add_subdirectory(xrdfs)
