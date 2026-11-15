#!/usr/bin/env bash

# The unix security protocol, which is the only protocol of the default
# server. The client sends the names of its user and group, and the server
# asks for no proof. Each test starts its own server, as a fault of a
# request can stop it.

load ../setup/server.bash

setup_file() {
    require_commands python3
}

setup() {
    start_server
}

teardown() {
    stop_servers
}

# The login request of the raw client has no body. Before the check of the
# argument, the server then read the credentials through a null pointer.
@test "an authentication request without credentials gets kXR_ArgMissing" {
    run -0 python3 "$SETUP_DIR/raw-client.py" localhost "$SERVER_PORT" auth-empty unix
    assert_output --partial 'error 3001'
}

@test "the server stays up after an authentication request without credentials" {
    python3 "$SETUP_DIR/raw-client.py" localhost "$SERVER_PORT" auth-empty unix
    run -0 xrdfs "$SERVER_URL" query config version
}

# The server checked the authentication only after the requests with a file
# handle. A checkpoint request without data then read the request that it
# carries through a null pointer.
@test "a checkpoint request before authentication gets kXR_InvalidRequest" {
    run -0 python3 "$SETUP_DIR/raw-client.py" localhost "$SERVER_PORT" chkpoint-xeq
    assert_output --partial 'error 3006'
}

@test "the server stays up after a checkpoint request before authentication" {
    python3 "$SETUP_DIR/raw-client.py" localhost "$SERVER_PORT" chkpoint-xeq
    run -0 xrdfs "$SERVER_URL" query config version
}

# The other requests with a file handle, except the reads and the writes, also
# come after the check of the authentication
@test "a clone request before authentication gets kXR_InvalidRequest" {
    run -0 python3 "$SETUP_DIR/raw-client.py" localhost "$SERVER_PORT" before-auth clone
    assert_output --partial 'error 3006'
}

@test "a close request before authentication gets kXR_InvalidRequest" {
    run -0 python3 "$SETUP_DIR/raw-client.py" localhost "$SERVER_PORT" before-auth close
    assert_output --partial 'error 3006'
}

@test "a query of a file handle before authentication gets kXR_InvalidRequest" {
    run -0 python3 "$SETUP_DIR/raw-client.py" localhost "$SERVER_PORT" before-auth query
    assert_output --partial 'error 3006'
}

@test "a stat of a file handle before authentication gets kXR_InvalidRequest" {
    run -0 python3 "$SETUP_DIR/raw-client.py" localhost "$SERVER_PORT" before-auth stat
    assert_output --partial 'error 3006'
}

@test "a sync request before authentication gets kXR_InvalidRequest" {
    run -0 python3 "$SETUP_DIR/raw-client.py" localhost "$SERVER_PORT" before-auth sync
    assert_output --partial 'error 3006'
}

@test "a truncate of a file handle before authentication gets kXR_InvalidRequest" {
    run -0 python3 "$SETUP_DIR/raw-client.py" localhost "$SERVER_PORT" before-auth truncate
    assert_output --partial 'error 3006'
}

# The reads and the writes come before the check of the authentication, for
# speed. A client which did not authenticate has no open file.
@test "a read before authentication gets kXR_FileNotOpen" {
    run -0 python3 "$SETUP_DIR/raw-client.py" localhost "$SERVER_PORT" before-auth read
    assert_output --partial 'error 3004'
}
