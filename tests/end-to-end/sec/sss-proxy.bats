#!/usr/bin/env bash

# A server which is also an sss client: a proxy accepts its clients with its
# server keytab (sec.protocol sss -s), and logs in to its origin with its
# client keytab (XrdSecSSSKT). Its first outbound connection loads the client
# keytab. That must not change the keytab which checks the clients of the
# proxy, or free it while connections use it (issue #3032).
#
# The proxy has the key "server" in its server keytab, and the key "outbound"
# in its client keytab. The origin has only the key "outbound". Each test has
# its own origin and proxy, as the first outbound connection happens once.
# Without a client keytab, the proxy logs in to its origin with its server
# keytab, and the origin then has the key "server".

load ../setup/server.bash

export XrdSecPROTOCOL=sss

# Close held connections and wait for them; the limit stops a hung test
# shellcheck disable=SC2034 # BATS reads it
BATS_TEST_TIMEOUT=120

setup_file() {
    SERVER_KT="$BATS_FILE_TMPDIR/server.keytab"
    OUTBOUND_KT="$BATS_FILE_TMPDIR/outbound.keytab"
    export SERVER_KT OUTBOUND_KT

    ( umask 077
      xrdsssadmin -k server -n 1 -u "$(id -un)" -g "$(id -gn)" add "$SERVER_KT" <<< y
      xrdsssadmin -k outbound -n 2 -u "$(id -un)" -g "$(id -gn)" add "$OUTBOUND_KT" <<< y
    ) > /dev/null
}

setup() {
    cd "$BATS_TEST_TMPDIR"
    require_plugin libXrdPss
}

# start_pair <origin keytab> [proxy client keytab]
#
# Start the origin with the server keytab, and the proxy with the server
# keytab $SERVER_KT and the client keytab. Without a client keytab, the proxy
# has no XrdSecSSSKT, and a HOME without the default keytab .xrd/sss.keytab.
start_pair() {
    local origin_kt=$1 client_kt=${2:-}

    SSS_SERVER_KT=$origin_kt start_server origin server-export sss-server.cfg
    echo 'sss proxy' > "$ORIGIN_DATA/file"

    if [[ -n "$client_kt" ]]; then
        ORIGIN="localhost:$ORIGIN_PORT" SSS_SERVER_KT=$SERVER_KT XrdSecSSSKT=$client_kt \
            start_server proxy server-export sss-server.cfg sss-proxy.cfg
    else
        ORIGIN="localhost:$ORIGIN_PORT" SSS_SERVER_KT=$SERVER_KT HOME=$BATS_TEST_TMPDIR \
            start_server proxy server-export sss-server.cfg sss-proxy.cfg
    fi
    PROXY_PID=$(<"$(_setup_rundir proxy)/xrootd.pid")
}

teardown() {
    close_held
    stop_servers
}

# login <keytab>: log in to the proxy with the key of the keytab. The query
# does not go to the origin.
login() {
    XrdSecSSSKT=$1 xrdfs "$PROXY_URL" query config version
}

# stat_through_proxy: a stat which the proxy forwards to the origin. It makes
# the first outbound connection of the proxy.
stat_through_proxy() {
    XrdSecSSSKT=$SERVER_KT xrdfs "$PROXY_URL" stat "$ORIGIN_DATA/file"
}

# hold <n>: open n connections to the proxy with the server key, and keep them
# open until close_held. xrdcl-api opens a path as the users u0, u1, ... with
# one connection for each user. The proxy does not export the path, thus it
# refuses the open itself, and makes no outbound connection.
HELD_PID=
hold() {
    XrdSecSSSKT=$SERVER_KT xrdcl-api open-users "localhost:$PROXY_PORT" /not-exported "$1" 60 \
        > held.out 2>&1 &
    HELD_PID=$!
    wait_for 20 logins "$1"
}

# logins <n>, disconnects <n>: the proxy logged the start or the end of at
# least n connections
logins() {
    (( $(grep -c ' login as ' "$PROXY_LOG") >= $1 ))
}

disconnects() {
    (( $(grep -c ' disc ' "$PROXY_LOG") >= $1 ))
}

proxy_ended() {
    ! is_running "$PROXY_PID"
}

# close_held: end the program of the held connections; the system closes them
close_held() {
    [[ -n "$HELD_PID" ]] || return 0
    kill "$HELD_PID" 2>/dev/null || true
    wait "$HELD_PID" || true
    HELD_PID=
}

@test "a client with the key of the server keytab of the proxy logs in" {
    start_pair "$OUTBOUND_KT" "$OUTBOUND_KT"
    run -0 login "$SERVER_KT"
}

@test "a client with the key of the client keytab of the proxy does not log in" {
    start_pair "$OUTBOUND_KT" "$OUTBOUND_KT"
    run ! login "$OUTBOUND_KT"
}

@test "a stat through the proxy reaches the origin with the client keytab" {
    start_pair "$OUTBOUND_KT" "$OUTBOUND_KT"
    run -0 stat_through_proxy
    assert_output --partial 'Size:   10'
}

@test "the proxy accepts its server key after its first outbound connection" {
    start_pair "$OUTBOUND_KT" "$OUTBOUND_KT"
    stat_through_proxy
    run -0 login "$SERVER_KT"
}

@test "the proxy refuses its client key after its first outbound connection" {
    start_pair "$OUTBOUND_KT" "$OUTBOUND_KT"
    stat_through_proxy
    run ! login "$OUTBOUND_KT"
}

@test "the proxy runs on when connections of before its first outbound connection close" {
    local ended

    require_commands xrdcl-api
    start_pair "$OUTBOUND_KT" "$OUTBOUND_KT"
    hold 3
    stat_through_proxy
    # more connections, which allocate memory before the held ones close
    login "$SERVER_KT" || true
    login "$OUTBOUND_KT" || true
    ended=$(grep -c ' disc ' "$PROXY_LOG")
    close_held

    # Each connection logs its end, and then deletes its sss object. A second
    # delete of the server keytab, which the other connections have used
    # since the first one, ends the proxy right after the line.
    wait_for 10 disconnects $(( ended + 3 )) || true
    wait_for 2 proxy_ended || true
    run -0 is_running "$PROXY_PID"
}

@test "a proxy without a client keytab logs in to its origin with its server keytab" {
    start_pair "$SERVER_KT"
    run -0 stat_through_proxy
    assert_output --partial 'Size:   10'
}
