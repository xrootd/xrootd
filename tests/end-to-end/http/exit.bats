#!/usr/bin/env bash

# The exit of the child of a fork, through the helper xrdcl-api and the
# XrdClHttp plugin. The threads of the plugin run only in the parent. Each
# test has its own server.

load ../setup/server.bash

export XRD_PLUGINCONFDIR="$SETUP_DIR/client-plugins"

# BATS stops a test and its processes after this time, thus a client which
# hangs fails its test
# shellcheck disable=SC2034 # BATS reads it
BATS_TEST_TIMEOUT=60

setup_file() {
    require_plugin libXrdHttp
    require_plugin libXrdClHttp
}

setup() {
    start_server http.cfg
    FILE="/t${BATS_TEST_NUMBER}.dat"
}

teardown() {
    stop_servers
}

# Succeed when XrdClHttp ended the upload: the content of the file does not
# tell it, as the server keeps the data of a PUT which did not end
assert_upload_complete() {
    run grep -E 'PUT operation at offset [0-9]+ failed|Curl worker shut down' "$XRD_LOGFILE"
    assert_output ''
}

@test "the exit of the child of a fork keeps the HTTP files of its parent open" {
    require_client_fork
    # The threads of the plug-in run only in the parent. Thus, the child must
    # not wait for them at its exit, nor close the upload of its parent.
    SECONDS=0
    run -0 xrdcl-api unclosed "$SERVER_HTTP/$FILE" fork
    (( SECONDS < 10 ))
    run -0 cat "$SERVER_DATA$FILE"
    assert_output 'datadata'
    assert_upload_complete
}
