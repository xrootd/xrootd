add_bats_tests(xroot.bats)
add_bats_tests(xroot-tpc.bats)
add_bats_tests(monitor.bats)

# GET and PUT need the HTTP server. TPC cases skip when libXrdHttpTPC is absent.
if(BUILD_HTTP)
  add_bats_tests(http.bats)
  # The least interval of the ongoing fireflies is a minute
  add_bats_tests(ongoing.bats PROPERTIES LABELS slow)
endif()
