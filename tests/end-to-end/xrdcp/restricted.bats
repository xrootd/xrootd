#!/usr/bin/env bash

# The restricted mode of the client (XRD_RESTRICTEDMODE=1), which a server
# sets for xrdcp in a third-party copy. The fault injection of libXrdOssTests
# redirects an open of /cluster_redirfile2 to the URL in
# XRDOSSTESTS_REDIRECT_URL. Each test starts its own server.

load ../setup/server.bash

setup() {
    echo 'local secret' > "$BATS_TEST_TMPDIR/secret.txt"
}

teardown() {
    stop_servers
}

# Write a metalink $1 with the one replica $2
metalink_to() {
    {
        echo '<?xml version="1.0" encoding="UTF-8"?>'
        echo '<metalink xmlns="urn:ietf:params:xml:ns:metalink">'
        echo '  <file name="data.txt">'
        echo "    <url priority=\"1\">$2</url>"
        echo '  </file>'
        echo '</metalink>'
    } > "$1"
}

# Start a server which redirects an open of /cluster_redirfile2 to the URL $1
redirect_to() {
    export XRDOSSTESTS_REDIRECT_URL="$1"
    start_server faults.cfg
    echo 'remote content' > "$SERVER_DATA/cluster_redirfile2"
}

@test "a redirect to a local file copies the local file without the restricted mode" {
    redirect_to "file://localhost$BATS_TEST_TMPDIR/secret.txt"
    run -0 xrdcp "$SERVER_URL//cluster_redirfile2" "$BATS_TEST_TMPDIR/copy"
    run -0 cmp "$BATS_TEST_TMPDIR/secret.txt" "$BATS_TEST_TMPDIR/copy"
}

@test "the restricted mode refuses a redirect to a local file" {
    redirect_to "file://localhost$BATS_TEST_TMPDIR/secret.txt"
    XRD_RESTRICTEDMODE=1 XRD_RESTRICTEDALLOWLOCAL=1 \
        run ! xrdcp "$SERVER_URL//cluster_redirfile2" "$BATS_TEST_TMPDIR/copy"
    assert [ ! -e "$BATS_TEST_TMPDIR/copy" ]
    run -0 grep -F 'Restricted mode: refused redirection to file://' "$XRD_LOGFILE"
}

@test "the restricted mode refuses a redirect to a file URL with a remote host" {
    redirect_to "file://remotehost$BATS_TEST_TMPDIR/secret.txt"
    XRD_RESTRICTEDMODE=1 XRD_RESTRICTEDALLOWLOCAL=1 \
        run ! xrdcp "$SERVER_URL//cluster_redirfile2" "$BATS_TEST_TMPDIR/copy"
    assert [ ! -e "$BATS_TEST_TMPDIR/copy" ]
    run -0 grep -F 'Restricted mode: refused redirection to file://' "$XRD_LOGFILE"
}

@test "the restricted mode refuses a redirect to root://localfile" {
    redirect_to "root://localfile/$BATS_TEST_TMPDIR/secret.txt"
    XRD_RESTRICTEDMODE=1 XRD_RESTRICTEDALLOWLOCAL=1 XRD_LOCALMETALINKFILE=1 \
        run ! xrdcp "$SERVER_URL//cluster_redirfile2" "$BATS_TEST_TMPDIR/copy"
    assert [ ! -e "$BATS_TEST_TMPDIR/copy" ]
    run -0 grep -F 'Restricted mode: refused redirection to root://localfile' "$XRD_LOGFILE"
}

@test "the restricted mode follows a redirect to another xroot server" {
    start_server target
    echo 'target content' > "$TARGET_DATA/target.txt"
    redirect_to "$TARGET_URL//target.txt"
    XRD_RESTRICTEDMODE=1 XRD_RESTRICTEDALLOWLOCAL=1 \
        run -0 xrdcp "$SERVER_URL//cluster_redirfile2" "$BATS_TEST_TMPDIR/copy"
    run -0 cmp "$TARGET_DATA/target.txt" "$BATS_TEST_TMPDIR/copy"
}

@test "the restricted mode refuses a server on a local address" {
    start_server
    echo 'content' > "$SERVER_DATA/file.txt"
    XRD_RESTRICTEDMODE=1 run ! xrdcp "$SERVER_URL//file.txt" "$BATS_TEST_TMPDIR/copy"
    assert_output --partial 'local address refused in restricted mode'
    assert [ ! -e "$BATS_TEST_TMPDIR/copy" ]
}

@test "the restricted mode refuses the unspecified address" {
    start_server
    echo 'content' > "$SERVER_DATA/file.txt"
    XRD_RESTRICTEDMODE=1 run ! xrdcp "root://0.0.0.0:$SERVER_PORT//file.txt" "$BATS_TEST_TMPDIR/copy"
    assert_output --partial 'local address refused in restricted mode'
}

@test "the restricted mode connects to a local address when the environment allows it" {
    start_server
    echo 'content' > "$SERVER_DATA/file.txt"
    XRD_RESTRICTEDMODE=1 XRD_RESTRICTEDALLOWLOCAL=1 \
        run -0 xrdcp "$SERVER_URL//file.txt" "$BATS_TEST_TMPDIR/copy"
    run -0 cmp "$SERVER_DATA/file.txt" "$BATS_TEST_TMPDIR/copy"
}

@test "--server refuses a redirect to a local file without XRD_RESTRICTEDMODE" {
    redirect_to "file://localhost$BATS_TEST_TMPDIR/secret.txt"
    XRD_RESTRICTEDALLOWLOCAL=1 \
        run ! xrdcp --server "$SERVER_URL//cluster_redirfile2" "$BATS_TEST_TMPDIR/copy"
    assert [ ! -e "$BATS_TEST_TMPDIR/copy" ]
    run -0 grep -F 'Restricted mode: refused redirection to file://' "$XRD_LOGFILE"
}

@test "the restricted mode loads no checksum plug-in" {
    XRD_RESTRICTEDMODE=1 run ! xrdcp -C nosuchcks "$BATS_TEST_TMPDIR/secret.txt" "$BATS_TEST_TMPDIR/copy"
    assert_output --partial "Invalid checksum type, 'nosuchcks'"
    refute_output --partial 'libXrdCksCalcnosuchcks'
}

@test "--server loads no checksum plug-in, also after the checksum option" {
    run ! xrdcp -C nosuchcks --server "$BATS_TEST_TMPDIR/secret.txt" "$BATS_TEST_TMPDIR/copy"
    assert_output --partial "Invalid checksum type, 'nosuchcks'"
    refute_output --partial 'libXrdCksCalcnosuchcks'
}

@test "the restricted mode uses the built-in checksums" {
    XRD_RESTRICTEDMODE=1 run -0 xrdcp -C adler32:print "$BATS_TEST_TMPDIR/secret.txt" "$BATS_TEST_TMPDIR/copy"
    assert_output --partial 'adler32: '
}

@test "the restricted mode loads no monitoring library" {
    XRD_RESTRICTEDMODE=1 XRD_CLIENTMONITOR=libXrdNoSuchMonitor.so \
        run -0 xrdcp "$BATS_TEST_TMPDIR/secret.txt" "$BATS_TEST_TMPDIR/copy"
    run -0 grep -F 'Restricted mode: no monitoring' "$XRD_LOGFILE"
    run ! grep -F 'Initializing monitoring' "$XRD_LOGFILE"
}

@test "the restricted mode loads no client plug-ins" {
    XRD_RESTRICTEDMODE=1 XRD_PLUGIN=libXrdNoSuchPlugin.so \
        run -0 xrdcp "$BATS_TEST_TMPDIR/secret.txt" "$BATS_TEST_TMPDIR/copy"
    run -0 grep -F 'Restricted mode: no plug-ins are loaded' "$XRD_LOGFILE"
    run ! grep -F 'Loading default plug-in' "$XRD_LOGFILE"
}

@test "the restricted mode follows a metalink to a remote replica" {
    start_server
    echo 'replica content' > "$SERVER_DATA/data.txt"
    metalink_to "$SERVER_DATA/list.meta4" "$SERVER_URL//data.txt"
    XRD_RESTRICTEDMODE=1 XRD_RESTRICTEDALLOWLOCAL=1 \
        run -0 xrdcp "$SERVER_URL//list.meta4" "$BATS_TEST_TMPDIR/copy"
    run -0 cmp "$SERVER_DATA/data.txt" "$BATS_TEST_TMPDIR/copy"
}

@test "a metalink with a local file as replica copies the local file without the restricted mode" {
    start_server
    metalink_to "$SERVER_DATA/list.meta4" "file://localhost$BATS_TEST_TMPDIR/secret.txt"
    run -0 xrdcp "$SERVER_URL//list.meta4" "$BATS_TEST_TMPDIR/copy"
    run -0 cmp "$BATS_TEST_TMPDIR/secret.txt" "$BATS_TEST_TMPDIR/copy"
}

@test "the restricted mode refuses a local file as replica of a metalink" {
    start_server
    metalink_to "$SERVER_DATA/list.meta4" "file://localhost$BATS_TEST_TMPDIR/secret.txt"
    XRD_RESTRICTEDMODE=1 XRD_RESTRICTEDALLOWLOCAL=1 \
        run ! xrdcp "$SERVER_URL//list.meta4" "$BATS_TEST_TMPDIR/copy"
    assert [ ! -e "$BATS_TEST_TMPDIR/copy" ]
    run -0 grep -F 'Restricted mode: refused redirection to file://' "$XRD_LOGFILE"
}
