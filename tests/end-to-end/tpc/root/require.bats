#!/usr/bin/env bash

# The option require of ofs.tpc on the source server of a third-party copy
# over root:// selects the authentication protocols of the client which starts
# the copy, and of the destination server which reads the file. Both use unix
# authentication in the tests. A protocol with a "+" also requires TLS.

load ../../setup/server.bash

# A copy which hangs would wait for the time limit of CTest. A copy takes
# less than one second.
# shellcheck disable=SC2034 # BATS reads it
BATS_TEST_TIMEOUT=60

# The client and the copy program of the destination trust the CA of the
# certificate of the servers with TLS
export X509_CERT_DIR=$CREDENTIALS

setup_file() {
	start_server dst tpc.cfg
	start_server clientunix tpc.cfg require-client-unix.cfg
	start_server clientkrb5 tpc.cfg require-client-krb5.cfg
	start_server destkrb5 tpc.cfg require-dest-krb5.cfg
	start_server alltls tpc.cfg tls.cfg require-all-unix-tls.cfg
	start_server allplain tpc.cfg require-all-unix-plain.cfg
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
	echo 'source content' > "$ALLTLS_DATA/file_src$N"
	echo 'source content' > "$ALLPLAIN_DATA/file_src$N"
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

@test "a copy succeeds when the client and the destination use the required protocol and TLS" {
	run -0 xrdcp -T only "$ALLTLS_URL//file_src$N" "$DST_URL//file_dst$N"
	run -0 cmp "$ALLTLS_DATA/file_src$N" "$DST_DATA/file_dst$N"
}

@test "a copy fails when the client uses the required protocol without TLS" {
	run ! xrdcp -T only "$ALLPLAIN_URL//file_src$N" "$DST_URL//file_dst$N"
	assert_output --partial 'Operation not supported'
}

# The attempt of a third-party copy creates the destination file before the
# fallback, thus -f.
@test "a copy with --tpc first without TLS falls back to a normal copy" {
	run -0 xrdcp -f -T first "$ALLPLAIN_URL//file_src$N" "$DST_URL//file_dst$N"
	run -0 cmp "$ALLPLAIN_DATA/file_src$N" "$DST_DATA/file_dst$N"
}

# xrdcp does not ask the source for a copy without TLS, thus the test asks
# with the cgi of the client.
@test "the source refuses the open of a copy without TLS" {
	run ! xrdcp -f "$ALLPLAIN_URL//file_src$N?tpc.key=test&tpc.dst=localhost" \
		"$BATS_TEST_TMPDIR/file"
	assert_output --partial 'unencrypted tpc disallowed'
}

@test "a server with require without a protocol does not start" {
	run ! start_server noauth tpc.cfg require-noauth.cfg
	assert_output --partial 'tpc require auth not specified'
}
