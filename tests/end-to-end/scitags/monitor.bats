#!/usr/bin/env bash

# The U record of the monitoring, which names the experiment and the activity
# of a user. It comes from the first mark of the session, with or without flow
# marking on the server, and also for the control connection of a third-party
# copy, although that has no firefly.

load ../setup/server.bash
load firefly.bash

setup_file() {
    export REF="$BATS_FILE_TMPDIR/ref.dat"
    make_random_file "$REF" 1048576
    start_collector firefly
    start_collector peer
    start_collector mon
    cat > "$BATS_FILE_TMPDIR/mon.cfg" <<-EOF
	xrootd.monitor all dest files info user localhost:$MON_PORT
	EOF
    start_server marked tpc.cfg pmark.cfg "$BATS_FILE_TMPDIR/mon.cfg"
    start_server plain tpc.cfg "$BATS_FILE_TMPDIR/mon.cfg"
    start_server src tpc.cfg
    cp "$REF" "$MARKED_DATA/ref.dat"
    cp "$REF" "$MARKED_DATA/other.dat"
    cp "$REF" "$PLAIN_DATA/ref.dat"
    cp "$REF" "$SRC_DATA/ref.dat"
}

teardown_file() {
    stop_servers
}

setup() {
    cd "$BATS_TEST_TMPDIR"
    OFF=$(firefly_offset "$MON_RECORDS")
}

# check_marks [<experiment> <activity>]
#
# The new U records have to be exactly one with this mark, or none.
check_marks() {
    local want=${1:+Ec=$1&Ac=$2}

    if [[ -n "$want" ]]; then
        for _ in {1..100}; do
            new_marks | grep -q . && break
            sleep 0.05
        done
    fi
    sleep 1 # One more record would be an error
    run new_marks
    assert_output "$want"
}

new_marks() {
    tail -c +$((OFF + 1)) "$MON_RECORDS" | grep -a -o 'Ec=[0-9]*&Ac=[0-9]*'
}

@test "a download reports its mark" {
    xrdcp "$MARKED_URL//ref.dat?scitag.flow=144" marked.dat
    check_marks 2 16
}

@test "a download reports its mark without flow marking" {
    xrdcp "$PLAIN_URL//ref.dat?scitag.flow=144" plain.dat
    check_marks 2 16
}

@test "a third-party copy reports its mark" {
    xrdcp -T only "$SRC_URL//ref.dat" "$MARKED_URL//copy.dat?scitag.flow=144"
    run -0 cmp "$REF" "$MARKED_DATA/copy.dat"
    check_marks 2 16
}

@test "a third-party copy reports its mark without flow marking" {
    xrdcp -T only "$SRC_URL//ref.dat" "$PLAIN_URL//copy.dat?scitag.flow=144"
    run -0 cmp "$REF" "$PLAIN_DATA/copy.dat"
    check_marks 2 16
}

@test "a session reports only its first mark" {
    xrdcp "$MARKED_URL//ref.dat?scitag.flow=144" \
        "$MARKED_URL//other.dat?scitag.flow=1024" .
    check_marks 2 16
}

@test "a download without a tag reports no mark" {
    xrdcp "$MARKED_URL//ref.dat" untagged.dat
    check_marks
}
