#!/usr/bin/env bash

# The HTML listing of a directory, which a GET of a directory returns. Each
# test has its own server. faults.cfg fails the listing of unlistable_dir and
# fail_stat_dir.

load ../setup/server.bash

setup_file() {
    require_plugin libXrdHttp
    require_commands curl
}

setup() {
    start_server http.cfg http-server.cfg faults.cfg
    mkdir -p "$SERVER_DATA/dir/sub" "$SERVER_DATA/big" "$SERVER_DATA/unlistable_dir" \
        "$SERVER_DATA/fail_stat_dir"
    echo content > "$SERVER_DATA/dir/sub/file"
    # more entries than one 8 KB part of the dirlist of the server holds
    touch "$SERVER_DATA"/big/file-{1..1000} "$SERVER_DATA"/fail_stat_dir/file-{1..1000}

    cd "$BATS_TEST_TMPDIR"
}

teardown() {
    stop_servers
}

# The files of big which the listing names, sorted
listed_names() {
    curl --silent "$@" "$SERVER_HTTP/big" | grep -o '>file-[0-9]*</a>' | sort
}

expected_names() {
    seq 1000 | sed 's|.*|>file-&</a>|' | sort
}

@test "a GET of a directory succeeds" {
    run -0 curl --silent -L -o /dev/null --write-out '%{http_code}' "$SERVER_HTTP/dir"
    assert_output 200
}

@test "the listing names a subdirectory with a trailing slash in its link and its text" {
    run -0 bats_pipe curl --silent -L "$SERVER_HTTP/dir" \| tr '"<>' '\n\n\n' \| grep -c 'sub/'
    assert_output 2
}

@test "the listing of a directory is chunked" {
    run -0 curl --silent --output /dev/null --dump-header - "$SERVER_HTTP/dir"
    assert_line --regexp '^Transfer-Encoding: chunked'
}

@test "the listing of a directory with 1000 files names each file once" {
    listed_names > listed.txt
    expected_names > expected.txt
    run -0 diff expected.txt listed.txt
}

@test "the listing of a directory with 1000 files ends with the footer" {
    run -0 bats_pipe curl --silent "$SERVER_HTTP/big" \| tail -n 1
    assert_output --partial 'Powered by XrdHTTP'
}

# RFC 9112 section 6.1: a server MUST NOT send Transfer-Encoding unless the
# request indicates HTTP/1.1
@test "the listing for an HTTP/1.0 request is not chunked" {
    run -0 curl --silent --http1.0 --output /dev/null --dump-header - "$SERVER_HTTP/dir"
    refute_line --partial 'Transfer-Encoding'
}

@test "the listing for an HTTP/1.0 request names each file of a directory with 1000 files" {
    listed_names --http1.0 > listed.txt
    expected_names > expected.txt
    run -0 diff expected.txt listed.txt
}

@test "a GET of a directory which cannot be listed gets 403" {
    run -0 curl --silent --output /dev/null --write-out '%{http_code}' "$SERVER_HTTP/unlistable_dir"
    assert_output 403
}

# The status is out when the listing fails: curl exits with 18 when the last
# chunk is missing
@test "a GET of a directory whose listing fails partway ends without its last chunk" {
    run -18 curl --silent --fail --max-time 10 --output /dev/null "$SERVER_HTTP/fail_stat_dir"
}
