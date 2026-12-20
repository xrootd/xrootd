#!/usr/bin/env bash

# ZIP archives with sizes or offsets which do not agree with the archive. The
# client must refuse such an archive, and must not read memory outside of its
# copy of the archive. The tests write the bytes of each archive. An archive
# of at most 65577 bytes is small: the client reads it whole into memory.

load ../setup/server.bash

# The member of the archives, and the CRC-32 (cyclic redundancy check) of it
readonly NAME=f
readonly DATA=$'stored content\n'
readonly CRC=0x51bc8439

setup() {
    start_server
    cd "$BATS_TEST_TMPDIR"
}

teardown() {
    stop_servers
}

# Print an unsigned integer as <bytes> bytes in little-endian order.
le() {
    local bytes=$1 value=$2 i escapes=''

    for (( i = 0; i < bytes; i++ )); do
        escapes+=$(printf '\\x%02x' $(( (value >> 8 * i) & 0xff )))
    done
    printf '%b' "$escapes"
}

# The local file header of a stored member: <name> <crc> <size>
lfh() {
    le 4 0x04034b50                     # signature
    le 2 20; le 2 0; le 2 0             # version, flags, method (stored)
    le 2 0; le 2 0                      # time, date
    le 4 "$2"; le 4 "$3"; le 4 "$3"     # CRC-32, compressed, uncompressed size
    le 2 "${#1}"; le 2 0                # length of the name, of the extra field
    printf '%s' "$1"
}

# The central directory record of a stored member:
# <name> <crc> <compressed size> <uncompressed size> <offset of the header>
# [<length of the extra field> [<length of the comment>]]
# The caller writes the extra field and the comment after the record.
cdfh() {
    le 4 0x02014b50                     # signature
    le 2 $(( 3 << 8 | 20 )); le 2 20    # version made by, version needed
    le 2 0; le 2 0                      # flags, method (stored)
    le 2 0; le 2 0x21                   # time, date
    le 4 "$2"; le 4 "$3"; le 4 "$4"     # CRC-32, compressed, uncompressed size
    le 2 "${#1}"; le 2 "${6:-0}"        # length of the name, of the extra field
    le 2 "${7:-0}"                      # length of the comment
    le 2 0; le 2 0; le 4 $(( 0100644 << 16 )) # disk, attributes
    le 4 "$5"                           # offset of the local file header
    printf '%s' "$1"
}

# The end of central directory record: <records> <size of the CD> <offset of the CD>
eocd() {
    le 4 0x06054b50                     # signature
    le 2 0; le 2 0                      # disk, disk of the CD
    le 2 "$1"; le 2 "$1"                # records on this disk, in total
    le 4 "$2"; le 4 "$3"                # size and offset of the CD
    le 2 0                              # length of the comment
}

# The header and the data of the member take 46 bytes, a record of the
# central directory takes 47 bytes without extra field and comment.

@test "--zip extracts the stored member of a small archive" {
    { lfh "$NAME" "$CRC" 15; printf '%s' "$DATA"
      cdfh "$NAME" "$CRC" 15 15 0
      eocd 1 47 46; } > "$SERVER_DATA/good.zip"

    run -0 xrdcp --zip "$NAME" "$SERVER_URL//good.zip" out
    run -0 cat out
    assert_output "${DATA%$'\n'}"
}

@test "--zip refuses a stored member larger than its data" {
    # the central directory gives 65536 bytes for the 15 bytes of data
    { lfh "$NAME" "$CRC" 15; printf '%s' "$DATA"
      cdfh "$NAME" "$CRC" 15 65536 0
      eocd 1 47 46; } > "$SERVER_DATA/larger.zip"

    run ! xrdcp --zip "$NAME" "$SERVER_URL//larger.zip" out
    assert_output --partial 'ZIP Central Directory corrupted'
}

@test "--zip refuses a member whose data overlap the next member" {
    # the first member has 15 bytes, but the central directory gives 60
    { lfh a "$CRC" 15; printf '%s' "$DATA"
      lfh b "$CRC" 15; printf '%s' "$DATA"
      cdfh a "$CRC" 60 60 0
      cdfh b "$CRC" 15 15 46
      eocd 2 94 92; } > "$SERVER_DATA/overlap.zip"

    run ! xrdcp --zip a "$SERVER_URL//overlap.zip" out
    assert_output --partial 'ZIP Central Directory corrupted'
}

@test "ls -Z refuses a central directory whose end is past 4 GiB" {
    # offset 8 and size 0xFFFFFFF8: the sum of the two is 4 GiB
    { printf 'PADDING!'
      cdfh "$NAME" "$CRC" 15 15 0
      eocd 1 0xfffffff8 8; } > "$SERVER_DATA/wrap.zip"

    run ! xrdfs "$SERVER_URL" ls -Z /wrap.zip
    assert_output --partial 'End-of-central-directory record corrupted'
}

@test "--zip extracts a member whose offset is in the ZIP64 extra field" {
    # Python's zipfile writes the offset of a member after the first 2 GiB
    # of an archive in the ZIP64 extra field, and 0xFFFFFFFF in the record.
    { lfh "$NAME" "$CRC" 15; printf '%s' "$DATA"
      cdfh "$NAME" "$CRC" 15 15 0xffffffff 12
      le 2 1; le 2 8; le 8 0            # ZIP64 extra field with the offset
      eocd 1 59 46; } > "$SERVER_DATA/zip64-offset.zip"

    run -0 xrdcp --zip "$NAME" "$SERVER_URL//zip64-offset.zip" out
    run -0 cat out
    assert_output "${DATA%$'\n'}"
}

@test "ls -Z refuses a ZIP64 extra field which is longer than its record" {
    # The extra field takes 4 bytes in the record, but gives 8 bytes of data.
    # The comment after it has the 8 bytes of an offset of 0.
    { lfh "$NAME" "$CRC" 15; printf '%s' "$DATA"
      cdfh "$NAME" "$CRC" 15 15 0xffffffff 4 8
      le 2 1; le 2 8                    # ZIP64 extra field without its data
      le 8 0                            # comment
      eocd 1 59 46; } > "$SERVER_DATA/extra.zip"

    run ! xrdfs "$SERVER_URL" ls -Z /extra.zip
    assert_output --partial 'ZIP Central Directory corrupted'
}

@test "ls -Z refuses a ZIP64 locator which points past the archive" {
    # The archive is larger than 65577 bytes, thus the client reads only its
    # end. The ZIP64 locator before the end of central directory record
    # gives an offset of 1 TiB for the ZIP64 end of central directory record.
    { lfh "$NAME" 0xa6a9c8dc 70000; head -c 70000 /dev/zero
      cdfh "$NAME" 0xa6a9c8dc 70000 70000 0
      le 4 0x07064b50; le 4 0; le 8 $(( 1 << 40 )); le 4 1 # ZIP64 locator
      eocd 1 47 70031; } > "$SERVER_DATA/locator.zip"

    run ! xrdfs "$SERVER_URL" ls -Z /locator.zip
    assert_output --partial 'ZIP64 End-of-central-directory locator corrupted'
}
