#!/usr/bin/env bash

load ../setup/server.bash

export X509_CERT_FILE="$CREDENTIALS/ca.pem"
export X509_USER_PROXY=/dev/null/x509
export XRD_PLUGINCONFDIR="$SETUP_DIR/client-plugins"
export XRD_HTTPCERTFILE="$CREDENTIALS/ca.pem"

setup() {
    require_commands python3
    cd "$BATS_TEST_TMPDIR"
    python3 "$BATS_TEST_DIRNAME/token-issuer.py" --port-file port \
        --cert "$CREDENTIALS/host.pem" --key "$CREDENTIALS/host.key" \
        --trace-file trace > issuer.log 2>&1 3>&- &
    issuer_pid=$!
    for (( i = 0; i < ${SETUP_START_TIMEOUT:-30} * 20; i++ )); do
        if [[ -s port ]]; then
            issuer="https://localhost:$(<port)"
            return
        fi
        kill -0 "$issuer_pid" 2>/dev/null || break
        sleep 0.05
    done
    cat issuer.log >&2
    return 1
}

teardown() {
    if [[ -n "${issuer_pid:-}" ]]; then
        stop_pid "$issuer_pid"
        wait "$issuer_pid" 2>/dev/null || true
    fi
}

@test "token discovery uses client credentials without scope for SciTokens" {
    run -0 xrdfs token --issuer "$issuer/sci-success" "$issuer/storage/sci-object"
    assert_output sci-token
    run -0 grep -c '"method":"POST"' trace
    assert_output 1
    run -0 grep -F '"body":"grant_type=client_credentials"' trace
}

@test "token discovery normalizes DAVS and retries with a macaroon scope" {
    run -0 xrdfs token --issuer "davs://${issuer#https://}/oauth-success" \
        --validity 2 "$issuer/storage/oauth-object?opaque=ignored"
    assert_output oauth-token
    run -0 grep -c '"method":"POST"' trace
    assert_output 2
    run -0 grep -F 'expire_in=120&scopes=LIST%3A%2Fstorage%2Foauth-object%20DOWNLOAD%3A%2Fstorage%2Foauth-object"' trace
}

@test "token discovery falls back to OpenID metadata" {
    run -0 xrdfs token --issuer "$issuer/openid-success" "$issuer/storage/openid-object"
    assert_output openid-token
    run -0 grep -F '/openid-success/.well-known/openid-configuration' trace
}

@test "unavailable discovery falls back to the original storage URL" {
    run -0 xrdfs token --issuer "$issuer/direct-fallback" "$issuer/storage/direct-object?opaque=ignored"
    assert_output direct-token
    run -0 grep -F '/storage/direct-object?opaque=ignored' trace
}

@test "an issuer rejection never falls back to storage" {
    run ! xrdfs token --issuer "$issuer/oauth-failure" "$issuer/storage/must-not-be-called"
    run -0 grep -c '"method":"POST"' trace
    assert_output 2
    run -1 grep -F '/storage/must-not-be-called' trace
}

@test "all discovery attempts share one deadline" {
    # Two sequential two-second responses exceed the three-second deadline.
    run ! env XRD_REQUESTTIMEOUT=3 xrdfs token --issuer "$issuer/slow-deadline" "$issuer/storage/deadline-object"
    run -0 grep -c '/.well-known/oauth-authorization-server/slow-deadline' trace
    assert_output 2
    run -1 grep -F '/storage/deadline-object' trace
}
