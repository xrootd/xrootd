#!/usr/bin/env bash

# The purge of a cache with XrdOssStats on its storage. The purge finds the
# files with a traversal of the storage, which opens each subdirectory relative
# to the directory above it. The cache reads 8 files of 1 MiB in a
# subdirectory, then the tests wait for the purge (ossstats.cfg). The tests
# share this state.

load cache.bash

# cached_bytes: the bytes of all data files in the subdirectory of the cache
cached_bytes() {
    cat "$CACHE_DATA"/sub/purge-*.dat 2>/dev/null | wc -c
}

_purged() {
    (( $(cached_bytes) <= 4 * 1024 * 1024 ))
}

setup_file() {
    require_plugin libXrdOssStats
    start_cache ossstats.cfg
    local i
    for i in {1..8}; do
        make_origin_file "sub/purge-$i.dat" 8
    done
    for i in {1..8}; do
        xrdcp -f "$CACHE_URL//sub/purge-$i.dat" /dev/null
    done
    cached_bytes > "$BATS_FILE_TMPDIR/cached_before"
    # the tests check the result of the purge, also after a timeout
    wait_for 200 _purged || true
}

teardown_file() {
    stop_servers
}

setup() {
    cd "$BATS_TEST_TMPDIR"
}

@test "with XrdOssStats on the storage, the cache keeps more than 4 MiB of a subdirectory before the purge" {
    run -0 cat "$BATS_FILE_TMPDIR/cached_before"
    (( output > 4 * 1024 * 1024 )) || fail "before the purge, the subdirectory has only $output bytes"
}

@test "with XrdOssStats on the storage, the purge brings the files of a subdirectory below 4 MiB" {
    run -0 cached_bytes
    (( output <= 4 * 1024 * 1024 )) || fail "after the purge, the subdirectory still has $output bytes"
}
