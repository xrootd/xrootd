#!/usr/bin/env bash

load ../setup/server.bash

teardown() {
    stop_servers
}

@test "Tape REST and legacy HTTP share the native prepare server" {
    local rundir="$BATS_TEST_TMPDIR/prepare-test" admin
    mkdir -p "$rundir"
    admin=$(_setup_admin_dir "$rundir")

    PYTHONDONTWRITEBYTECODE=1 PYTHONPATH="$TAPE_PREPARE_FIXTURES" \
        "$TAPE_PREPARE_PYTHON" "$BATS_TEST_DIRNAME/tape-prepare.py" \
        "$BINARY_DIR" "$TAPE_PREPARE_AUTH" "$TAPE_PREPARE_HANDLER" \
        "$TAPE_PREPARE_GATE" "$rundir" "$admin"
}
