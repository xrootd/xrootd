#!/usr/bin/env bash

# Fireflies for an XRootD transfer. The tag is scitag.flow on the URL. The
# supplier of the data is the source of the flow: the server for a download,
# the client for an upload. The file bytes are usage.sent in both cases. The
# sections named here are those of the SciTags specification, "Flow and Packet
# Marking Technical Specification".

load ../setup/server.bash
load firefly.bash

# Print a UDP port that nothing listens on.
free_udp_port() {
    python3 -c 'import socket; s=socket.socket(type=socket.SOCK_DGRAM); s.bind(("", 0)); print(s.getsockname()[1])'
}

setup_file() {
    export SIZE=$((1024 * 1024))
    export REF="$BATS_FILE_TMPDIR/ref.dat"
    make_random_file "$REF" "$SIZE"
    start_collector firefly
    # Section 1.1 sends a second copy of each firefly to the peer. The
    # collector takes a free port and pmark.cfg points origin at it.
    start_collector peer
    start_server pmark.cfg
    cp "$REF" "$SERVER_DATA/ref.dat"

    # The file system asks for no async I/O. Debug ignores that.
    printf '%s\n' 'xrootd.async Debug force' 'xrd.timeout read 1' \
        > "$BATS_FILE_TMPDIR/async.cfg"
    start_server async pmark.cfg "$BATS_FILE_TMPDIR/async.cfg"
    cp "$REF" "$ASYNC_DATA/ref.dat"

    # Names from a registry file, not a flow id on the URL. cms/production
    # is the default. A path under /atlas is atlas/rebalancing. An explicit
    # scitag.flow still wins.
    start_collector namefly
    cat > "$BATS_FILE_TMPDIR/scitags.json" <<'EOF'
{
  "modified": "test",
  "experiments": [
    {
      "expName": "cms",
      "expId": 23,
      "activities": [
        {"activityName": "production", "activityId": 14}
      ]
    },
    {
      "expName": "atlas",
      "expId": 2,
      "activities": [
        {"activityName": "rebalancing", "activityId": 16}
      ]
    }
  ]
}
EOF
    cat > "$BATS_FILE_TMPDIR/named.cfg" <<EOF
set firefly = $NAMEFLY_PORT
set peer = $PEER_PORT
xrootd.pmark use firefly scitag
xrootd.pmark ffdest localhost:\$firefly,origin:\$peer
xrootd.pmark domain any
xrootd.pmark defsfile $BATS_FILE_TMPDIR/scitags.json
xrootd.pmark map2exp default cms
xrootd.pmark map2act cms default production
xrootd.pmark map2exp path /atlas atlas
xrootd.pmark map2act atlas default rebalancing
EOF
    start_server named "$BATS_FILE_TMPDIR/named.cfg"
    mkdir -p "$NAMED_DATA/atlas"
    cp "$REF" "$NAMED_DATA/ref.dat"
    cp "$REF" "$NAMED_DATA/atlas/ref.dat"

    # Nothing listens on the port of this collector, so the sends to it fail.
    start_collector deafpeer
    cat > "$BATS_FILE_TMPDIR/deaf.cfg" <<EOF
set firefly = $(free_udp_port)
set peer = $DEAFPEER_PORT
xrootd.pmark use firefly scitag
xrootd.pmark ffdest localhost:\$firefly,origin:\$peer
xrootd.pmark domain any
EOF
    start_server deaf "$BATS_FILE_TMPDIR/deaf.cfg"
    cp "$REF" "$DEAF_DATA/ref.dat"
}

teardown_file() {
    stop_servers
}

setup() {
    cd "$BATS_TEST_TMPDIR"
    OFF=$(firefly_offset "$FIREFLY_RECORDS")
}

@test "a download marked 144 counts the file in usage.sent" {
    xrdcp "$SERVER_URL4//ref.dat?scitag.flow=144" copy.dat
    run -0 cmp "$REF" copy.dat
    firefly_check "$FIREFLY_RECORDS" "$OFF" 2 16 1 sent "$SIZE" \
        --src-port "$SERVER_PORT" --application xrdcp
}

@test "a download marked 64 reports the out-of-range mark" {
    xrdcp "$SERVER_URL4//ref.dat?scitag.flow=64" copy.dat
    run -0 cmp "$REF" copy.dat
    firefly_check "$FIREFLY_RECORDS" "$OFF" 0 0 1 sent "$SIZE" \
        --src-port "$SERVER_PORT" --application xrdcp
}

@test "downloads report other experiment and activity pairs" {
    local spec flow exp act

    # 65 is experiment 1, activity 1. 2080 is 32 and 32. 65535 is 1023 and 63.
    for spec in 65:1:1 2080:32:32 65535:1023:63; do
        IFS=: read -r flow exp act <<<"$spec"
        OFF=$(firefly_offset "$FIREFLY_RECORDS")
        rm -f copy.dat
        xrdcp "$SERVER_URL4//ref.dat?scitag.flow=${flow}" copy.dat
        run -0 cmp "$REF" copy.dat
        firefly_check "$FIREFLY_RECORDS" "$OFF" "$exp" "$act" 1 sent "$SIZE" \
            --src-port "$SERVER_PORT" --application xrdcp
    done
}

@test "a download with no flow id uses the named default from the registry" {
    local off

    off=$(firefly_offset "$NAMEFLY_RECORDS")
    xrdcp "$NAMED_URL4//ref.dat" copy.dat
    run -0 cmp "$REF" copy.dat
    firefly_check "$NAMEFLY_RECORDS" "$off" 23 14 1 sent "$SIZE" \
        --src-port "$NAMED_PORT" --application xrdcp
}

@test "a download under /atlas uses the experiment mapped from that path" {
    local off

    off=$(firefly_offset "$NAMEFLY_RECORDS")
    xrdcp "$NAMED_URL4//atlas/ref.dat" copy.dat
    run -0 cmp "$REF" copy.dat
    firefly_check "$NAMEFLY_RECORDS" "$off" 2 16 1 sent "$SIZE" \
        --src-port "$NAMED_PORT" --application xrdcp
}

@test "scitag.flow overrides the named default" {
    local off

    off=$(firefly_offset "$NAMEFLY_RECORDS")
    xrdcp "$NAMED_URL4//ref.dat?scitag.flow=65535" copy.dat
    run -0 cmp "$REF" copy.dat
    firefly_check "$NAMEFLY_RECORDS" "$off" 1023 63 1 sent "$SIZE" \
        --src-port "$NAMED_PORT" --application xrdcp
}

@test "a download without scitag.flow sends no firefly" {
    xrdcp "$SERVER_URL4//ref.dat" copy.dat
    run -0 cmp "$REF" copy.dat
    firefly_unchanged "$FIREFLY_RECORDS" "$OFF"
}

@test "an IPv6 download reports the addresses of that flow" {
    require_ipv6
    xrdcp "$SERVER_URL6//ref.dat?scitag.flow=144" copy.dat
    run -0 cmp "$REF" copy.dat
    firefly_check "$FIREFLY_RECORDS" "$OFF" 2 16 1 sent "$SIZE" \
        --src-port "$SERVER_PORT" --application xrdcp \
        --afi ipv6 --address '::1'
}

@test "the copy sent to the peer matches the collector" {
    local peer

    peer=$(firefly_offset "$PEER_RECORDS")
    xrdcp "$SERVER_URL4//ref.dat?scitag.flow=144" copy.dat
    run -0 cmp "$REF" copy.dat
    firefly_check "$FIREFLY_RECORDS" "$OFF" 2 16 1 sent "$SIZE" \
        --src-port "$SERVER_PORT" --application xrdcp
    firefly_check "$PEER_RECORDS" "$peer" 2 16 1 sent "$SIZE" \
        --src-port "$SERVER_PORT" --application xrdcp
}

@test "a download marked 1024 reports experiment 16 and activity 0" {
    xrdcp "$SERVER_URL4//ref.dat?scitag.flow=1024" copy.dat
    run -0 cmp "$REF" copy.dat
    firefly_check "$FIREFLY_RECORDS" "$OFF" 16 0 1 sent "$SIZE" \
        --src-port "$SERVER_PORT" --application xrdcp
}

@test "a download marked 144abc sends no firefly" {
    xrdcp "$SERVER_URL4//ref.dat?scitag.flow=144abc" copy.dat
    run -0 cmp "$REF" copy.dat
    firefly_unchanged "$FIREFLY_RECORDS" "$OFF"
}

@test "a download via 127.0.0.2 sends the peer firefly from that address" {
    local peer new addr
    local -a got

    [[ "$(uname)" == Linux ]] ||
        skip 'the firefly source address is set with a Linux control message'
    python3 -c 'import socket; s=socket.socket(); s.bind(("127.0.0.2", 0))' \
        || skip '127.0.0.2 is not configured'
    # The client connects to 127.0.0.2 and its own address stays 127.0.0.1.
    # The server's end of the flow, and the datagram's source, are 127.0.0.2.
    # The source line is written before the datagram, so it can be one ahead.
    # The sources of these datagrams are the last lines, one per new datagram.
    peer=$(firefly_offset "$PEER_RECORDS")
    xrdcp "root://127.0.0.2:${SERVER_PORT}//ref.dat?scitag.flow=144" copy.dat
    run -0 cmp "$REF" copy.dat
    firefly_check "$FIREFLY_RECORDS" "$OFF" 2 16 1 sent "$SIZE" \
        --src-port "$SERVER_PORT" --application xrdcp \
        --src-ip 127.0.0.2 --dst-ip 127.0.0.1
    firefly_check "$PEER_RECORDS" "$peer" 2 16 1 sent "$SIZE" \
        --src-port "$SERVER_PORT" --application xrdcp \
        --src-ip 127.0.0.2 --dst-ip 127.0.0.1
    new=$(tail -c +$((peer + 1)) "$PEER_RECORDS" | wc -l | tr -d '[:space:]')
    mapfile -t got < <(tail -n "$new" "${PEER_RECORDS}.from")
    [[ "$new" -ge 1 && ${#got[@]} -eq "$new" ]]
    for addr in "${got[@]}"; do
        [[ "$addr" == 127.0.0.2 ]]
    done
}

@test "an upload marked 144 names the client as the source" {
    local path="/t${BATS_TEST_NUMBER}.dat"

    xrdcp "$REF" "$SERVER_URL4/$path?scitag.flow=144"
    run -0 cmp "$REF" "$SERVER_DATA$path"
    firefly_check "$FIREFLY_RECORDS" "$OFF" 2 16 1 sent "$SIZE" \
        --dst-port "$SERVER_PORT" --application xrdcp --exact
}

@test "a download with 3 streams marks the session and each substream" {
    local binds wide=$((32 * 1024 * 1024))

    # The copy takes a second, so all substreams are there before its end.
    make_random_file "$SERVER_DATA/wide.dat" "$wide"
    xrdcp --streams 3 --xrate 32m "$SERVER_URL4//wide.dat?scitag.flow=144" copy.dat
    run -0 cmp "$SERVER_DATA/wide.dat" copy.dat
    # The client logs kXR_bind successful for each substream. The session
    # connection is marked as well. The file is spread across the sockets,
    # so the sum of usage.sent covers it.
    binds=$(grep -c 'kXR_bind successful' "$XRD_LOGFILE" || true)
    [[ "$binds" -eq 3 ]]
    firefly_check "$FIREFLY_RECORDS" "$OFF" 2 16 "$((binds + 1))" sent "$wide" \
        --src-port "$SERVER_PORT" --application xrdcp --sum
}

@test "a second open on the same connection carries the second SciTag" {
    # One xrdfs session reuses the socket. The second cat asks for a
    # different flow id. xrdfs still exits 0 when a command fails, so each
    # payload is checked on its own. XRD_REQUESTTIMEOUT bounds a stuck transfer.
    xrdfs "$SERVER_URL4" <<-EOF
	cat -o first.dat /ref.dat?scitag.flow=144
	cat -o second.dat /ref.dat?scitag.flow=1024
	exit
	EOF
    run -0 cmp "$REF" first.dat
    run -0 cmp "$REF" second.dat
    firefly_check "$FIREFLY_RECORDS" "$OFF" 2 16 1 sent "$SIZE" \
        --src-port "$SERVER_PORT" --application xrdfs --select --exact
    firefly_check "$FIREFLY_RECORDS" "$OFF" 16 0 1 sent "$SIZE" \
        --src-port "$SERVER_PORT" --application xrdfs --select --exact
    [[ "$(firefly_endpoint "$FIREFLY_RECORDS" "$OFF" 2 16)" == \
       "$(firefly_endpoint "$FIREFLY_RECORDS" "$OFF" 16 0)" ]]
}

@test "untagged opens around a tagged one are not counted" {
    xrdfs "$SERVER_URL4" <<-EOF
	cat -o first.dat /ref.dat
	cat -o second.dat /ref.dat?scitag.flow=144
	cat -o third.dat /ref.dat
	exit
	EOF
    run -0 cmp "$REF" first.dat
    run -0 cmp "$REF" second.dat
    run -0 cmp "$REF" third.dat
    firefly_check "$FIREFLY_RECORDS" "$OFF" 2 16 1 sent "$SIZE" \
        --src-port "$SERVER_PORT" --application xrdfs --exact
}

@test "opens with the same SciTag on one connection are one flow" {
    xrdfs "$SERVER_URL4" <<-EOF
	cat -o first.dat /ref.dat?scitag.flow=144
	cat -o second.dat /ref.dat?scitag.flow=144
	exit
	EOF
    run -0 cmp "$REF" first.dat
    run -0 cmp "$REF" second.dat
    firefly_check "$FIREFLY_RECORDS" "$OFF" 2 16 1 sent "$((2 * SIZE))" \
        --src-port "$SERVER_PORT" --application xrdfs --exact
}

@test "a vector read that fails counts only the data that was sent" {
    # The first request succeeds. The second has a bad file handle after a good
    # one, so no data is sent. The third needs two responses, and only the
    # second of them fails.
    local first=1500000

    make_random_file "$SERVER_DATA/vector.dat" 2000000
    run -0 python3 "$BATS_TEST_DIRNAME/raw_client.py" "$SERVER_PORT" \
        "/vector.dat?scitag.flow=144" readv:0:0:1000,0:5000:2000 \
        readv:0:0:4000,9:0:4000 "readv:0:0:$first,0:$first:$first"
    assert_output "ok 3000
error 0
error $first"
    firefly_check "$FIREFLY_RECORDS" "$OFF" 2 16 1 sent $((3000 + first)) \
        --src-port "$SERVER_PORT" --exact
}

@test "a write that fails counts all the data that was received" {
    # The file is open only for reading. The server writes the first part of
    # the data, which fails, and has to read the rest of it.
    local bytes=5000000 port

    for port in "$SERVER_PORT" "$ASYNC_PORT"; do
        OFF=$(firefly_offset "$FIREFLY_RECORDS")
        run -0 python3 "$BATS_TEST_DIRNAME/raw_client.py" "$port" \
            "/ref.dat?scitag.flow=144" "write:$bytes"
        assert_output "error 0"
        firefly_check "$FIREFLY_RECORDS" "$OFF" 2 16 1 received "$bytes" \
            --src-port "$port" --exact
    done
}

@test "a page write that fails counts the data without the checksums" {
    local bytes=5000000 port offset

    for port in "$SERVER_PORT" "$ASYNC_PORT"; do
        for offset in 0 100; do
            OFF=$(firefly_offset "$FIREFLY_RECORDS")
            run -0 python3 "$BATS_TEST_DIRNAME/raw_client.py" "$port" \
                "/ref.dat?scitag.flow=144" "pgwrite:$offset:$bytes"
            assert_output "error 0"
            firefly_check "$FIREFLY_RECORDS" "$OFF" 2 16 1 received "$bytes" \
                --src-port "$port" --exact
        done
    done
}

@test "a write that fails and is cut off counts only the data that arrived" {
    local sent=3000000

    run -0 python3 "$BATS_TEST_DIRNAME/raw_client.py" "$ASYNC_PORT" \
        "/ref.dat?scitag.flow=144" "cut:5000000:$sent"
    firefly_check "$FIREFLY_RECORDS" "$OFF" 2 16 1 received "$sent" \
        --src-port "$ASYNC_PORT" --exact
}

@test "parallel copies on one connection count each file on its own tag" {
    # Two copies of one process share the connection. The files differ in
    # size, so bytes that land on the other tag are seen.
    local big=$((32 * 1024 * 1024))

    make_random_file "$SERVER_DATA/big.dat" "$big"
    mkdir out
    xrdcp --parallel 2 "$SERVER_URL4//big.dat?scitag.flow=144" \
        "$SERVER_URL4//ref.dat?scitag.flow=1024" out/
    run -0 cmp "$SERVER_DATA/big.dat" out/big.dat
    run -0 cmp "$REF" out/ref.dat
    firefly_check "$FIREFLY_RECORDS" "$OFF" 2 16 1 sent "$big" \
        --src-port "$SERVER_PORT" --application xrdcp --select --exact
    firefly_check "$FIREFLY_RECORDS" "$OFF" 16 0 1 sent "$SIZE" \
        --src-port "$SERVER_PORT" --application xrdcp --select --exact
    [[ "$(firefly_endpoint "$FIREFLY_RECORDS" "$OFF" 2 16)" == \
       "$(firefly_endpoint "$FIREFLY_RECORDS" "$OFF" 16 0)" ]]
}

@test "a data open is marked when tpc.stage is only text in another value" {
    # The exclusion is the CGI key tpc.stage, value copy. A note that
    # happens to contain that text still moves the file on this socket.
    xrdcp "$SERVER_URL4//ref.dat?note=tpc.stage=copy&scitag.flow=144" copy.dat
    run -0 cmp "$REF" copy.dat
    firefly_check "$FIREFLY_RECORDS" "$OFF" 2 16 1 sent "$SIZE" \
        --src-port "$SERVER_PORT" --application xrdcp
}

@test "an application name with JSON syntax is escaped" {
    # The first name closes the string and adds a key. The second is longer
    # than the firefly allows, and the cut must not split an escape.
    local quotes name

    printf -v quotes '%0.s"' {1..200}
    for name in 'my"app\x","activity-id":"1' "$quotes"; do
        OFF=$(firefly_offset "$FIREFLY_RECORDS")
        rm -f copy.dat
        xrdcp "$SERVER_URL4//ref.dat?scitag.flow=144&pmark.appname=${name}" copy.dat
        run -0 cmp "$REF" copy.dat
        firefly_check "$FIREFLY_RECORDS" "$OFF" 2 16 1 sent "$SIZE" \
            --src-port "$SERVER_PORT" --application "${name:0:53}"
    done
}

@test "the peer gets each firefly when the collector is down" {
    # The error of one send is reported by the next one. So it is the end of
    # the first flow that fails, and the start of a later one.
    local off

    for _ in 1 2 3; do
        off=$(firefly_offset "$DEAFPEER_RECORDS")
        rm -f copy.dat
        xrdcp "$DEAF_URL4//ref.dat?scitag.flow=144" copy.dat
        run -0 cmp "$REF" copy.dat
        firefly_check "$DEAFPEER_RECORDS" "$off" 2 16 1 sent "$SIZE" \
            --src-port "$DEAF_PORT" --application xrdcp
    done
}
