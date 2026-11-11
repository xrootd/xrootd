#!/usr/bin/env bash

# The record that the server sends on the g-stream for each third-party copy,
# over root:// and over HTTP. A collector computes the volume and the rate of
# the copies from the size and the times of this record, and tells the two
# protocols apart with it.

load ../setup/server.bash

SIZE=1000003

setup_file() {
    require_commands curl python3

    export REF="$BATS_FILE_TMPDIR/ref.dat"
    make_random_file "$REF" "$SIZE"

    # XrdHttp has its own port (see tpc-gstream.cfg)
    TPC_HTTP_PORT=$(free_port)
    export TPC_HTTP_PORT
    export HTTPS_URL="https://localhost:$TPC_HTTP_PORT"

    start_collector monitor
    start_server tls.cfg tpc.cfg https-tpc.cfg tpc-gstream.cfg
    cp "$REF" "$SERVER_DATA/ref.dat"
}

teardown_file() {
    stop_servers
}

setup() {
    cd "$BATS_TEST_TMPDIR"
    TARGET="/t${BATS_TEST_NUMBER}.dat"
}

# record <protocol>: print the record of the copy to $TARGET, and fail if the
# collector does not have it yet
record() {
    local line
    line=$(grep -E "\"TPC\":\"$1\"" "$MONITOR_RECORDS" | grep -F "$TARGET\"" | tail -n 1)
    [[ -n "$line" ]] && echo "$line"
}

# field <protocol> <python expression of the record r>: print its value
field() {
    record "$1" | python3 -c '
import json, sys
text = sys.stdin.read()
r = json.loads(text[text.index("{\"TPC\""):text.rindex("}") + 1])
print(eval(sys.argv[1]))' "$2"
}

xroot_copy() {
    xrdcp -f -T only "$SERVER_URL//ref.dat" "$SERVER_URL/$TARGET"
    wait_for 10 eval 'record xroot > /dev/null'
}

http_pull() {
    run -0 curl --silent -X COPY -o body.txt -w '%{http_code}' \
        --cacert "$CREDENTIALS/ca.pem" \
        -H "Source: $HTTPS_URL/ref.dat" "$HTTPS_URL$TARGET"
    assert_output --regexp '^20[12]$'
    # the status line of the copy is the last line of the body
    run -0 tail -n 1 body.txt
    assert_output --partial 'success'
    wait_for 10 eval 'record http > /dev/null'
}

@test "the record of a copy over root:// has the size of the file" {
    xroot_copy
    run -0 field xroot 'r["Size"]'
    assert_output "$SIZE"
}

@test "the record of a copy over root:// names the root:// port of the server" {
    xroot_copy
    run -0 field xroot 'r["Dst"]'
    assert_output --regexp "^xroot://[^/:]+:$SERVER_PORT/$TARGET\$"
}

@test "the record of a copy over root:// ends after it begins" {
    xroot_copy
    run -0 field xroot 'r["Xeq"]["Beg"] <= r["Xeq"]["End"]'
    assert_output True
}

@test "the record of a pull over HTTP has the size of the file" {
    http_pull
    run -0 field http 'r["Size"]'
    assert_output "$SIZE"
}

@test "the record of a pull over HTTP names the URL of the request" {
    http_pull
    run -0 field http 'r["Dst"]'
    assert_output --regexp "^https://[^/:]+:$TPC_HTTP_PORT$TARGET\$"
}
