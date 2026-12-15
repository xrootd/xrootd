#!/usr/bin/env bash

# The settings HttpHeaders, BearerToken and BearerTokenFile in the file of
# XrdClHttp in the plug-in directory reach the server. For HttpHeaders, the
# shell and the --header option of xrdcp take the place of the file. The
# server log has the name of the Authorization header, but not the token.

load ../../setup/server.bash

setup_file() {
	require_plugin libXrdHttp
}

setup() {
	start_server http.cfg trace-http.cfg
	echo 'example file!' > "$SERVER_DATA/examplefile"

	cd "$BATS_TEST_TMPDIR"
	HOST=$SERVER_HTTP
	unset BEARER_TOKEN BEARER_TOKEN_FILE XRD_HTTPHEADERS XrdSecPROTOCOL

	mkdir plugins
	cp "$SETUP_DIR/client-plugins/http.conf" plugins/
	export XRD_PLUGINCONFDIR="$PWD/plugins"
}

teardown() {
	stop_servers
}

@test "HttpHeaders in the plug-in file should be sent" {
	echo 'HttpHeaders = X-Test-Header: file-value' >> plugins/http.conf
	run -0 xrdcp $HOST//examplefile -
	assert_output 'example file!'
	run -0 grep -F -- 'got hdr line: X-Test-Header: file-value' <(server_log server)
}

@test "XRD_HTTPHEADERS should take the place of HttpHeaders in the plug-in file" {
	echo 'HttpHeaders = X-Test-Header: file-value' >> plugins/http.conf
	XRD_HTTPHEADERS='X-Test-Header: env-value' run -0 xrdcp $HOST//examplefile -
	run -0 server_log server
	assert_output --partial 'got hdr line: X-Test-Header: env-value'
	refute_output --partial 'got hdr line: X-Test-Header: file-value'
}

@test "--header should take the place of HttpHeaders in the plug-in file" {
	echo 'HttpHeaders = X-Test-Header: file-value' >> plugins/http.conf
	run -0 xrdcp -H 'X-Test-Header: option-value' $HOST//examplefile -
	run -0 server_log server
	assert_output --partial 'got hdr line: X-Test-Header: option-value'
	refute_output --partial 'got hdr line: X-Test-Header: file-value'
}

@test "a download without a token should not send an Authorization header" {
	run -0 xrdcp $HOST//examplefile -
	run -0 server_log server
	refute_output --partial 'got hdr line: Authorization:'
}

@test "BearerToken in the plug-in file should be sent" {
	echo 'BearerToken = file-token' >> plugins/http.conf
	run -0 xrdcp $HOST//examplefile -
	run -0 grep -F -- 'got hdr line: Authorization:' <(server_log server)
}

@test "BearerTokenFile in the plug-in file should be sent" {
	echo 'file-token' > token
	echo "BearerTokenFile = $PWD/token" >> plugins/http.conf
	run -0 xrdcp $HOST//examplefile -
	run -0 grep -F -- 'got hdr line: Authorization:' <(server_log server)
}
