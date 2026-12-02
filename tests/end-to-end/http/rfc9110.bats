#!/usr/bin/env bash

# Conformance tests for RFC 9110 (HTTP Semantics). Each test checks one rule,
# and its name gives the section of the RFC.

load ../setup/server.bash

setup_file() {
    require_plugin libXrdHttp

    start_server http.cfg checksum.cfg

    printf '0123456789' > "$SERVER_DATA/file"
    mkdir "$SERVER_DATA/dir"
}

teardown_file() {
    stop_servers
}

# range_headers <path> [curl argument...]
#
# Print the status code of the response, then each of its Accept-Ranges and
# Content-Range header lines.
range_headers() {
    local path=$1
    shift
    curl --silent -D - -o /dev/null "$@" "$SERVER_HTTP$path" | tr -d '\r' |
        awk 'NR == 1 { print $2 }
             tolower($1) ~ /^(accept-ranges|content-range):$/ { print }'
}

# RFC 9110 section 14.3: Accept-Ranges says that the server takes range
# requests for the target resource. Section 9.3.2: a HEAD response SHOULD
# have the header fields of the GET response.

@test "RFC 9110 14.3: HEAD of a file advertises byte ranges" {
    run -0 range_headers /file -I
    assert_output $'200\nAccept-Ranges: bytes'
}

@test "RFC 9110 14.3: HEAD of a file with Want-Digest advertises byte ranges" {
    run -0 range_headers /file -I -H 'Want-Digest: adler32'
    assert_output $'200\nAccept-Ranges: bytes'
}

@test "RFC 9110 14.3: GET of a file advertises byte ranges" {
    run -0 range_headers /file
    assert_output $'200\nAccept-Ranges: bytes'
}

@test "RFC 9110 14.3: GET of a file with trailers advertises byte ranges" {
    run -0 range_headers /file -H 'TE: trailers' -H 'X-Transfer-Status: true'
    assert_output $'200\nAccept-Ranges: bytes'
}

@test "RFC 9110 14.3: GET of a range of a file advertises byte ranges" {
    run -0 range_headers /file -H 'Range: bytes=0-3'
    assert_output $'206\nContent-Range: bytes 0-3/10\nAccept-Ranges: bytes'
}

@test "RFC 9110 14.3: GET of several ranges of a file advertises byte ranges" {
    run -0 range_headers /file -H 'Range: bytes=0-3,6-7'
    assert_output $'206\nAccept-Ranges: bytes'
}

# A directory listing ignores Range, thus a directory has no byte ranges

@test "RFC 9110 14.2: GET of a directory ignores a range" {
    run -0 range_headers /dir/ -H 'Range: bytes=0-3'
    assert_output 200
}

@test "RFC 9110 14.3: HEAD of a directory does not advertise byte ranges" {
    run -0 range_headers /dir/ -I
    assert_output 200
}

@test "RFC 9110 14.3: GET of a directory does not advertise byte ranges" {
    run -0 range_headers /dir/
    assert_output 200
}
