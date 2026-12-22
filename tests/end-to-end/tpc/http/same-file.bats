#!/usr/bin/env bash

# A copy whose source and destination are the same file fails with 400 (issue
# #2925): a pull truncates its destination and a push replaces it before
# anything is read. The server "dfs" shares the filesystem of "src" (dfs.cfg),
# thus the same path on both servers is the same file.

load ../../setup/server.bash

setup_file() {
	require_plugin libXrdHttpTPC
	start_server src http.cfg http-tpc.cfg tpc-timeout.cfg
	start_server dfs http.cfg http-tpc.cfg tpc-timeout.cfg dfs.cfg
}

teardown_file() {
	stop_servers
}

setup() {
	cd "$BATS_TEST_TMPDIR"
	F="/t$BATS_TEST_NUMBER.dat"
	echo 'source content' > "$SRC_DATA$F"
}

# copy <pull|push> <source URL> <destination URL>
#
# Request the copy, with the response in body.txt, and print the HTTP status
copy() {
	local header url

	if [[ "$1" == pull ]]; then
		header="Source: $2" url=$3
	else
		header="Destination: $3" url=$2
	fi

	curl --silent -X COPY -o body.txt -w '%{http_code}' -H "$header" "$url"
}

@test "an HTTP pull copy of a file onto itself fails with 400" {
	run -0 copy pull "$SRC_HTTP$F" "$SRC_HTTP$F"
	assert_output 400
}

@test "an HTTP pull copy of a file onto itself keeps its content" {
	copy pull "$SRC_HTTP$F" "$SRC_HTTP$F"
	assert_equal "$(<"$SRC_DATA$F")" 'source content'
}

@test "an HTTP push copy of a file onto itself fails with 400" {
	run -0 copy push "$SRC_HTTP$F" "$SRC_HTTP$F"
	assert_output 400
}

@test "an HTTP push copy of a file onto itself keeps its content" {
	copy push "$SRC_HTTP$F" "$SRC_HTTP$F"
	assert_equal "$(<"$SRC_DATA$F")" 'source content'
}

# A URL with a dot-segment fails with 400 (RFC 4918, section 8.3): libcurl
# removes them, %2e only from 8.13.0 on, so the file such a URL names depends on
# the libcurl version.

@test "an HTTP push copy to another file through a '.' segment fails with 400" {
	run -0 copy push "$SRC_HTTP$F" "$SRC_HTTP/.$F.copy"
	assert_output 400
}

@test "an HTTP pull copy from another file through a '.' segment fails with 400" {
	run -0 copy pull "$SRC_HTTP/.$F" "$SRC_HTTP$F.copy"
	assert_output 400
}

@test "an HTTP push copy of a file onto itself through a '.' segment fails with 400" {
	run -0 copy push "$SRC_HTTP$F" "$SRC_HTTP/.$F"
	assert_output 400
}

@test "an HTTP push copy of a file onto itself through a '.' segment keeps its content" {
	copy push "$SRC_HTTP$F" "$SRC_HTTP/.$F"
	assert_equal "$(<"$SRC_DATA$F")" 'source content'
}

@test "an HTTP push copy of a file onto itself through a '..' segment fails with 400" {
	run -0 copy push "$SRC_HTTP$F" "$SRC_HTTP/x/..$F"
	assert_output 400
}

@test "an HTTP push copy of a file onto itself through a '..' segment keeps its content" {
	copy push "$SRC_HTTP$F" "$SRC_HTTP/x/..$F"
	assert_equal "$(<"$SRC_DATA$F")" 'source content'
}

@test "an HTTP push copy of a file onto itself through a quoted '.' segment fails with 400" {
	run -0 copy push "$SRC_HTTP$F" "$SRC_HTTP/%2e$F"
	assert_output 400
}

@test "an HTTP push copy of a file onto itself through a quoted '.' segment keeps its content" {
	copy push "$SRC_HTTP$F" "$SRC_HTTP/%2e$F"
	assert_equal "$(<"$SRC_DATA$F")" 'source content'
}

@test "an HTTP pull copy of a file onto itself through a '.' segment fails with 400" {
	run -0 copy pull "$SRC_HTTP/.$F" "$SRC_HTTP$F"
	assert_output 400
}

@test "an HTTP pull copy of a file onto itself through a '.' segment keeps its content" {
	copy pull "$SRC_HTTP/.$F" "$SRC_HTTP$F"
	assert_equal "$(<"$SRC_DATA$F")" 'source content'
}

@test "an HTTP pull copy of a file onto itself through a '..' segment fails with 400" {
	run -0 copy pull "$SRC_HTTP/x/..$F" "$SRC_HTTP$F"
	assert_output 400
}

@test "an HTTP pull copy of a file onto itself through a '..' segment keeps its content" {
	copy pull "$SRC_HTTP/x/..$F" "$SRC_HTTP$F"
	assert_equal "$(<"$SRC_DATA$F")" 'source content'
}

@test "an HTTP pull copy of a file onto itself through a quoted '.' segment fails with 400" {
	run -0 copy pull "$SRC_HTTP/%2e$F" "$SRC_HTTP$F"
	assert_output 400
}

@test "an HTTP pull copy of a file onto itself through a quoted '.' segment keeps its content" {
	copy pull "$SRC_HTTP/%2e$F" "$SRC_HTTP$F"
	assert_equal "$(<"$SRC_DATA$F")" 'source content'
}

# XRootD reads what follows a decoded '?' of a path as opaque information

@test "an HTTP pull copy of a file onto itself through a quoted '?' in the source fails with 400" {
	run -0 copy pull "$SRC_HTTP$F%3Fx" "$SRC_HTTP$F"
	assert_output 400
}

@test "an HTTP pull copy of a file onto itself through a quoted '?' in the source keeps its content" {
	copy pull "$SRC_HTTP$F%3Fx" "$SRC_HTTP$F"
	assert_equal "$(<"$SRC_DATA$F")" 'source content'
}

@test "an HTTP push copy of a file onto itself through a quoted '?' in the destination fails with 400" {
	run -0 copy push "$SRC_HTTP$F" "$SRC_HTTP$F%3Fx"
	assert_output 400
}

@test "an HTTP push copy of a file onto itself through a quoted '?' in the destination keeps its content" {
	copy push "$SRC_HTTP$F" "$SRC_HTTP$F%3Fx"
	assert_equal "$(<"$SRC_DATA$F")" 'source content'
}

@test "an HTTP pull copy from a server of the shared filesystem to the same path fails with 400" {
	run -0 copy pull "$SRC_HTTP$F" "$DFS_HTTP$F"
	assert_output 400
}

@test "an HTTP pull copy from a server of the shared filesystem to the same path keeps the content" {
	copy pull "$SRC_HTTP$F" "$DFS_HTTP$F"
	assert_equal "$(<"$SRC_DATA$F")" 'source content'
}

@test "an HTTP push copy to a server of the shared filesystem to the same path fails with 400" {
	run -0 copy push "$DFS_HTTP$F" "$SRC_HTTP$F"
	assert_output 400
}

@test "an HTTP push copy to a server of the shared filesystem to the same path keeps the content" {
	copy push "$DFS_HTTP$F" "$SRC_HTTP$F"
	assert_equal "$(<"$SRC_DATA$F")" 'source content'
}

@test "an HTTP pull copy from a server of the shared filesystem to another path returns 202" {
	run -0 copy pull "$SRC_HTTP$F" "$DFS_HTTP$F.copy"
	assert_output 202
}

@test "an HTTP pull copy from a server of the shared filesystem to another path writes the content" {
	copy pull "$SRC_HTTP$F" "$DFS_HTTP$F.copy"
	assert_equal "$(<"$SRC_DATA$F.copy")" 'source content'
}
