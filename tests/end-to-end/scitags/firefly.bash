# Checks on the UDP fireflies a server sends to a collector started with
# start_collector (see server.bash, which this file expects to be loaded).
#
# A datagram is one line: syslog "<134>1", app-name xrootd, msgid
# firefly-json, then one JSON object. The copy the server sends to the peer
# (ffdest origin) does not reach the collector.
#
# firefly_check polls until the expected start/end pairs are in the file,
# then checks each pair. Clients are driven at 127.0.0.1, so afi is ipv4 and
# both addresses are 127.0.0.1. The counters are cumulative. Unless --sum,
# a socket that has not yet carried the file must reach the file size by
# the end datagram, and a socket that already has must grow by the whole
# file during the mark. With --sum the end counters are added, so bytes
# counted before the start datagram still count. Socket byte checks run
# only on Linux, where SockStats reads TCP_INFO. Elsewhere these counters
# are always zero, so only the firefly metadata is checked. On Linux a
# pair that is 0/0 is skipped for that socket (a bind-only parallel
# stream); the file-size minimum still applies to the sockets that
# reported bytes, and fails when every pair was skipped.

# firefly.py is the checker. This file is sourced, so the script sits beside it.
FIREFLY_CHECK=${BASH_SOURCE[0]%/*}/firefly.py

# The size of the collector file, so a later check reads only new datagrams.
firefly_offset() {
    wc -c < "$1" | tr -d '[:space:]'
}

# firefly_unchanged <records> <offset>
#
# Succeed when the collector file is still at <offset> after a second. The
# end datagram follows the close of the client, so the wait covers a late
# one. The size is read again after that wait: a datagram that arrives
# during it is growth, not silence. The clock is monotonic: SECONDS ticks
# once a second, so a wait that starts just before a tick can return after
# a fraction of a second and miss that datagram.
firefly_mono() {
    python3 -c 'import time; print("%.6f" % time.monotonic())'
}

firefly_unchanged() {
    local records=$1 offset=$2 start now size

    start=$(firefly_mono)
    while true; do
        size=$(firefly_offset "$records")
        if [[ "$size" != "$offset" ]]; then
            echo "collector $records grew from $offset to $size bytes" >&2
            firefly_dump "$records" "$offset"
            return 1
        fi
        now=$(firefly_mono)
        if python3 -c 'import sys; raise SystemExit(0 if float(sys.argv[2]) - float(sys.argv[1]) >= 1 else 1)' "$start" "$now"; then
            # A datagram can arrive after the last size read and before
            # this clock sample crosses one second. Read again.
            size=$(firefly_offset "$records")
            if [[ "$size" != "$offset" ]]; then
                echo "collector $records grew from $offset to $size bytes" >&2
                firefly_dump "$records" "$offset"
                return 1
            fi
            return 0
        fi
        sleep 0.2
    done
}

# Print the datagrams written after <offset>.
firefly_dump() {
    echo "--- $1 from byte $2 ---" >&2
    tail -c +$(( $2 + 1 )) "$1" >&2 || true
}

# The checker. gate waits; check asserts. See firefly_check.
firefly_py() {
    python3 "$FIREFLY_CHECK" "$@"
}

# firefly_gate <fatal> <records> <offset> <experiment> <activity> <pairs>
#
# Succeed when that many start/end pairs are in the collector, or when a
# datagram cannot match and the reason was written to <fatal>. Fail while
# the pairs are still arriving, so wait_for keeps polling.
firefly_gate() {
    local fatal=$1
    shift
    firefly_py gate "$fatal" "$@"
}

# firefly_endpoint <records> <offset> <experiment> <activity>
#
# Print the TCP ends of that tag's one pair: source, source port,
# destination, destination port. Two tags on one kept-alive connection
# print the same line.
firefly_endpoint() {
    firefly_py endpoint "$@"
}

# firefly_check <records> <offset> <experiment> <activity> <pairs>
#               <sent|received> <bytes> [--src-port P] [--dst-port P]
#               [--application NAME] [--afi ipv4|ipv6|loopback] [--address IP]
#               [--src-ip IP] [--dst-ip IP] [--select] [--sum]
#               [--exact] [--socket] [--max-seconds S] [--ongoing N]
#
# <bytes> is the minimum of usage.<direction>. A socket below that at
# the start datagram must reach it by the end datagram. A socket already
# at it must grow by it during the mark. With --sum, <bytes> is the
# minimum of the sum of the end counters, so bytes counted before the
# start datagram still count, and a connection whose counter did not
# grow is allowed. A 0/0 counter on one socket is skipped; if every
# socket is 0/0 the minimum fails. --socket says that the counters are those
# of the socket, as for an HTTP third-party copy, so the bytes are checked only
# on Linux. --afi and --address default to an IPv4 client at 127.0.0.1.
# --afi loopback accepts 127.0.0.1 and ::1, as a server that connects to
# the other one uses IPv6 when the host has it.
# --src-ip and --dst-ip override one side of that pair. --src-port and
# --dst-port are the known port of the flow. --select keeps this tag and
# ignores any other tag in the slice. --exact requires the counter to go
# from 0 to <bytes>, the file data of one flow. --max-seconds bounds the
# time from start-time to end-time. --ongoing is the number of ongoing
# datagrams in each pair, 0 by default. Their usage is not 0 and does not
# decrease.
firefly_check() {
    local records=$1 offset=$2 exp=$3 act=$4 pairs=$5 direction=$6 bytes=$7
    shift 7
    local fatal="${BATS_TEST_TMPDIR}/firefly.fatal"
    local select=() usage=()

    [[ " $* " == *" --select "* ]] && select=(--select)
    # SockStats fills counters only on Linux; elsewhere they stay zero. The
    # server counts the data of its own flows on each platform.
    [[ "$(uname)" == Linux || " $* " != *" --socket "* ]] && usage=(--usage)
    rm -f "$fatal"
    if ! wait_for 10 firefly_gate "$fatal" "$records" "$offset" "$exp" "$act" "$pairs" ${select[@]+"${select[@]}"}; then
        echo "timed out waiting for ${pairs} firefly pair(s) for experiment ${exp} activity ${act}" >&2
        firefly_py check "$records" "$offset" "$exp" "$act" "$pairs" "$direction" "$bytes" \
            ${usage[@]+"${usage[@]}"} "$@" >&2 || true
        firefly_dump "$records" "$offset"
        return 1
    fi
    if [[ -s "$fatal" ]]; then
        cat "$fatal" >&2
        firefly_dump "$records" "$offset"
        return 1
    fi
    if ! firefly_py check "$records" "$offset" "$exp" "$act" "$pairs" "$direction" "$bytes" \
            ${usage[@]+"${usage[@]}"} "$@"; then
        firefly_dump "$records" "$offset"
        return 1
    fi
}
