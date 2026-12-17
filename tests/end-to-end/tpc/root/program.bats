#!/usr/bin/env bash

# The destination server of a third-party copy over root:// runs a copy
# program, xrdcp by default, and takes the result of the copy from its output
# and its status. These tests use a script in place of xrdcp.

load ../../setup/server.bash

# A copy which hangs would wait for the time limit of CTest. A test takes
# less than 10 s.
# shellcheck disable=SC2034 # BATS reads it
BATS_TEST_TIMEOUT=60

setup_file() {
	start_server src tpc.cfg
	start_server dst tpc.cfg program-slow.cfg
}

teardown_file() {
	stop_servers
}

# no_copy_to <path>: no process, such as the copy program of a server, has
# the path on its command line. Only -f of pgrep is portable.
no_copy_to() {
	! pgrep -f -- "$1" > /dev/null
}

# copy_to <path>: a process has the path on its command line
copy_to() {
	pgrep -f -- "$1" > /dev/null
}

# tpc_failed <server> <file>: the server logged the failure of the copy to
# the file
tpc_failed() {
	server_log "$1" | grep -q "ofs_TPC: .* /$2 "
}

setup() {
	N=$BATS_TEST_NUMBER
	echo 'source content' > "$SRC_DATA/file_src$N"
}

teardown() {
	wait_for 10 no_copy_to "$DST_DATA/"
}

@test "a copy which the client abandons fails on the destination" {
	xrdcp -T only "$SRC_URL//file_src$N" "$DST_URL//file_dst$N" \
		> "$BATS_TEST_TMPDIR/client.log" 2>&1 &
	local client=$!
	wait_for 10 copy_to "$DST_DATA/file_dst$N"

	# The destination kills the copy program when the client goes away
	{ kill -9 "$client"; wait "$client" || true; } 2> /dev/null
	wait_for 10 tpc_failed dst "file_dst$N"
	run -0 grep -F 'killed by signal 9' <(server_log dst)
}
