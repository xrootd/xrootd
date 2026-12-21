#!/usr/bin/env bash

# The exit of the child of a fork, through the helper xrdcl-api. The child
# has a copy of the client of its parent, and its exit must leave the files
# of its parent open. Each test has its own server with POSC (persist on
# successful close): the server removes a file which a client did not close.

load ../setup/server.bash

# BATS stops a test and its processes after this time, thus a client which
# hangs fails its test
# shellcheck disable=SC2034 # BATS reads it
BATS_TEST_TIMEOUT=60

setup() {
    start_server posc.cfg
    FILE="/t${BATS_TEST_NUMBER}.dat"
}

teardown() {
    stop_servers
}

# assert_closed <path> <content>
#
# Succeed when the server keeps the file with the content after a close: the
# file is no longer pending, which also shows that the close came before the
# disconnect of the client.
assert_closed() {
    run -0 xrdfs "$SERVER_URL" stat "$1"
    refute_output --partial 'POSCPending'
    run -0 cat "$SERVER_DATA$1"
    assert_output "$2"
}

@test "the exit of the child of a fork keeps the files of its parent open" {
    require_client_fork
    run -0 xrdcl-api unclosed "$SERVER_URL/$FILE" fork
    assert_closed "$FILE" 'datadata'
}

@test "the exit of the child of a fork without the fork handler keeps the files of its parent open" {
    require_client_fork
    XRD_RUNFORKHANDLER=0 run -0 xrdcl-api unclosed "$SERVER_URL/$FILE" fork
    assert_closed "$FILE" 'datadata'
}

@test "a child of a fork which runs another program keeps the files of its parent open" {
    require_client_fork
    run -0 xrdcl-api unclosed "$SERVER_URL/$FILE" exec
    assert_closed "$FILE" 'datadata'
}
