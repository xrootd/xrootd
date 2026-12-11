#!/usr/bin/env bash

# A push copy with "Overwrite: F" writes the destination only when a HEAD
# request to it returned 404. It fails with 412 when the destination exists,
# or when its existence cannot be verified. Without the header, a push copy
# replaces the destination.

load ../../setup/server.bash

setup_file() {
	require_plugin libXrdHttpTPC
	start_server src http.cfg http-tpc.cfg
	start_server dst http.cfg http-tpc.cfg
}

teardown_file() {
	stop_servers
}

setup() {
	cd "$BATS_TEST_TMPDIR"
	F="/t$BATS_TEST_NUMBER.dat"
	echo 'source content' > "$SRC_DATA$F"
}

# push <destination URL> [curl argument...]
#
# Request a push copy of the file of the test, with the response in body.txt,
# and print the HTTP status
push() {
	local dst=$1
	shift

	curl --silent -X COPY -o body.txt -w '%{http_code}' -H "Destination: $dst" "$@" "$SRC_HTTP$F"
}

@test "an HTTP push copy with Overwrite: F over an existing file fails with 412" {
	echo 'existing content' > "$DST_DATA$F"
	run -0 push "$DST_HTTP$F" -H 'Overwrite: F'
	assert_output 412
}

@test "an HTTP push copy with Overwrite: F over an existing file reports that it exists" {
	echo 'existing content' > "$DST_DATA$F"
	push "$DST_HTTP$F" -H 'Overwrite: F'
	run -0 grep -F 'already exists' body.txt
}

@test "an HTTP push copy with Overwrite: F over an existing file keeps its content" {
	echo 'existing content' > "$DST_DATA$F"
	push "$DST_HTTP$F" -H 'Overwrite: F'
	assert_equal "$(<"$DST_DATA$F")" 'existing content'
}

@test "an HTTP push copy with Overwrite: F to a port without a server fails with 412" {
	run -0 push "http://localhost:$NO_SERVER_PORT$F" -H 'Overwrite: F'
	assert_output 412
}

@test "an HTTP push copy with Overwrite: F to a port without a server reports that the file cannot be verified" {
	push "http://localhost:$NO_SERVER_PORT$F" -H 'Overwrite: F'
	run -0 grep -F 'could not be verified' body.txt
}

@test "an HTTP push copy with Overwrite: F to a missing file returns 202" {
	run -0 push "$DST_HTTP$F" -H 'Overwrite: F'
	assert_output 202
}

@test "an HTTP push copy with Overwrite: F to a missing file writes the content of the source" {
	push "$DST_HTTP$F" -H 'Overwrite: F'
	assert_equal "$(<"$DST_DATA$F")" 'source content'
}

@test "an HTTP push copy without Overwrite over an existing file replaces its content" {
	echo 'existing content' > "$DST_DATA$F"
	push "$DST_HTTP$F"
	assert_equal "$(<"$DST_DATA$F")" 'source content'
}
