#!/usr/bin/env bash

# Ongoing fireflies, which pmark ffecho enables. The least interval is 60
# seconds, so each transfer is limited to a rate that takes a bit longer. The
# unit tests of XrdNetPMarkFF cover what does not need a server.

load ../setup/server.bash
load firefly.bash

setup_file() {
    export SIZE=$((80 * 1024 * 1024))
    export REF="$BATS_FILE_TMPDIR/ref.dat"
    make_random_file "$REF" "$SIZE"
    start_collector firefly
    start_collector peer
    echo 'xrootd.pmark ffecho 60' > "$BATS_FILE_TMPDIR/echo.cfg"
    start_server http.cfg pmark.cfg "$BATS_FILE_TMPDIR/echo.cfg"
    cp "$REF" "$SERVER_DATA/ref.dat"
}

teardown_file() {
    stop_servers
}

setup() {
    cd "$BATS_TEST_TMPDIR"
}

@test "a transfer longer than the interval sends an ongoing firefly" {
    local curl_pid records

    require_plugin libXrdHttp
    require_commands curl
    # Both run at the same time to save a minute: 80 MiB at 1 MiB/s
    curl --silent --show-error --fail --limit-rate 1M -H 'SciTag: 1024' \
        -o http.dat "http://127.0.0.1:${SERVER_PORT}/ref.dat" &
    curl_pid=$!
    xrdcp --xrate 1m "$SERVER_URL4//ref.dat?scitag.flow=144" xroot.dat
    wait "$curl_pid"
    run -0 cmp "$REF" xroot.dat
    run -0 cmp "$REF" http.dat
    for records in "$FIREFLY_RECORDS" "$PEER_RECORDS"; do
        firefly_check "$records" 0 2 16 1 sent "$SIZE" --select --exact \
            --src-port "$SERVER_PORT" --application xrdcp --ongoing 1
        firefly_check "$records" 0 16 0 1 sent "$SIZE" --select --exact \
            --src-port "$SERVER_PORT" --application http-get --ongoing 1
    done
}
