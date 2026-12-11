#!/usr/bin/env bash

# The WebDAV listing of a directory, which a PROPFIND with Depth 1 returns.
# Each test has its own server. faults.cfg fails the listing of unlistable_dir
# and fail_stat_dir.

load ../setup/server.bash

setup_file() {
    require_plugin libXrdHttp
    require_commands curl
}

setup() {
    start_server http.cfg http-server.cfg faults.cfg
    mkdir -p "$SERVER_DATA/dir/sub" "$SERVER_DATA/big" "$SERVER_DATA/unlistable_dir" \
        "$SERVER_DATA/fail_stat_dir"
    # more entries than one 8 KB part of the dirlist of the server holds
    touch "$SERVER_DATA"/big/file-{1..1000} "$SERVER_DATA"/fail_stat_dir/file-{1..1000}

    cd "$BATS_TEST_TMPDIR"
}

teardown() {
    stop_servers
}

# propfind <path> [curl option...]: print the body of a PROPFIND with Depth 1
propfind() {
    local path=$1
    shift
    curl --silent --request PROPFIND --header 'Depth: 1' "$@" "$SERVER_HTTP$path"
}

# The files of big which the listing names, sorted
listed_names() {
    propfind /big "$@" | grep -o '<D:href>/big/file-[0-9]*</D:href>' | sort
}

expected_names() {
    seq 1000 | sed 's|.*|<D:href>/big/file-&</D:href>|' | sort
}

@test "a PROPFIND of a directory is chunked" {
    run -0 propfind /dir --output /dev/null --dump-header -
    assert_line --regexp '^Transfer-Encoding: chunked'
}

@test "a PROPFIND of a directory names the directory first" {
    run -0 bats_pipe propfind /dir \| grep -o '<D:href>[^<]*</D:href>'
    assert_line --index 0 --regexp '^<D:href>/dir/?</D:href>$'
}

@test "a PROPFIND of a directory with 1000 files names each file once" {
    listed_names > listed.txt
    expected_names > expected.txt
    run -0 diff expected.txt listed.txt
}

@test "a PROPFIND of a directory with 1000 files ends with the end of the multistatus" {
    run -0 bats_pipe propfind /big \| tail -n 1
    assert_output '</D:multistatus>'
}

# RFC 9112 section 6.1: a server MUST NOT send Transfer-Encoding unless the
# request indicates HTTP/1.1
@test "a PROPFIND for an HTTP/1.0 request is not chunked" {
    run -0 propfind /dir --http1.0 --output /dev/null --dump-header -
    refute_line --partial 'Transfer-Encoding'
}

@test "a PROPFIND for an HTTP/1.0 request names each file of a directory with 1000 files" {
    listed_names --http1.0 > listed.txt
    expected_names > expected.txt
    run -0 diff expected.txt listed.txt
}

@test "a PROPFIND of a directory which cannot be listed gets 403" {
    run -0 propfind /unlistable_dir --output /dev/null --write-out '%{http_code}'
    assert_output 403
}

# The status is out when the listing fails: curl exits with 18 when the last
# chunk is missing
@test "a PROPFIND of a directory whose listing fails partway ends without its last chunk" {
    run -18 propfind /fail_stat_dir --fail --max-time 10 --output /dev/null
}

# Without chunks, only the missing end of the XML tells the client
@test "a PROPFIND for an HTTP/1.0 request whose listing fails partway lacks the end of the multistatus" {
    run -0 propfind /fail_stat_dir --http1.0 --max-time 10
    assert_output --partial '<D:multistatus'
    refute_output --partial '</D:multistatus>'
}
