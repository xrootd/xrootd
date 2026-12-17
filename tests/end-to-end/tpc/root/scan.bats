#!/usr/bin/env bash

# The option scan of ofs.tpc selects the output of the copy program from which
# the server takes the error message of a failed third-party copy over
# root://. The source server "src" redirects the open of /tpc_redirfile by the
# copy program to a local file (fault injection of libXrdOssTests). The copy
# program refuses the redirect, and writes "Invalid redirect URL" to its
# standard error. In server mode, xrdcp writes nothing to its standard output.

load ../../setup/server.bash

# A wrong setting of scan made the server wait for the end of the output of
# the copy program without end. A copy takes less than one second.
# shellcheck disable=SC2034 # BATS reads it
BATS_TEST_TIMEOUT=60

setup_file() {
	echo 'local secret' > "$BATS_FILE_TMPDIR/secret.txt"
	export XRDOSSTESTS_REDIRECT_URL="file://localhost$BATS_FILE_TMPDIR/secret.txt"
	start_server src tpc.cfg faults.cfg
	start_server scanall tpc.cfg scan-all.cfg
	start_server scanerr tpc.cfg scan-stderr.cfg
	start_server scanout tpc.cfg scan-stdout.cfg
}

teardown_file() {
	stop_servers
}

setup() {
	N=$BATS_TEST_NUMBER
	echo 'source content' > "$SRC_DATA/file_src$N"
	echo 'remote content' > "$SRC_DATA/tpc_redirfile"
}

@test "a copy to a server with scan all succeeds" {
	run -0 xrdcp -T only "$SRC_URL//file_src$N" "$SCANALL_URL//file_dst$N"
	run -0 cmp "$SRC_DATA/file_src$N" "$SCANALL_DATA/file_dst$N"
}

@test "a failed copy to a server with scan all gives the error of the copy program" {
	run ! xrdcp -T only "$SRC_URL//tpc_redirfile" "$SCANALL_URL//file_dst$N"
	assert_output --partial 'Invalid redirect URL'
}

@test "a copy to a server with scan stderr succeeds" {
	run -0 xrdcp -T only "$SRC_URL//file_src$N" "$SCANERR_URL//file_dst$N"
	run -0 cmp "$SRC_DATA/file_src$N" "$SCANERR_DATA/file_dst$N"
}

@test "a failed copy to a server with scan stderr gives the error of the copy program" {
	run ! xrdcp -T only "$SRC_URL//tpc_redirfile" "$SCANERR_URL//file_dst$N"
	assert_output --partial 'Invalid redirect URL'
}

@test "a copy to a server with scan stdout succeeds" {
	run -0 xrdcp -T only "$SRC_URL//file_src$N" "$SCANOUT_URL//file_dst$N"
	run -0 cmp "$SRC_DATA/file_src$N" "$SCANOUT_DATA/file_dst$N"
}

@test "a failed copy to a server with scan stdout gives only the exit status of the copy program" {
	run ! xrdcp -T only "$SRC_URL//tpc_redirfile" "$SCANOUT_URL//file_dst$N"
	assert_output --partial 'Copy failed with return code 53'
}

@test "a server with an unknown scan type does not start" {
	run ! start_server scanbad tpc.cfg scan-invalid.cfg
	assert_output --partial 'invalid scan type - both'
}
