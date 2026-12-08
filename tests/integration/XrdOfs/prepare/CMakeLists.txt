if(NOT TARGET XrdOfsPrepPersistCore)
  return()
endif()

add_executable(tests-integration-xrdofs-prepare XrdOfsPrepTests.cc
  ${PROJECT_SOURCE_DIR}/src/XrdOfs/XrdOfsPrepPersistEntry.cc)
target_link_libraries(tests-integration-xrdofs-prepare PRIVATE XrdOfsPrepPersistCore GTest::gtest_main)
gtest_discover_tests(tests-integration-xrdofs-prepare TEST_PREFIX integration.XrdOfs.
  DISCOVERY_TIMEOUT 30 NO_PRETTY_VALUES PROPERTIES TIMEOUT 60)

find_package(Python3 COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND)
  add_test(NAME integration.XrdOfs.PrepareMock
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/test_mock_tape.py")
  set_tests_properties(integration.XrdOfs.PrepareMock PROPERTIES
    ENVIRONMENT "PYTHONDONTWRITEBYTECODE=1" TIMEOUT 30)
endif()
