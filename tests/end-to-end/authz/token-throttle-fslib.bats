#!/usr/bin/env bash

# The throttle as the base file system ("xrootd.fslib libXrdThrottle.so"),
# which loads OFS itself. OFS needs the environment of xrootd to start, and it
# gives its authorization to the throttle in that environment. The throttle
# uses the authorization to find the user of a token before the open (see
# token-throttle.bats). The subject of the test tokens is "test".

load token-server.bash

setup_file() {
    start_token_server token-throttle-fslib.cfg
}

teardown_file() {
    stop_servers
}

@test "a throttle which loads OFS serves a file" {
    TOKEN=$(<"$BATS_FILE_TMPDIR/read.token")
    run -0 xrdfs "$SERVER_URL" cat "/protected/hello?authz=$TOKEN"
    assert_output 'protected content'
}

@test "a throttle which loads OFS counts an open with a token for the subject of the token" {
    TOKEN=$(<"$BATS_FILE_TMPDIR/read.token")
    run -0 xrdfs "$SERVER_URL" cat "/protected/hello?authz=$TOKEN"
    run -0 grep -F "User test has 1 open files" <(server_log server)
}
