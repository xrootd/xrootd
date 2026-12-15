#!/usr/bin/env bash

# what the client log is allowed to say about a header, one message per fault

load ../../setup/server.bash

export XRD_PLUGINCONFDIR="$SETUP_DIR/client-plugins"

# No server runs on NO_SERVER_PORT, thus a request which the client sends
# fails to connect.
HOST=http://localhost:$NO_SERVER_PORT

setup() {
	# workdir as test tmp dir (all files are removed after execution)
	cd $BATS_TEST_TMPDIR
}

#
# a header name reaches the log, a header value never does
#

# A reserved header is refused before any request is built, so neither its name
# nor its value can reach the log.
@test "a rejected credential should not be written to the client log" {
	XRD_LOGLEVEL=Dump XRD_LOGFILE=client.log \
		run ! xrdcp -H 'Proxy-Authorization: Basic SUPERSECRETTOKEN' $HOST//examplefile -
	run -0 cat client.log
	assert_output --partial 'Requested header Proxy-Authorization must not be set by the client'
	refute_output --partial 'SUPERSECRETTOKEN'
}

# An accepted credential is put in the request, and its value stays out of the
# log even at the highest level.
@test "an accepted credential should not be written to the client log" {
	XRD_LOGLEVEL=Dump XRD_LOGFILE=client.log \
		run xrdcp -H 'Authorization: Bearer SUPERSECRETTOKEN' $HOST//examplefile -
	run -0 cat client.log
	assert_output --partial 'Authorization'
	refute_output --partial 'SUPERSECRETTOKEN'
}

# The name is reported so that a transfer can be told apart from one that sent
# no header at all.
@test "a header name should be written to the client log" {
	XRD_LOGLEVEL=Dump XRD_LOGFILE=client.log \
		run xrdcp -H 'X-Test-Header: e2e-value' $HOST//examplefile -
	run -0 grep -F -- 'X-Test-Header' client.log
}

# The name of a refused header reaches the log, but its value never does.
@test "a refused header should not write its value to the client log" {
	XRD_LOGLEVEL=Error XRD_LOGFILE=client.log \
		run ! xrdcp -H 'Host: evil.example.com' $HOST//examplefile -
	run -0 cat client.log
	assert_output --partial 'Requested header Host must not be set by the client'
	refute_output --partial 'evil.example.com'
}

# The token and the headers can also come from the shell, from client.conf and
# from the plug-in file. The client log has the name of the setting, but not
# its value, also when a later source replaces the value.

@test "a token of the shell should not be written to the client log" {
	BEARER_TOKEN=SUPERSECRETTOKEN XRD_LOGLEVEL=Dump XRD_LOGFILE=client.log \
		run xrdcp $HOST//examplefile -
	run -0 cat client.log
	assert_output --partial 'BEARER_TOKEN=REDACTED'
	refute_output --partial 'SUPERSECRETTOKEN'
}

@test "headers of the shell should not be written to the client log" {
	XRD_HTTPHEADERS='Authorization: Bearer SUPERSECRETTOKEN' \
		XRD_LOGLEVEL=Dump XRD_LOGFILE=client.log \
		run xrdcp $HOST//examplefile -
	run -0 cat client.log
	assert_output --partial 'XRD_HTTPHEADERS'
	refute_output --partial 'SUPERSECRETTOKEN'
}

# --header replaces the headers of client.conf
@test "a token of client.conf should not be written to the client log" {
	printf 'BearerToken = SUPERSECRETTOKEN\nHttpHeaders = X-A: SUPERSECRETHEADER\n' > client.conf
	XRD_CLCONFFILE="$PWD/client.conf" XRD_LOGLEVEL=Dump XRD_LOGFILE=client.log \
		run xrdcp -H 'Authorization: Bearer SUPERSECRETOPTION' $HOST//examplefile -
	run -0 cat client.log
	assert_output --partial 'BearerToken'
	refute_output --partial 'SUPERSECRETTOKEN'
	refute_output --partial 'SUPERSECRETHEADER'
	refute_output --partial 'SUPERSECRETOPTION'
}

# The token of the plug-in file replaces the token of client.conf
@test "a token of the plug-in file should not be written to the client log" {
	mkdir plugins
	cp "$SETUP_DIR/client-plugins/http.conf" plugins/
	echo 'BearerToken = SUPERSECRETTOKEN' >> plugins/http.conf
	echo 'BearerToken = SUPERSECRETCONF' > client.conf
	XRD_PLUGINCONFDIR="$PWD/plugins" XRD_CLCONFFILE="$PWD/client.conf" \
		XRD_LOGLEVEL=Dump XRD_LOGFILE=client.log \
		run xrdcp $HOST//examplefile -
	run -0 cat client.log
	assert_output --partial 'bearertoken'
	refute_output --partial 'SUPERSECRETTOKEN'
	refute_output --partial 'SUPERSECRETCONF'
}

#
# the message the client log holds for each fault
#

@test "a header without a separator should say the colon is missing" {
	XRD_LOGLEVEL=Error XRD_LOGFILE=client.log \
		run ! xrdcp -H 'nocolon' $HOST//examplefile -
	run -0 grep -F -- 'Requested header nocolon holds no colon' client.log
}

@test "a header without a name should say the name is missing" {
	XRD_LOGLEVEL=Error XRD_LOGFILE=client.log \
		run ! xrdcp -H ': novalue' $HOST//examplefile -
	run -0 grep -F -- 'Requested header holds no name before its colon' client.log
}

@test "a header with a space in the name should say the name is not a token" {
	XRD_LOGLEVEL=Error XRD_LOGFILE=client.log \
		run ! xrdcp -H 'X Test: value' $HOST//examplefile -
	run -0 grep -F -- 'Requested header X Test holds a name that is not an HTTP token' client.log
}

@test "a header with a parenthesis in the name should say the name is not a token" {
	XRD_LOGLEVEL=Error XRD_LOGFILE=client.log \
		run ! xrdcp -H 'X(Test): value' $HOST//examplefile -
	run -0 grep -F -- 'Requested header X(Test) holds a name that is not an HTTP token' client.log
}

@test "a reserved header should say the client must not set it" {
	XRD_LOGLEVEL=Error XRD_LOGFILE=client.log \
		run ! xrdcp -H 'Host: evil.example.com' $HOST//examplefile -
	run -0 grep -F -- 'Requested header Host must not be set by the client' client.log
}

@test "a header without a value should say the value is missing" {
	XRD_LOGLEVEL=Error XRD_LOGFILE=client.log \
		run ! xrdcp -H 'X-Test-Header:' $HOST//examplefile -
	run -0 grep -F -- 'Requested header X-Test-Header holds no value' client.log
}

@test "a header with a carriage return should say the value holds one" {
	XRD_LOGLEVEL=Error XRD_LOGFILE=client.log \
		run ! xrdcp -H $'X-Test-Header: a\rEvil: b' $HOST//examplefile -
	run -0 grep -F -- 'Requested header X-Test-Header holds a carriage return in its value' client.log
}

# Every header is examined, so a command line with several mistakes reports each
# of them instead of only the first.
@test "two unusable headers should report the first one" {
	XRD_LOGLEVEL=Error XRD_LOGFILE=client.log \
		run ! xrdcp -H 'nocolon' -H 'X-Test-Header:' $HOST//examplefile -
	run -0 grep -F -- 'Requested header nocolon holds no colon' client.log
}

@test "two unusable headers should report the second one" {
	XRD_LOGLEVEL=Error XRD_LOGFILE=client.log \
		run ! xrdcp -H 'nocolon' -H 'X-Test-Header:' $HOST//examplefile -
	run -0 grep -F -- 'Requested header X-Test-Header holds no value' client.log
}
