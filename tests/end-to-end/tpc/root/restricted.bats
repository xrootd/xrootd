#!/usr/bin/env bash

# The server runs the copy program of a third-party copy over root:// in the
# restricted mode of the client. The source server "src" redirects the open of
# /tpc_redirfile by the copy program to a local file of the destination host
# (fault injection of libXrdOssTests).

load ../../setup/server.bash

setup_file() {
	echo 'local secret' > "$BATS_FILE_TMPDIR/secret.txt"
	export XRDOSSTESTS_REDIRECT_URL="file://localhost$BATS_FILE_TMPDIR/secret.txt"
	start_server src tpc.cfg faults.cfg
	start_server dst tpc.cfg
	start_server nolocal tpc.cfg deny-local.cfg
}

teardown_file() {
	stop_servers
}

setup() {
	N=$BATS_TEST_NUMBER
	echo 'source content' > "$SRC_DATA/file_src$N"
	echo 'remote content' > "$SRC_DATA/tpc_redirfile"
}

@test "a copy from a local source succeeds with tpc.allow local" {
	run -0 xrdcp -T only "$SRC_URL//file_src$N" "$DST_URL//file_dst$N"
	run -0 cmp "$SRC_DATA/file_src$N" "$DST_DATA/file_dst$N"
}

@test "a copy from a local source fails without tpc.allow local" {
	run ! xrdcp -T only "$SRC_URL//file_src$N" "$NOLOCAL_URL//file_dst$N"
	assert_output --partial 'local address refused in restricted mode'
	run ! cmp "$SRC_DATA/file_src$N" "$NOLOCAL_DATA/file_dst$N"
}

@test "a copy fails when the source redirects to a local file" {
	run ! xrdcp -T only "$SRC_URL//tpc_redirfile" "$DST_URL//file_dst$N"
	assert_output --partial 'Invalid redirect URL'
	run ! cmp "$BATS_FILE_TMPDIR/secret.txt" "$DST_DATA/file_dst$N"
}
