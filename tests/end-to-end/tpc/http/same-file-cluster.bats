#!/usr/bin/env bash

# Copies onto the same file in a cluster, where either end of a copy can name
# the manager rather than the data server which holds the file (issue #2925).
# The file of each test is on the data server "srv1" only, thus a copy naming
# the manager for it lands back on srv1. A pull follows the redirect of its
# HEAD request to the source, a push sends a HEAD request to the destination,
# and the check runs again on the URL where that request ended.

load ../../setup/cluster.bash

setup_file() {
	require_plugin libXrdHttpTPC
	start_manager man "" http.cfg redirector.cfg
	start_data_server srv1 man http.cfg redirector.cfg
	start_data_server srv2 man http.cfg redirector.cfg
	wait_for_cluster man 2
}

teardown_file() {
	stop_servers
}

setup() {
	cd "$BATS_TEST_TMPDIR"
	F="/t$BATS_TEST_NUMBER.dat"
	echo 'source content' > "$SRV1_DATA$F"
}

# copy <pull|push> <source URL> <destination URL>
#
# Request the copy, following the redirects of the manager, with the response
# in body.txt, and print the HTTP status
copy() {
	local header url

	if [[ "$1" == pull ]]; then
		header="Source: $2" url=$3
	else
		header="Destination: $3" url=$2
	fi

	curl --silent -L -X COPY -o body.txt -w '%{http_code}' -H "$header" "$url"
}

@test "an HTTP pull copy from another data server reports success" {
	copy pull "$SRV1_HTTP$F" "$SRV2_HTTP$F.copy"
	run -0 grep '^success' body.txt
}

@test "an HTTP push copy to another data server reports success" {
	copy push "$SRV1_HTTP$F" "$SRV2_HTTP$F.copy"
	run -0 grep '^success' body.txt
}

# a check of the path alone would reject it
@test "an HTTP pull copy from another data server to the same path reports success" {
	copy pull "$SRV1_HTTP$F" "$SRV2_HTTP$F"
	run -0 grep '^success' body.txt
}

# the redirect of the manager names srv1, but the paths differ
@test "an HTTP pull copy from the manager to another path reports success" {
	copy pull "$MAN_HTTP$F" "$SRV1_HTTP$F.copy"
	run -0 grep '^success' body.txt
}

@test "an HTTP push copy to the manager to another path reports success" {
	copy push "$SRV1_HTTP$F" "$MAN_HTTP$F.copy"
	run -0 grep '^success' body.txt
}

# The manager selects a data server for the new file: the open of the copy
# stalls first, then the manager redirects the copy.
@test "an HTTP pull copy at the manager to a new file reports success" {
	copy pull "$SRV1_HTTP$F" "$MAN_HTTP$F.copy"
	run -0 grep '^success' body.txt
}

# The manager locates the data server which holds the file.
@test "an HTTP pull copy at the manager over an existing file reports success" {
	echo 'existing content' > "$SRV2_DATA$F.copy"
	copy pull "$SRV1_HTTP$F" "$MAN_HTTP$F.copy"
	run -0 grep '^success' body.txt
}

# the Host header names the remote end
@test "an HTTP pull copy naming a data server on both ends fails with 400" {
	run -0 copy pull "$SRV1_HTTP$F" "$SRV1_HTTP$F"
	assert_output 400
}

@test "an HTTP push copy naming a data server on both ends fails with 400" {
	run -0 copy push "$SRV1_HTTP$F" "$SRV1_HTTP$F"
	assert_output 400
}

# only the redirect of the manager shows that both ends are one file
@test "an HTTP pull copy at a data server from the manager onto the same file fails with 400" {
	run -0 copy pull "$MAN_HTTP$F" "$SRV1_HTTP$F"
	assert_output 400
}

@test "an HTTP pull copy at a data server from the manager onto the same file keeps its content" {
	copy pull "$MAN_HTTP$F" "$SRV1_HTTP$F"
	assert_equal "$(<"$SRV1_DATA$F")" 'source content'
}

@test "an HTTP push copy at a data server to the manager onto the same file fails with 400" {
	run -0 copy push "$SRV1_HTTP$F" "$MAN_HTTP$F"
	assert_output 400
}

@test "an HTTP push copy at a data server to the manager onto the same file keeps its content" {
	copy push "$SRV1_HTTP$F" "$MAN_HTTP$F"
	assert_equal "$(<"$SRV1_DATA$F")" 'source content'
}

@test "an HTTP pull copy naming the manager on both ends fails with 400" {
	run -0 copy pull "$MAN_HTTP$F" "$MAN_HTTP$F"
	assert_output 400
}

@test "an HTTP push copy naming the manager on both ends fails with 400" {
	run -0 copy push "$MAN_HTTP$F" "$MAN_HTTP$F"
	assert_output 400
}

# The manager redirects the copy to srv1, which then names itself on both
# ends: the open of the destination at the manager must not stop it first.
@test "an HTTP pull copy at the manager from a data server onto the same file fails with 400" {
	run -0 copy pull "$SRV1_HTTP$F" "$MAN_HTTP$F"
	assert_output 400
}

@test "an HTTP pull copy at the manager from a data server onto the same file keeps its content" {
	copy pull "$SRV1_HTTP$F" "$MAN_HTTP$F"
	assert_equal "$(<"$SRV1_DATA$F")" 'source content'
}
