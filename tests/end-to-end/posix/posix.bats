#!/usr/bin/env bash

# The preload library of XrdPosix, which makes POSIX calls of a program work
# with root:// URLs, through the helpers xrdposix-cat, xrdposix-lstat,
# xrdposix-mkdir, xrdposix-open, xrdposix-statx, xrdposix-unlink and
# xrdposix-writev. Each test has its own server.

load ../setup/server.bash

# BATS stops a test and its processes after this time, thus a helper which
# hangs fails its test
# shellcheck disable=SC2034 # BATS reads it
BATS_TEST_TIMEOUT=60

# A library in LD_PRELOAD comes before the libraries of a program, thus its
# functions hide the ones of XrdPosixPreload, which the helpers link. For
# example, libsandbox.so of the Portage sandbox sends open() directly to libc.
# Thus XrdPosixPreload must then come first in LD_PRELOAD too.
if [[ -n "${LD_PRELOAD:-}" ]]; then
    xrdposix-cat() {
        LD_PRELOAD="libXrdPosixPreload.so:$LD_PRELOAD" command xrdposix-cat "$@"
    }
    xrdposix-lstat() {
        LD_PRELOAD="libXrdPosixPreload.so:$LD_PRELOAD" command xrdposix-lstat "$@"
    }
    xrdposix-mkdir() {
        LD_PRELOAD="libXrdPosixPreload.so:$LD_PRELOAD" command xrdposix-mkdir "$@"
    }
    xrdposix-open() {
        LD_PRELOAD="libXrdPosixPreload.so:$LD_PRELOAD" command xrdposix-open "$@"
    }
    xrdposix-statx() {
        LD_PRELOAD="libXrdPosixPreload.so:$LD_PRELOAD" command xrdposix-statx "$@"
    }
    xrdposix-unlink() {
        LD_PRELOAD="libXrdPosixPreload.so:$LD_PRELOAD" command xrdposix-unlink "$@"
    }
    xrdposix-writev() {
        LD_PRELOAD="libXrdPosixPreload.so:$LD_PRELOAD" command xrdposix-writev "$@"
    }
fi

setup_file() {
    # XrdPosix does not support musl libc yet
    ! { cc -dumpmachine 2>/dev/null | grep -q musl; } || skip 'XrdPosix does not support musl'
}

setup() {
    start_server
    echo 'This is a remote text file.' > "$SERVER_DATA/remote.txt"

    cd "$BATS_TEST_TMPDIR"
    echo 'This is a local text file.' > local.txt
    ln -s "$SERVER_URL//remote.txt" local-to-remote.txt
    ln -s "$SERVER_URL//does/not/exist" local-to-stale.txt
}

teardown() {
    stop_servers
}

require_statx() {
    [[ "$(uname)" == Linux ]] || skip 'statx is only on Linux'
}

# The paths longer than 2048 bytes, which the buffers of XrdPosix do not take,
# exceed the PATH_MAX of 1024 bytes of macOS and the BSDs
require_long_paths() {
    [[ "$(uname)" == Linux ]] || skip 'only Linux has paths longer than 2048 bytes'
}

@test "the preload library resolves all its symbols" {
    run env XRDPOSIX_REPORT=1 xrdposix-cat /dev/null
    refute_output --partial 'Unable to resolve'
}

@test "cat of a local file prints it" {
    run -0 xrdposix-cat local.txt
    assert_output 'This is a local text file.'
}

@test "cat of the local path of a file of the server prints it" {
    run -0 xrdposix-cat "$SERVER_DATA/remote.txt"
    assert_output 'This is a remote text file.'
}

@test "cat of a local file which does not exist fails" {
    run ! xrdposix-cat /this/does/not/exist.txt
}

@test "cat of a root URL prints the file" {
    run -0 xrdposix-cat "$SERVER_URL//remote.txt"
    assert_output 'This is a remote text file.'
}

@test "cat of a root URL which does not exist fails" {
    run ! xrdposix-cat "$SERVER_URL//does/not/exist.txt"
}

# A root:// URL is mapped as it is, at any length, as one with a long token
@test "cat of a root URL with a query of 3000 bytes prints the file" {
    run -0 xrdposix-cat "$SERVER_URL//remote.txt?foo=$(printf 'a%.0s' {1..3000})"
    assert_output 'This is a remote text file.'
}

@test "unlink of a root URL with a query of 3000 bytes removes the file of the server" {
    run -0 xrdposix-unlink "$SERVER_URL//remote.txt?foo=$(printf 'a%.0s' {1..3000})"
    [ ! -e "$SERVER_DATA/remote.txt" ]
}

@test "cat of a link to a root URL prints the file" {
    run -0 xrdposix-cat local-to-remote.txt
    assert_output 'This is a remote text file.'
}

@test "cat of a link to a root URL which does not exist fails" {
    run ! xrdposix-cat local-to-stale.txt
}

@test "cat of a path below a virtual mount point prints the file" {
    XROOTD_VMP="localhost:$SERVER_PORT:/xrootd/=/" run -0 xrdposix-cat /xrootd/remote.txt
    assert_output 'This is a remote text file.'
}

@test "statx of a local directory succeeds" {
    require_statx
    run -0 xrdposix-statx .
}

@test "statx of the root URL of the server succeeds" {
    require_statx
    run -0 xrdposix-statx "$SERVER_URL//"
}

@test "statx of a local file succeeds" {
    require_statx
    run -0 xrdposix-statx local.txt
}

@test "statx of a root URL of a file succeeds" {
    require_statx
    run -0 xrdposix-statx "$SERVER_URL//remote.txt"
}

@test "statx of a local file which does not exist fails" {
    require_statx
    run ! xrdposix-statx /this/does/not/exist.txt
}

@test "statx of a root URL which does not exist fails" {
    require_statx
    run ! xrdposix-statx "$SERVER_URL//this/does/not/exist.txt"
}

@test "statx of a path below a virtual mount point succeeds" {
    require_statx
    XROOTD_VMP="localhost:$SERVER_PORT:/xrootd/=/" run -0 xrdposix-statx /xrootd/remote.txt
}

@test "statx of a link to a root URL succeeds" {
    require_statx
    run -0 xrdposix-statx local-to-remote.txt
}

@test "statx of a stale link succeeds, as it does not follow it" {
    require_statx
    run -0 xrdposix-statx local-to-stale.txt
}

@test "statx -L of a stale link fails" {
    require_statx
    run ! xrdposix-statx -L local-to-stale.txt
}

@test "statx -L of a link to a root URL succeeds" {
    require_statx
    run -0 xrdposix-statx -L local-to-remote.txt
}

# Without following links, statx maps the path as it is, which is not cut
@test "statx of a path below a virtual mount point longer than 2048 bytes fails" {
    require_statx
    local long="/xrootd/$(printf 'a/%.0s' {1..1050})remote.txt"
    XROOTD_VMP="localhost:$SERVER_PORT:/xrootd/=/" run ! xrdposix-statx "$long"
}

@test "unlink of a local file removes it" {
    run -0 xrdposix-unlink local.txt
    [ ! -e local.txt ]
}

@test "unlink of a root URL removes the file of the server" {
    run -0 xrdposix-unlink "$SERVER_URL//remote.txt"
    [ ! -e "$SERVER_DATA/remote.txt" ]
}

@test "unlink of a path below a virtual mount point removes the file of the server" {
    XROOTD_VMP="localhost:$SERVER_PORT:/xrootd/=/" run -0 xrdposix-unlink /xrootd/remote.txt
    [ ! -e "$SERVER_DATA/remote.txt" ]
}

# unlink removes a link itself, never its target
@test "unlink of a link to a root URL removes the link and keeps the file of the server" {
    run -0 xrdposix-unlink local-to-remote.txt
    [ ! -L local-to-remote.txt ]
    [ -f "$SERVER_DATA/remote.txt" ]
}

@test "unlink of a stale link removes the link" {
    run -0 xrdposix-unlink local-to-stale.txt
    [ ! -L local-to-stale.txt ]
}

@test "unlink of a link to a path below a virtual mount point removes the link and keeps the file of the server" {
    ln -s /xrootd/remote.txt link
    XROOTD_VMP="localhost:$SERVER_PORT:/xrootd/=/" run -0 xrdposix-unlink link
    [ ! -L link ]
    [ -f "$SERVER_DATA/remote.txt" ]
}

@test "unlink of a link to a virtual mount point removes the link and keeps the directory of the server" {
    mkdir "$SERVER_DATA/dir"
    ln -s /xrootd/dir/ link
    XROOTD_VMP="localhost:$SERVER_PORT:/xrootd/=/" run -0 xrdposix-unlink link
    [ ! -L link ]
    [ -d "$SERVER_DATA/dir" ]
}

@test "unlink of a local link in a local directory below a virtual mount point removes the link" {
    mkdir vmp
    local vmp="$(cd vmp && pwd -P)"
    ln -s "$BATS_TEST_TMPDIR/local.txt" vmp/remote.txt
    XROOTD_VMP="localhost:$SERVER_PORT:$vmp/=/" run -0 xrdposix-unlink "$vmp/remote.txt"
    [ ! -L vmp/remote.txt ]
    [ -f local.txt ]
    [ -f "$SERVER_DATA/remote.txt" ]
}

# The stat calls which do not follow a link take a local link as the link
# itself, as unlink does
@test "lstat, fstatat and statx of a local link in a local directory below a virtual mount point report the link" {
    mkdir vmp
    local vmp="$(cd vmp && pwd -P)"
    ln -s "$BATS_TEST_TMPDIR/local.txt" vmp/remote.txt
    for opt in "" -a; do
        XROOTD_VMP="localhost:$SERVER_PORT:$vmp/=/" run -0 xrdposix-lstat $opt "$vmp/remote.txt"
        assert_output link
    done
    if [[ "$(uname)" == Linux ]]; then
        XROOTD_VMP="localhost:$SERVER_PORT:$vmp/=/" run -0 xrdposix-statx "$vmp/remote.txt"
        assert_output --partial 'symbolic link'
    fi
}

@test "lstat of a file below a virtual mount point reports the file of the server" {
    XROOTD_VMP="localhost:$SERVER_PORT:/xrootd/=/" run -0 xrdposix-lstat /xrootd/remote.txt
    assert_output file
}

# A path which ends with "/", "/." or "/.." names a directory, which unlink
# never removes, also when it is a link
@test "unlink of a link with a trailing slash, /. or /.. fails and keeps the link and its target" {
    mkdir "$SERVER_DATA/dir"
    ln -s /xrootd/dir link
    ln -s /xrootd/remote.txt file-link
    for path in link/ link/. link/.. file-link/ file-link/.; do
        XROOTD_VMP="localhost:$SERVER_PORT:/xrootd/=/" run ! xrdposix-unlink "$path"
    done
    [ -L link ]
    [ -L file-link ]
    [ -d "$SERVER_DATA/dir" ]
    [ -f "$SERVER_DATA/remote.txt" ]
}

@test "unlink of a directory below a virtual mount point fails and keeps it" {
    mkdir "$SERVER_DATA/dir"
    for path in /xrootd/dir/ /xrootd/dir/. /xrootd/dir/..; do
        XROOTD_VMP="localhost:$SERVER_PORT:/xrootd/=/" run ! xrdposix-unlink "$path"
    done
    [ -d "$SERVER_DATA/dir" ]
}

# Below a virtual mount point, the query of a path, from its first '?', is
# no part of its name
@test "unlink of a path below a virtual mount point with a slash at the end of its query removes the file of the server" {
    XROOTD_VMP="localhost:$SERVER_PORT:/xrootd/=/" run -0 xrdposix-unlink "/xrootd/remote.txt?foo=/bar/"
    [ ! -e "$SERVER_DATA/remote.txt" ]
}

@test "unlink of a directory below a virtual mount point with a query fails and keeps it" {
    mkdir "$SERVER_DATA/dir"
    for path in "/xrootd/dir/?foo=bar" "/xrootd/dir/.?foo=bar" "/xrootd/dir/..?foo=bar"; do
        XROOTD_VMP="localhost:$SERVER_PORT:/xrootd/=/" run ! xrdposix-unlink "$path"
    done
    [ -d "$SERVER_DATA/dir" ]
}

# The path names a directory up to its query, thus unlink refuses it, also
# where the whole path names a local file
@test "unlink of a directory below a virtual mount point with a query keeps a local file of that name" {
    mkdir -p vmp/dir "$SERVER_DATA/dir"
    local vmp="$(cd vmp && pwd -P)"
    echo 'This is a local text file.' > 'vmp/dir/?x'
    XROOTD_VMP="localhost:$SERVER_PORT:$vmp/=/" run ! xrdposix-unlink "$vmp/dir/?x"
    assert_output --partial 'Is a directory'
    [ -f 'vmp/dir/?x' ]
    [ -d "$SERVER_DATA/dir" ]
}

# An empty path names no file, also when virtual mount points are set
@test "unlink of an empty path fails and keeps the files of the server" {
    XROOTD_VMP="localhost:$SERVER_PORT:/xrootd/=/" run ! xrdposix-unlink ""
    assert_output --partial 'No such file or directory'
    [ -f "$SERVER_DATA/remote.txt" ]
}

@test "cat of an empty path fails" {
    XROOTD_VMP="localhost:$SERVER_PORT:/xrootd/=/" run ! xrdposix-cat ""
    assert_output --partial 'No such file or directory'
}

# A link target which does not fit the buffers of XrdPosix is not followed
@test "cat of a stale link with a target longer than 2048 bytes fails" {
    require_long_paths
    ln -s "$(printf 'x%.0s' {1..3000})" link ||
        skip 'the file system takes no link target of 3000 bytes'
    run ! xrdposix-cat link
    assert_output --partial 'File name too long'
}

# A path whose resolution does not fit the buffers of XrdPosix is local, and
# not cut: cut at 2048 bytes, "$dir/abcdef" would name the file "$dir/ab"
make_deep_dir() {
    local dir
    dir="$(pwd -P)"
    while (( ${#dir} + 201 <= 2043 )); do
        dir="$dir/$(printf 'd%.0s' {1..200})"
    done
    dir="$dir/$(printf 'e%.0s' $(seq $(( 2044 - ${#dir} ))))"
    [ "${#dir}" -eq 2045 ]
    mkdir -p "$dir"
    echo 'This is another file.' > "$dir/ab"
    echo 'This is the file.' > "$dir/abcdef"
    echo "$dir"
}

@test "cat of a path longer than 2048 bytes prints the file, not another one" {
    require_long_paths
    local dir
    dir="$(make_deep_dir)"
    run -0 xrdposix-cat "$dir/abcdef"
    assert_output 'This is the file.'
}

@test "cat of a relative path in a directory deeper than 2048 bytes prints the file" {
    require_long_paths
    cd "$(make_deep_dir)"
    run -0 xrdposix-cat abcdef
    assert_output 'This is the file.'
}

# open with O_NOFOLLOW, or with O_CREAT and O_EXCL, does not follow a link in
# the final component, whatever its target; -a calls openat instead of open
@test "open with O_EXCL of a stale link to a path below a virtual mount point fails and creates no file of the server" {
    # The open() of libsandbox.so of the Portage sandbox holds its lock, and
    # calls fstatat() of XrdPosixPreload, which follows the link to the server.
    # The resolver of the host name then calls fopen(), which takes the lock.
    [[ "${LD_PRELOAD:-}" != *libsandbox.so* ]] ||
        skip 'the open() of libsandbox.so calls XrdPosix with its lock, which XrdPosix then needs'
    ln -s /xrootd/new.txt link
    for opt in "" -a; do
        XROOTD_VMP="localhost:$SERVER_PORT:/xrootd/=/" run ! xrdposix-open -x $opt link
        assert_output --partial 'File exists'
    done
    [ ! -e "$SERVER_DATA/new.txt" ]
}

@test "open with O_EXCL of a stale local link fails and creates no target" {
    ln -s "$BATS_TEST_TMPDIR/target.txt" link
    for opt in "" -a; do
        run ! xrdposix-open -x $opt link
        assert_output --partial 'File exists'
    done
    [ ! -e target.txt ]
}

@test "open with O_NOFOLLOW of a link to a root URL fails and keeps the file of the server" {
    for opt in "" -a; do
        run ! xrdposix-open -n $opt local-to-remote.txt
    done
    [ "$(cat "$SERVER_DATA/remote.txt")" = 'This is a remote text file.' ]
}

@test "open with O_EXCL of a new path below a virtual mount point creates the file of the server" {
    XROOTD_VMP="localhost:$SERVER_PORT:/xrootd/=/" run -0 xrdposix-open -x /xrootd/new.txt
    [ "$(cat "$SERVER_DATA/new.txt")" = 'Hello, world.' ]
}

# A path below a virtual mount point whose URL does not fit the buffer of
# XrdPosix stays local: its URL is not written past the buffer
@test "cat of a path below a virtual mount point whose URL just does not fit fails" {
    require_long_paths
    local path
    path="/xrootd/$(printf 'a/%.0s' {1..1014})"
    [ "${#path}" -eq 2036 ]
    XROOTD_VMP="localhost:$SERVER_PORT:/xrootd/=/" run -1 xrdposix-cat "$path"
    assert_output --partial 'No such file or directory'
}

# A relative path is never mapped to a virtual mount point as an absolute one:
# "d/xrootd/new.txt" names no file below /xrootd/
@test "open of a relative path whose first component has one character creates the local file" {
    mkdir -p d/xrootd
    XROOTD_VMP="localhost:$SERVER_PORT:/xrootd/=/" run -0 xrdposix-open d/xrootd/new.txt
    [ "$(cat d/xrootd/new.txt)" = 'Hello, world.' ]
    [ ! -e "$SERVER_DATA/new.txt" ]
}

@test "open of a ./ path after chdir into a directory deeper than 2048 bytes creates the local file" {
    require_long_paths
    local dir
    dir="$(make_deep_dir)/deeper"
    mkdir -p "$dir/xrootd"
    XROOTD_VMP="localhost:$SERVER_PORT:/xrootd/=/" run -0 xrdposix-open -C "$dir" ./xrootd/new.txt
    [ "$(cat "$dir/xrootd/new.txt")" = 'Hello, world.' ]
    [ ! -e "$SERVER_DATA/new.txt" ]
}

# open with O_TMPFILE takes a mode, as with O_CREAT
@test "open with O_TMPFILE gives the file its mode" {
    [[ "$(uname)" == Linux ]] || skip 'O_TMPFILE is only on Linux'
    umask 022
    mkdir dir
    for opt in "" -a; do
        run xrdposix-open -t $opt dir
        if (( status == 3 )); then skip 'the file system has no O_TMPFILE'; fi
        assert_success
        assert_output 640
    done
}

# A relative path below a directory descriptor is local: it is never resolved
# below the current directory, where its name may be a link to the server, or
# a file below a virtual mount point
@test "openat with O_EXCL below a directory does not follow a link of the current directory to the server" {
    mkdir out
    ln -s /xrootd/new.txt new.txt
    XROOTD_VMP="localhost:$SERVER_PORT:/xrootd/=/" run -0 xrdposix-open -x -d out new.txt
    [ "$(cat out/new.txt)" = 'Hello, world.' ]
    [ ! -e "$SERVER_DATA/new.txt" ]
}

@test "openat below a directory creates the file there, also in a current directory below a virtual mount point" {
    mkdir vmp out
    local vmp="$(cd vmp && pwd -P)"
    echo 'This is a local text file.' > vmp/a.txt
    echo 'This is a local text file.' > vmp/b.txt
    cd vmp
    XROOTD_VMP="localhost:$SERVER_PORT:$vmp/=/" run -0 xrdposix-open -d ../out a.txt
    XROOTD_VMP="localhost:$SERVER_PORT:$vmp/=/" run -0 xrdposix-open -x -d ../out b.txt
    [ "$(cat ../out/a.txt)" = 'Hello, world.' ]
    [ "$(cat ../out/b.txt)" = 'Hello, world.' ]
    [ ! -e "$SERVER_DATA/a.txt" ]
    [ ! -e "$SERVER_DATA/b.txt" ]
}

# A name which does not exist locally is mapped as it is written, as for open
@test "unlink of a bare name in a local directory below a virtual mount point keeps the file of the server" {
    mkdir vmp
    local vmp="$(cd vmp && pwd -P)"
    cd vmp
    XROOTD_VMP="localhost:$SERVER_PORT:$vmp/=/" run ! xrdposix-unlink remote.txt
    [ -f "$SERVER_DATA/remote.txt" ]
}

# mkdir does not follow a link in the final component, whatever its target
@test "mkdir of a stale link to a path below a virtual mount point fails and creates no directory of the server" {
    ln -s /xrootd/newdir link
    XROOTD_VMP="localhost:$SERVER_PORT:/xrootd/=/" run ! xrdposix-mkdir link
    assert_output --partial 'File exists'
    [ ! -e "$SERVER_DATA/newdir" ]
    [ -L link ]
}

@test "mkdir of a stale link to a root URL fails and creates no directory of the server" {
    ln -s "$SERVER_URL//newdir" link
    run ! xrdposix-mkdir link
    assert_output --partial 'File exists'
    [ ! -e "$SERVER_DATA/newdir" ]
}

@test "mkdir of a new path below a virtual mount point creates the directory of the server" {
    XROOTD_VMP="localhost:$SERVER_PORT:/xrootd/=/" run -0 xrdposix-mkdir /xrootd/newdir
    [ -d "$SERVER_DATA/newdir" ]
}

@test "writev to a root URL writes all segments, also empty ones" {
    run -0 xrdposix-writev "$SERVER_URL//new.txt"
    assert_output 14
    [ "$(cat "$SERVER_DATA/new.txt")" = 'Hello, world.' ]
}

@test "writev to a root URL which is open for reading fails" {
    run -2 xrdposix-writev -r "$SERVER_URL//remote.txt"
    [ "$(cat "$SERVER_DATA/remote.txt")" = 'This is a remote text file.' ]
}
