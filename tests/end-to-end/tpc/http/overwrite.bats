#!/usr/bin/env bash

# A push copy with "Overwrite: F" writes the destination only when a HEAD
# request to it returned 404. It fails with 412 when the destination exists,
# or when its existence cannot be verified. Without the header, a push copy
# replaces the destination, and sends no HEAD request to another path. The PUT
# of a push with "Overwrite: F" carries that header only, whatever the client
# asked to forward.

load ../../setup/server.bash

setup_file() {
	require_plugin libXrdHttpTPC
	start_server src http.cfg http-tpc.cfg
	start_server dst http.cfg http-tpc.cfg trace-http.cfg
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

# put_headers <path>
#
# Print the header lines of the PUT request to the path, as the destination got
# them
put_headers() {
	server_log dst | awk -v put="got hdr line: PUT $1 HTTP/1.1" '
		index($0, put) { found = 1; next }
		found && sub(/.*got hdr line: /, "") { sub(/\r$/, ""); if ($0 == "") exit; print }
	'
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

# The destination may be created between the HEAD and the PUT
@test "an HTTP push copy with Overwrite: F sends Overwrite: F alone on the PUT, despite a Copy-Header" {
	push "$DST_HTTP$F" -H 'Overwrite: F' -H 'copy-header: Overwrite: T'
	run -0 grep -i '^overwrite:' <(put_headers "$F")
	assert_output 'Overwrite: F'
}

@test "an HTTP push copy with Overwrite: F sends Overwrite: F alone on the PUT, despite TransferHeaders" {
	push "$DST_HTTP$F" -H 'Overwrite: F' -H 'TransferHeaderOverwrite: T' -H 'transferheaderOverwrite: T'
	run -0 grep -i '^overwrite:' <(put_headers "$F")
	assert_output 'Overwrite: F'
}

@test "an HTTP push copy without Overwrite over an existing file replaces its content" {
	echo 'existing content' > "$DST_DATA$F"
	push "$DST_HTTP$F"
	assert_equal "$(<"$DST_DATA$F")" 'source content'
}

@test "an HTTP push copy with Overwrite: F sends a HEAD request to the destination" {
	push "$DST_HTTP$F.copy" -H 'Overwrite: F'
	run -0 grep -F "got hdr line: HEAD $F.copy HTTP/1.1" <(server_log dst)
}

# only Overwrite: F or the same path on both ends needs the answer of a HEAD
@test "an HTTP push copy without Overwrite to another path sends no HEAD request to the destination" {
	push "$DST_HTTP$F.copy"
	run -1 grep -F "got hdr line: HEAD $F.copy HTTP/1.1" <(server_log dst)
}
