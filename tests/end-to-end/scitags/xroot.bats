#!/usr/bin/env bash

# Fireflies for an XRootD transfer. The tag is scitag.flow on the URL. The
# sections named here are those of the SciTags specification, "Flow and Packet
# Marking Technical Specification".

load ../setup/server.bash
load firefly.bash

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
