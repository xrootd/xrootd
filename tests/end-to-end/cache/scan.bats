#!/usr/bin/env bash

# File opens during the initial scan of the cache, which wait for the scan of
# the directory of the file. The cache restarts with the preload library
# slowscan, which makes the stat of each entry named slow-* take 10 ms. The
# cache starts on an empty data directory and restarts on 20 directories of 25
# file pairs, so that the scan of the restart takes about 10 s. A file of one of
# them is opened during that scan. The tests share this state.

load cache.bash

# BATS stops a test and its processes after this time
# shellcheck disable=SC2034 # BATS reads it
BATS_TEST_TIMEOUT=120

# The number of initial scans which the cache has completed
scans_completed() {
    grep -c 'Initial directory scan complete' "$CACHE_LOG"
}

# The duration in seconds of the last initial scan in the saved log
scan_duration() {
    sed -n 's/.*Initial directory scan complete, duration=\([0-9]*\)s.*/\1/p' "$BATS_FILE_TMPDIR/cache.log" | tail -1
}

# The cache logs this after the end of the scan and its summary of the waits
_startups_finished_at_least() {
    (( $(grep -c 'First process_queues finished' "$CACHE_LOG") >= $1 ))
}

setup_file() {
    [[ "$(uname)" == Linux ]] || skip "the preload library slowscan works only on Linux"
    require_commands xrdcp
    start_server origin
    export ORIGIN="localhost:$ORIGIN_PORT"
    start_server cache cache
    wait_for 30 _startups_finished_at_least 1

    local d i
    for (( d = 1; d <= 20; d++ )); do
        mkdir -p "$CACHE_DATA/scan/d$d"
        for (( i = 1; i <= 25; i++ )); do
            : > "$CACHE_DATA/scan/d$d/slow-$i.dat"
            : > "$CACHE_DATA/scan/d$d/slow-$i.dat.cinfo"
        done
    done
    make_origin_file scan/d5/target.dat 8

    SETUP_PRELOAD=$SLOWSCAN restart_server cache
    xrdcp -f "$CACHE_URL//scan/d5/target.dat" "$BATS_FILE_TMPDIR/target.dat"
    scans_completed > "$BATS_FILE_TMPDIR/scans_at_open"
    wait_for 60 _startups_finished_at_least 2
    # Each test starts with an empty log of the servers of the file
    cp "$CACHE_LOG" "$BATS_FILE_TMPDIR/cache.log"
}

teardown_file() {
    stop_servers
}

setup() {
    cd "$BATS_TEST_TMPDIR"
}

@test "the preload library makes the initial scan of the restart take long" {
    run -0 scan_duration
    (( output >= 5 )) || fail "the initial scan took $output s, the preload library did not slow it down"
}

@test "an open during the initial scan returns before the scan has read all directories" {
    run -0 cat "$BATS_FILE_TMPDIR/scans_at_open"
    assert_output 1
}

@test "an open during the initial scan has the content of the origin" {
    run -0 cmp "$ORIGIN_DATA/scan/d5/target.dat" "$BATS_FILE_TMPDIR/target.dat"
}

@test "the end of the initial scan reports the open which waited for it" {
    run -0 grep -cE '1 file opens waited for the initial scan of their directories, the longest for [0-9]+s' "$BATS_FILE_TMPDIR/cache.log"
    assert_output 1
}
