#!/usr/bin/env bash

# Without tpc.allow local, the HTTP third-party copy must not connect to the
# local host. A connection to an unspecified address (0.0.0.0 or [::]) goes to
# the local host too, thus the handler must refuse these addresses as well.
#
# The server "nolocal" denies local addresses. The server "src" allows them,
# and it listens on all addresses, thus 0.0.0.0 and [::] reach it. A refused
# copy fails with 403 before the connection.

load ../../setup/server.bash

setup_file() {
    require_plugin libXrdHttpTPC
    require_commands curl
    start_server src http.cfg http-tpc.cfg
    start_server nolocal http.cfg http-tpc.cfg deny-local.cfg
}

teardown_file() {
    stop_servers
}

setup() {
    cd "$BATS_TEST_TMPDIR"
    N=$BATS_TEST_NUMBER
    echo 'local content' > "$SRC_DATA/file_src$N"
}

# pull <source URL> <destination URL>: request a pull copy from the server of
# the destination URL, with the HTTP status on standard output
pull() {
    curl --silent -X COPY -o body.txt -w '%{http_code}' \
        -H "Source: $1" "$2"
}

# push <source URL> <destination URL>: request a push copy from the server of
# the source URL, with the HTTP status on standard output
push() {
    curl --silent -X COPY -o body.txt -w '%{http_code}' \
        -H "Destination: $2" "$1"
}

@test "an HTTP pull copy from 0.0.0.0 succeeds with tpc.allow local" {
    pull "http://0.0.0.0:$SRC_PORT/file_src$N" "$SRC_HTTP/file_dst$N"
    run -0 cmp "$SRC_DATA/file_src$N" "$SRC_DATA/file_dst$N"
}

@test "an HTTP pull copy from 127.0.0.1 fails with 403 without tpc.allow local" {
    run -0 pull "http://127.0.0.1:$SRC_PORT/file_src$N" "$NOLOCAL_HTTP/file_dst$N"
    assert_output 403
}

@test "an HTTP pull copy from 0.0.0.0 fails with 403 without tpc.allow local" {
    run -0 pull "http://0.0.0.0:$SRC_PORT/file_src$N" "$NOLOCAL_HTTP/file_dst$N"
    assert_output 403
}

@test "an HTTP pull copy from 0.0.0.0 creates no file without tpc.allow local" {
    pull "http://0.0.0.0:$SRC_PORT/file_src$N" "$NOLOCAL_HTTP/file_dst$N"
    run ! test -e "$NOLOCAL_DATA/file_dst$N"
}

@test "the handler logs the refusal of an HTTP pull copy from 0.0.0.0" {
    pull "http://0.0.0.0:$SRC_PORT/file_src$N" "$NOLOCAL_HTTP/file_dst$N"
    run -0 grep -F 'Connection to local/private address is forbidden' <(server_log nolocal)
}

@test "an HTTP pull copy from [::] fails with 403 without tpc.allow local" {
    require_ipv6_socket
    run -0 pull "http://[::]:$SRC_PORT/file_src$N" "$NOLOCAL_HTTP/file_dst$N"
    assert_output 403
}

@test "an HTTP pull copy from [::ffff:0.0.0.0] fails with 403 without tpc.allow local" {
    require_ipv6_socket
    run -0 pull "http://[::ffff:0.0.0.0]:$SRC_PORT/file_src$N" "$NOLOCAL_HTTP/file_dst$N"
    assert_output 403
}

@test "an HTTP push copy to 0.0.0.0 writes no file without tpc.allow local" {
    echo 'local content' > "$NOLOCAL_DATA/file_src$N"
    push "$NOLOCAL_HTTP/file_src$N" "http://0.0.0.0:$SRC_PORT/file_dst$N"
    run ! test -e "$SRC_DATA/file_dst$N"
}

@test "the handler logs the refusal of an HTTP push copy to 0.0.0.0" {
    echo 'local content' > "$NOLOCAL_DATA/file_src$N"
    push "$NOLOCAL_HTTP/file_src$N" "http://0.0.0.0:$SRC_PORT/file_dst$N"
    run -0 grep -F 'Connection to local/private address is forbidden' <(server_log nolocal)
}
