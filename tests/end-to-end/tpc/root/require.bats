#!/usr/bin/env bash

# The option require of ofs.tpc on the source server of a third-party copy
# over root:// selects the authentication protocols of the client which starts
# the copy, and of the destination server which reads the file. Both use unix
# authentication in the tests.

load ../../setup/server.bash

setup_file() {
	start_server dst tpc.cfg
	start_server clientunix tpc.cfg require-client-unix.cfg
	start_server clientkrb5 tpc.cfg require-client-krb5.cfg
	start_server destkrb5 tpc.cfg require-dest-krb5.cfg
}

teardown_file() {
	stop_servers
}

# no_copy_to <path>: no process, such as the copy program of a server, has
# the path on its command line. Only -f of pgrep is portable.
no_copy_to() {
	! pgrep -f -- "$1" > /dev/null
}

setup() {
	N=$BATS_TEST_NUMBER
	echo 'source content' > "$CLIENTUNIX_DATA/file_src$N"
	echo 'source content' > "$CLIENTKRB5_DATA/file_src$N"
	echo 'source content' > "$DESTKRB5_DATA/file_src$N"
}

# When a copy fails, the copy program of the destination can run on after the
# client: it ends when the source refuses it, or the destination kills it
# when the client goes away. It must end before the next test, and before
# stop_servers, which fails when a process survives. The log of the
# destination does not tell when the program ends, thus wait for the process.
teardown() {
	wait_for 10 no_copy_to "$DST_DATA/"
}

@test "a copy succeeds when the client uses the required protocol" {
	run -0 xrdcp -T only "$CLIENTUNIX_URL//file_src$N" "$DST_URL//file_dst$N"
	run -0 cmp "$CLIENTUNIX_DATA/file_src$N" "$DST_DATA/file_dst$N"
}

@test "a copy fails when the client uses another protocol" {
	run ! xrdcp -T only "$CLIENTKRB5_URL//file_src$N" "$DST_URL//file_dst$N"
	assert_output --partial 'improper tpc authentication'
}

@test "a copy fails when the destination uses another protocol" {
	run ! xrdcp -T only "$DESTKRB5_URL//file_src$N" "$DST_URL//file_dst$N"
	assert_output --partial 'improper tpc authentication'
}

@test "a server with require without a protocol does not start" {
	run ! start_server noauth tpc.cfg require-noauth.cfg
	assert_output --partial 'tpc require auth not specified'
}
