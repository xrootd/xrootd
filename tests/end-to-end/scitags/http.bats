#!/usr/bin/env bash

# Fireflies for HTTP and HTTP-TPC. Clients use 127.0.0.1. A GET is http-get:
# the server is the source and the file bytes are usage.sent. A PUT, and a
# TPC pull marked on the active server, are http-put: the supplier is the
# source and the file bytes are usage.sent.
#
# The sections named here are those of the SciTags specification, "Flow and
# Packet Marking Technical Specification".
#
# pmark.cfg reads $FIREFLY_PORT. The GET and PUT server uses the firefly
# collector. Each TPC server gets its own collector, so a test can tell
# which server emitted.

load ../setup/server.bash
load firefly.bash

# The same search as require_plugin, without skipping the GET and PUT tests.
have_plugin() {
    local name=$1 lib

    [[ -n "${BINARY_DIR:-}" ]] || return 0
    for lib in "$BINARY_DIR"/lib*/"$name"{,-*}.{so,dylib}; do
        [[ -e "$lib" ]] && return 0
    done
    return 1
}

setup_file() {
    local saved

    require_plugin libXrdHttp
    require_commands curl
    export SIZE=$((1024 * 1024))
    export REF="$BATS_FILE_TMPDIR/ref.dat"
    make_random_file "$REF" "$SIZE"

    start_collector firefly
    start_collector peer
    start_server http.cfg pmark.cfg
    cp "$REF" "$SERVER_DATA/ref.dat"

    if have_plugin libXrdHttpTPC; then
        start_collector srcfly
        start_collector dstfly
        saved=$FIREFLY_PORT
        export FIREFLY_PORT=$SRCFLY_PORT
        start_server src http.cfg http-tpc.cfg pmark.cfg
        export FIREFLY_PORT=$DSTFLY_PORT
        start_server dst http.cfg http-tpc.cfg pmark.cfg
        printf 'tpc.fixed_route true\n' > "$BATS_FILE_TMPDIR/route.cfg"
        start_server route http.cfg http-tpc.cfg pmark.cfg "$BATS_FILE_TMPDIR/route.cfg"
        start_server tlsdst http.cfg tls.cfg https-tpc.cfg pmark.cfg
        export FIREFLY_PORT=$SRCFLY_PORT
        start_server tlssrc http.cfg tls.cfg https-tpc.cfg pmark.cfg
        export FIREFLY_PORT=$saved
        cp "$REF" "$SRC_DATA/ref.dat"
        cp "$REF" "$TLSSRC_DATA/ref.dat"
    fi

    # noscitag marks from the configured default and ignores a SciTag header.
    # atlas/transfers is experiment 2, activity 16, the same pair a SciTag of
    # 144 names. A later header of 1024 must not end that firefly.
    cat > "$BATS_FILE_TMPDIR/scitags.json" <<'EOF'
{
  "modified": "test",
  "experiments": [
    {
      "expName": "atlas",
      "expId": 2,
      "activities": [
        {"activityName": "transfers", "activityId": 16}
      ]
    }
  ]
}
EOF
    start_collector plainfly
    cat > "$BATS_FILE_TMPDIR/noscitag.cfg" <<EOF
set firefly = $PLAINFLY_PORT
set peer = $PEER_PORT
xrootd.pmark use firefly noscitag
xrootd.pmark ffdest localhost:\$firefly,origin:\$peer
xrootd.pmark domain any
xrootd.pmark defsfile $BATS_FILE_TMPDIR/scitags.json
xrootd.pmark map2exp default atlas
xrootd.pmark map2act atlas default transfers
EOF
    start_server plain http.cfg "$BATS_FILE_TMPDIR/noscitag.cfg"
    cp "$REF" "$PLAIN_DATA/ref.dat"
}

teardown_file() {
    stop_servers
}

setup() {
    cd "$BATS_TEST_TMPDIR"
    OFF=$(firefly_offset "$FIREFLY_RECORDS")
}

teardown() {
    # The source of a test that needs its own
    if [[ -n "${HELPER_PID:-}" ]]; then
        kill "$HELPER_PID" 2>/dev/null || true
    fi
}

# http_copy <source path> <dest path> [curl argument...]
#
# COPY onto the active server. Prints the HTTP status and writes body.txt.
http_copy() {
    local src=$1 dest=$2
    shift 2
    curl --silent --show-error -o body.txt -w '%{http_code}' -X COPY \
        -H "Source: http://127.0.0.1:${SRC_PORT}${src}" \
        "$@" \
        "http://127.0.0.1:${DST_PORT}${dest}"
}

# http_push <source path> <dest path> [curl argument...]
#
# COPY from the source server, which pushes the file. Prints the HTTP status.
http_push() {
    local src=$1 dest=$2
    shift 2
    curl --silent --show-error -o body.txt -w '%{http_code}' -X COPY \
        -H "Destination: http://127.0.0.1:${DST_PORT}${dest}" \
        "$@" \
        "http://127.0.0.1:${SRC_PORT}${src}"
}

# xrdcp_tpc <pull|push> <source URL> <dest URL>
#
# Third-party copy with xrdcp, which adds the SciTag header to the COPY.
xrdcp_tpc() {
    local mode=(-T only)

    [[ "$1" == push ]] && mode=(-T push only)
    XRD_PLUGINCONFDIR="$SETUP_DIR/client-plugins" \
    XRD_HTTPCERTFILE="$CREDENTIALS/ca.pem" \
    XRD_HTTPCLIENTCERTFILE="$CREDENTIALS/client.crt" \
    XRD_HTTPCLIENTKEYFILE="$CREDENTIALS/client.key" \
        xrdcp --header 'SciTag: 144' "${mode[@]}" "$2" "$3"
}

# check_xrdcp_tpc <pull|push> <source> <dest>
#
# Copy between the two named servers. Only the server that gets the COPY sends
# fireflies, for its socket to the other one.
check_xrdcp_tpc() {
    local mode=$1 src=$2 dest=$3 path="/t${BATS_TEST_NUMBER}.dat"
    local src_off dst_off scheme=HTTP src_url dst_url src_port dst_port data

    require_plugin libXrdHttpTPC
    require_plugin libXrdClHttp
    [[ "$src" == TLS* ]] && scheme=HTTPS
    src_url="${src}_${scheme}" dst_url="${dest}_${scheme}"
    src_port="${src}_PORT" dst_port="${dest}_PORT" data="${dest}_DATA"
    src_off=$(firefly_offset "$SRCFLY_RECORDS")
    dst_off=$(firefly_offset "$DSTFLY_RECORDS")
    run -0 xrdcp_tpc "$mode" "${!src_url}//ref.dat" "${!dst_url}/$path"
    run -0 cmp "$REF" "${!data}$path"
    if [[ "$mode" == pull ]]; then
        firefly_check "$DSTFLY_RECORDS" "$dst_off" 2 16 1 sent "$SIZE" \
            --src-port "${!src_port}" --afi loopback --socket --application http-put
        firefly_unchanged "$SRCFLY_RECORDS" "$src_off"
    else
        firefly_check "$SRCFLY_RECORDS" "$src_off" 2 16 1 sent "$SIZE" \
            --dst-port "${!dst_port}" --afi loopback --socket --application http-get
        firefly_unchanged "$DSTFLY_RECORDS" "$dst_off"
    fi
}

@test "a GET with SciTag 144 counts the file in usage.sent" {
    curl --silent --show-error --fail -H 'SciTag: 144' -o copy.dat \
        "http://127.0.0.1:${SERVER_PORT}/ref.dat"
    run -0 cmp "$REF" copy.dat
    firefly_check "$FIREFLY_RECORDS" "$OFF" 2 16 1 sent "$SIZE" \
        --src-port "$SERVER_PORT" --application http-get
}

@test "a PUT with SciTag 144 counts the file in usage.sent" {
    local path="/t${BATS_TEST_NUMBER}.dat"

    curl --silent --show-error --fail -H 'SciTag: 144' -T "$REF" \
        "http://127.0.0.1:${SERVER_PORT}${path}"
    run -0 cmp "$REF" "$SERVER_DATA$path"
    firefly_check "$FIREFLY_RECORDS" "$OFF" 2 16 1 sent "$SIZE" \
        --dst-port "$SERVER_PORT" --application http-put
}

@test "a GET with SciTag 10 reports the out-of-range mark" {
    curl --silent --show-error --fail -H 'SciTag: 10' -o copy.dat \
        "http://127.0.0.1:${SERVER_PORT}/ref.dat"
    run -0 cmp "$REF" copy.dat
    firefly_check "$FIREFLY_RECORDS" "$OFF" 0 0 1 sent "$SIZE" \
        --src-port "$SERVER_PORT" --application http-get
}

@test "a GET without SciTag sends no firefly" {
    curl --silent --show-error --fail -o copy.dat \
        "http://127.0.0.1:${SERVER_PORT}/ref.dat"
    run -0 cmp "$REF" copy.dat
    firefly_unchanged "$FIREFLY_RECORDS" "$OFF"
}

@test "a pull with SciTag 144 is marked by the active server" {
    local src_off dst_off dest

    require_plugin libXrdHttpTPC
    dest="/t${BATS_TEST_NUMBER}.dat"
    src_off=$(firefly_offset "$SRCFLY_RECORDS")
    dst_off=$(firefly_offset "$DSTFLY_RECORDS")
    run -0 http_copy /ref.dat "$dest" -H 'SciTag: 144'
    assert_output 202
    run -0 grep '^success' body.txt
    run -0 cmp "$SRC_DATA/ref.dat" "$DST_DATA$dest"
    # The active server emits for the server-to-server socket. The source
    # of that flow is the source server. The GET to the source has no SciTag.
    firefly_check "$DSTFLY_RECORDS" "$dst_off" 2 16 1 sent "$SIZE" \
        --src-port "$SRC_PORT" --socket --application http-put
    firefly_unchanged "$SRCFLY_RECORDS" "$src_off"
}

@test "a pull with TransferHeaderSciTag 144 is marked by the source server" {
    local src_off dst_off dest

    require_plugin libXrdHttpTPC
    dest="/t${BATS_TEST_NUMBER}.dat"
    src_off=$(firefly_offset "$SRCFLY_RECORDS")
    dst_off=$(firefly_offset "$DSTFLY_RECORDS")
    run -0 http_copy /ref.dat "$dest" -H 'TransferHeaderSciTag: 144'
    assert_output 202
    run -0 grep '^success' body.txt
    run -0 cmp "$SRC_DATA/ref.dat" "$DST_DATA$dest"
    firefly_check "$SRCFLY_RECORDS" "$src_off" 2 16 1 sent "$SIZE" \
        --src-port "$SRC_PORT" --application http-get
    firefly_unchanged "$DSTFLY_RECORDS" "$dst_off"
}

@test "a pull with SciTag 144 and 4 streams marks each data socket" {
    local src_off dst_off wide dest

    require_plugin libXrdHttpTPC
    # One socket carries one 16 MiB block, so four streams need 64 MiB.
    wide=$((64 * 1024 * 1024))
    dest="/t${BATS_TEST_NUMBER}.dat"
    make_random_file "$SRC_DATA/wide.dat" "$wide"
    src_off=$(firefly_offset "$SRCFLY_RECORDS")
    dst_off=$(firefly_offset "$DSTFLY_RECORDS")
    run -0 http_copy /wide.dat "$dest" -H 'SciTag: 144' -H 'X-Number-Of-Streams: 4'
    assert_output 202
    run -0 grep '^success' body.txt
    run -0 cmp "$SRC_DATA/wide.dat" "$DST_DATA$dest"
    firefly_check "$DSTFLY_RECORDS" "$dst_off" 2 16 4 sent "$wide" \
        --src-port "$SRC_PORT" --socket --application http-put --sum
    firefly_unchanged "$SRCFLY_RECORDS" "$src_off"
}

@test "a GET with SciTag 1024 reports experiment 16 and activity 0" {
    curl --silent --show-error --fail -H 'SciTag: 1024' -o copy.dat \
        "http://127.0.0.1:${SERVER_PORT}/ref.dat"
    run -0 cmp "$REF" copy.dat
    firefly_check "$FIREFLY_RECORDS" "$OFF" 16 0 1 sent "$SIZE" \
        --src-port "$SERVER_PORT" --application http-get
}

@test "a PUT with SciTag 1024 reports experiment 16 and activity 0" {
    local path="/t${BATS_TEST_NUMBER}.dat"

    curl --silent --show-error --fail -H 'SciTag: 1024' -T "$REF" \
        "http://127.0.0.1:${SERVER_PORT}${path}"
    run -0 cmp "$REF" "$SERVER_DATA$path"
    firefly_check "$FIREFLY_RECORDS" "$OFF" 16 0 1 sent "$SIZE" \
        --dst-port "$SERVER_PORT" --application http-put
}

@test "a GET with SciTag 144abc reports the out-of-range mark" {
    curl --silent --show-error --fail -H 'SciTag: 144abc' -o copy.dat \
        "http://127.0.0.1:${SERVER_PORT}/ref.dat"
    run -0 cmp "$REF" copy.dat
    firefly_check "$FIREFLY_RECORDS" "$OFF" 0 0 1 sent "$SIZE" \
        --src-port "$SERVER_PORT" --application http-get
}

@test "a pull with both SciTag headers keeps the SciTag of the COPY" {
    local src_off dst_off dest

    require_plugin libXrdHttpTPC
    dest="/t${BATS_TEST_NUMBER}.dat"
    src_off=$(firefly_offset "$SRCFLY_RECORDS")
    dst_off=$(firefly_offset "$DSTFLY_RECORDS")
    # 1024 would be experiment 16. Section 3.5.2 says it is ignored.
    run -0 http_copy /ref.dat "$dest" -H 'SciTag: 144' -H 'TransferHeaderSciTag: 1024'
    assert_output 202
    run -0 grep '^success' body.txt
    run -0 cmp "$SRC_DATA/ref.dat" "$DST_DATA$dest"
    firefly_check "$DSTFLY_RECORDS" "$dst_off" 2 16 1 sent "$SIZE" \
        --src-port "$SRC_PORT" --socket --application http-put
    firefly_unchanged "$SRCFLY_RECORDS" "$src_off"
}

@test "a marked pull uses the fixed route" {
    # tpc.fixed_route: the pull leaves from the address of the COPY request
    local off dest="/t${BATS_TEST_NUMBER}.dat"

    require_plugin libXrdHttpTPC
    [[ "$(uname)" == Linux ]] || skip "127.0.0.2 is not configured"
    off=$(firefly_offset "$DSTFLY_RECORDS")
    run -0 curl --silent --show-error -X COPY -H 'SciTag: 144' \
        -H "Source: http://127.0.0.1:${SRC_PORT}/ref.dat" \
        "http://127.0.0.2:${ROUTE_PORT}${dest}"
    assert_output --partial 'success'
    run -0 cmp "$REF" "$ROUTE_DATA$dest"
    firefly_check "$DSTFLY_RECORDS" "$off" 2 16 1 sent "$SIZE" \
        --src-port "$SRC_PORT" --dst-ip 127.0.0.2 --socket --application http-put
}

@test "a marked pull uses the next address when one does not answer" {
    # The source has a port on ::1 that drops new connections, as its queue is
    # full, and serves the file on 127.0.0.1. A pull has to try both addresses
    # soon, and not to wait for the connect timeout of a minute.
    local off port status=0 dest="/t${BATS_TEST_NUMBER}.dat"

    require_plugin libXrdHttpTPC
    [[ "$(uname)" == Linux ]] || skip "a full queue drops connections only on Linux"
    python3 "$BATS_TEST_DIRNAME/half-dead-source.py" "$BATS_FILE_TMPDIR" port 3>&- 4>&- &
    HELPER_PID=$!
    for _ in {1..100}; do
        [[ -s port ]] && break
        sleep 0.05
    done
    port=$(<port)
    if [[ "$port" == none ]]; then
        skip "the host has no ::1"
    fi
    off=$(firefly_offset "$DSTFLY_RECORDS")
    curl --silent --show-error --max-time 20 -o body.txt -X COPY \
        -H 'SciTag: 144' -H "Source: http://localhost:${port}/ref.dat" \
        "http://127.0.0.1:${DST_PORT}${dest}" || status=$?
    [[ "$status" == 0 ]]
    run -0 grep '^success' body.txt
    run -0 cmp "$REF" "$DST_DATA$dest"
    firefly_check "$DSTFLY_RECORDS" "$off" 2 16 1 sent "$SIZE" \
        --src-port "$port" --socket --application http-put
}

@test "a push with SciTag 144 is marked by the source server" {
    local src_off dst_off dest

    require_plugin libXrdHttpTPC
    dest="/t${BATS_TEST_NUMBER}.dat"
    src_off=$(firefly_offset "$SRCFLY_RECORDS")
    dst_off=$(firefly_offset "$DSTFLY_RECORDS")
    run -0 http_push /ref.dat "$dest" -H 'SciTag: 144'
    assert_output 202
    run -0 grep '^success' body.txt
    run -0 cmp "$SRC_DATA/ref.dat" "$DST_DATA$dest"
    # The source server sends the file. Its port on that socket is ephemeral,
    # and the destination's listen port is the destination of the flow.
    firefly_check "$SRCFLY_RECORDS" "$src_off" 2 16 1 sent "$SIZE" \
        --dst-port "$DST_PORT" --socket --application http-get
    firefly_unchanged "$DSTFLY_RECORDS" "$dst_off"
}

@test "an xrdcp pull with a SciTag header is marked by the active server" {
    check_xrdcp_tpc pull SRC DST
}

@test "an xrdcp push with a SciTag header is marked by the source server" {
    check_xrdcp_tpc push SRC DST
}

@test "an HTTPS pull with a SciTag header is marked by the active server" {
    check_xrdcp_tpc pull TLSSRC TLSDST
}

@test "an HTTPS push with a SciTag header is marked by the source server" {
    check_xrdcp_tpc push TLSSRC TLSDST
}

@test "a pull from a source that redirects marks both connections" {
    local off port dest="/t${BATS_TEST_NUMBER}.dat"

    require_plugin libXrdHttpTPC
    python3 "$BATS_TEST_DIRNAME/redirecting-source.py" \
        "http://127.0.0.1:${SRC_PORT}" port 3>&- 4>&- &
    HELPER_PID=$!
    wait_for 10 test -s port
    port=$(<port)
    off=$(firefly_offset "$DSTFLY_RECORDS")
    run -0 curl --silent --show-error -X COPY -H 'SciTag: 144' \
        -H "Source: http://127.0.0.1:${port}/ref.dat" \
        "http://127.0.0.1:${DST_PORT}${dest}"
    assert_output --partial 'success'
    run -0 cmp "$REF" "$DST_DATA$dest"
    # The first connection carries only the redirect, the second one the file
    firefly_check "$DSTFLY_RECORDS" "$off" 2 16 2 sent "$SIZE" \
        --sum --socket --application http-put
    run -0 firefly_dump "$DSTFLY_RECORDS" "$off"
    assert_output --partial "\"src-port\":${port},"
    assert_output --partial "\"src-port\":${SRC_PORT},"
}

@test "a later GET on an unmarked connection carries the SciTag" {
    # The first request has no tag, so the socket is not marked. The second
    # names one, and that mark has to start on the same connection. Curl
    # reports the new connections of each transfer; the second must be zero.
    local connects
    connects=$(curl --http1.1 --silent --show-error --fail \
        -H 'Connection: keep-alive' \
        -o first.dat --write-out '%{num_connects}\n' \
        "http://127.0.0.1:${SERVER_PORT}/ref.dat" \
        --next \
        -H 'Connection: keep-alive' -H 'SciTag: 144' \
        -o second.dat --write-out '%{num_connects}\n' \
        "http://127.0.0.1:${SERVER_PORT}/ref.dat") || return 1
    [[ "$(sed -n '2p' <<<"$connects")" == 0 ]]
    run -0 cmp "$REF" first.dat
    run -0 cmp "$REF" second.dat
    firefly_check "$FIREFLY_RECORDS" "$OFF" 2 16 1 sent "$SIZE" \
        --src-port "$SERVER_PORT" --application http-get
}

@test "a second GET on the same connection carries the second SciTag" {
    # --next reuses the connection. The second request names another flow,
    # so the first firefly ends and a new one starts on that socket.
    curl --http1.1 --silent --show-error --fail \
        -H 'Connection: keep-alive' -H 'SciTag: 144' \
        -o first.dat "http://127.0.0.1:${SERVER_PORT}/ref.dat" \
        --next \
        -H 'Connection: keep-alive' -H 'SciTag: 1024' \
        -o second.dat "http://127.0.0.1:${SERVER_PORT}/ref.dat"
    run -0 cmp "$REF" first.dat
    run -0 cmp "$REF" second.dat
    firefly_check "$FIREFLY_RECORDS" "$OFF" 2 16 1 sent "$SIZE" \
        --src-port "$SERVER_PORT" --application http-get --select
    firefly_check "$FIREFLY_RECORDS" "$OFF" 16 0 1 sent "$SIZE" \
        --src-port "$SERVER_PORT" --application http-get --select
    # The two tags are one socket. Two connections would not share a port.
    [[ "$(firefly_endpoint "$FIREFLY_RECORDS" "$OFF" 2 16)" == \
       "$(firefly_endpoint "$FIREFLY_RECORDS" "$OFF" 16 0)" ]]
}

@test "a second GET with the same SciTag keeps one firefly" {
    curl --http1.1 --silent --show-error --fail \
        -H 'Connection: keep-alive' -H 'SciTag: 144' \
        -o first.dat "http://127.0.0.1:${SERVER_PORT}/ref.dat" \
        --next \
        -H 'Connection: keep-alive' -H 'SciTag: 144' \
        -o second.dat "http://127.0.0.1:${SERVER_PORT}/ref.dat"
    run -0 cmp "$REF" first.dat
    run -0 cmp "$REF" second.dat
    firefly_check "$FIREFLY_RECORDS" "$OFF" 2 16 1 sent "$((2 * SIZE))" \
        --src-port "$SERVER_PORT" --application http-get
    # The check returns on the first read that has the one pair. A second
    # pair that arrives after that read would be another firefly for this
    # tag, and the test would still pass. Silence means it did not arrive.
    # A pair that lands between the check and the baseline would be in
    # that baseline, so the check runs again from OFF after the wait.
    firefly_unchanged "$FIREFLY_RECORDS" "$(firefly_offset "$FIREFLY_RECORDS")"
    firefly_check "$FIREFLY_RECORDS" "$OFF" 2 16 1 sent "$((2 * SIZE))" \
        --src-port "$SERVER_PORT" --application http-get
}

@test "an ignored SciTag keeps the configured default mark" {
    # The first GET has no header, so the default (2, 16) marks the socket.
    # The second names 1024. noscitag does not use that header, and the
    # firefly that is already (2, 16) has to stay and count both files.
    local off connects
    off=$(firefly_offset "$PLAINFLY_RECORDS")
    connects=$(curl --http1.1 --silent --show-error --fail \
        -H 'Connection: keep-alive' \
        -o first.dat --write-out '%{num_connects}\n' \
        "http://127.0.0.1:${PLAIN_PORT}/ref.dat" \
        --next \
        -H 'Connection: keep-alive' -H 'SciTag: 1024' \
        -o second.dat --write-out '%{num_connects}\n' \
        "http://127.0.0.1:${PLAIN_PORT}/ref.dat") || return 1
    [[ "$(sed -n '2p' <<<"$connects")" == 0 ]]
    run -0 cmp "$REF" first.dat
    run -0 cmp "$REF" second.dat
    firefly_check "$PLAINFLY_RECORDS" "$off" 2 16 1 sent "$((2 * SIZE))" \
        --src-port "$PLAIN_PORT"
    firefly_unchanged "$PLAINFLY_RECORDS" "$(firefly_offset "$PLAINFLY_RECORDS")"
    firefly_check "$PLAINFLY_RECORDS" "$off" 2 16 1 sent "$((2 * SIZE))" \
        --src-port "$PLAIN_PORT"
}

@test "an untagged GET after a tagged one is not counted" {
    # The flow id is a part of the flow (section 1), so this is not the same flow.
    local connects
    connects=$(curl --http1.1 --silent --show-error --fail \
        -H 'SciTag: 144' -o first.dat --write-out '%{num_connects}\n' \
        "http://127.0.0.1:${SERVER_PORT}/ref.dat" \
        --next --http1.1 --silent --show-error --fail \
        -o second.dat --write-out '%{num_connects}\n' \
        "http://127.0.0.1:${SERVER_PORT}/ref.dat") || return 1
    [[ "$(sed -n '2p' <<<"$connects")" == 0 ]]
    run -0 cmp "$REF" first.dat
    run -0 cmp "$REF" second.dat
    firefly_check "$FIREFLY_RECORDS" "$OFF" 2 16 1 sent "$SIZE" \
        --src-port "$SERVER_PORT" --application http-get --exact
}

@test "the end-time is the end of the transfer, not of the connection" {
    # The connection stays open for 3 seconds after the file.
    python3 - "$SERVER_PORT" <<-'EOF'
	import http.client, sys, time
	conn = http.client.HTTPConnection("127.0.0.1", int(sys.argv[1]))
	conn.request("GET", "/ref.dat", headers={"SciTag": "144"})
	conn.getresponse().read()
	time.sleep(3)
	conn.close()
	EOF
    firefly_check "$FIREFLY_RECORDS" "$OFF" 2 16 1 sent "$SIZE" \
        --src-port "$SERVER_PORT" --application http-get --exact \
        --max-seconds 2
}

@test "a PUT marked by the configured default names the client as the source" {
    # No SciTag header, so nothing but the open tells the direction.
    local off path="/t${BATS_TEST_NUMBER}.dat"

    off=$(firefly_offset "$PLAINFLY_RECORDS")
    curl --silent --show-error --fail -T "$REF" \
        "http://127.0.0.1:${PLAIN_PORT}${path}"
    run -0 cmp "$REF" "$PLAIN_DATA$path"
    firefly_check "$PLAINFLY_RECORDS" "$off" 2 16 1 sent "$SIZE" \
        --dst-port "$PLAIN_PORT" --exact
}
