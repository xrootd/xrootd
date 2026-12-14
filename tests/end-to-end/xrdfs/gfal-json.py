"""Check structured xrdfs output against the local GFAL fixtures."""

import json
import os
import re
import subprocess
import sys


def stat(args):
    text = args[0]
    assert not text.startswith("\n")
    records = [json.loads(line) for line in text.splitlines()]
    assert len(records) == 2
    required = {
        "path", "type", "size", "mtime", "atime", "ctime", "flags",
        "flag_names", "extended", "mode", "permissions", "owner", "group",
        "checksum", "xattrs",
    }
    assert all(set(record) == required for record in records)
    assert records[0]["path"] == "/data/first.txt"
    assert records[0]["type"] == "file"
    assert records[0]["size"] == 5
    assert records[0]["flag_names"] == ["IsReadable", "IsWritable"]
    assert records[1]["path"].rstrip("/") == "/data/subdir"
    assert records[1]["type"] == "directory"
    assert records[1]["flag_names"] == [
        "XBitSet", "IsDir", "IsReadable", "IsWritable"
    ]
    for record in records:
        assert all(isinstance(record[name], int) for name in (
            "size", "mtime", "atime", "ctime", "flags"
        ))
        assert isinstance(record["flag_names"], list)
        assert isinstance(record["extended"], bool)
        assert record["checksum"] is None
        assert record["xattrs"] == []
        if record["extended"]:
            assert all(isinstance(record[name], str) for name in (
                "mode", "permissions", "owner", "group"
            ))
        else:
            assert all(record[name] is None for name in (
                "mode", "permissions", "owner", "group"
            ))
            assert record["atime"] == 0
            assert record["ctime"] == 0


def listing(args):
    records = [json.loads(line) for line in args[0].splitlines()]
    assert records
    by_path = {record["path"]: record for record in records}
    assert by_path["/data/first.txt"]["type"] == "file"
    assert by_path["/data/first.txt"]["size"] == 5
    assert by_path["/data/subdir"]["type"] == "directory"
    assert "/data/dangling-link" not in by_path
    for record in records:
        assert isinstance(record["flags"], int)
        assert isinstance(record["flag_names"], list)
        assert isinstance(record["mtime"], int)
        assert record["xattrs"] == []


def invalid_xattr(args):
    subprocess.run([
        os.fsencode(args[0]), b"xattr", os.fsencode(args[1]), b"set",
        b"user.invalid-json=\xff",
    ], check=True)


def checksums(args):
    direct = json.loads(args[0])
    directory_mode = json.loads(args[1])
    for record in (direct, directory_mode):
        assert record["path"] == "/data/first.txt"
        assert isinstance(record["checksum"], str)
        assert record["checksum"].startswith("adler32:")
    assert direct["checksum"] == directory_mode["checksum"]


def urls(args):
    listing = json.loads(args[0])
    direct = json.loads(args[1])
    assert re.match(r"^root://[^/]+//data/subdir/nested[.]txt$",
                    listing["path"])
    assert re.match(r"^root://[^/]+//data/first[.]txt$", direct["path"])


def directory(args):
    record = json.loads(args[0])
    assert record["path"].rstrip("/") == "/data"
    assert record["type"] == "directory"


def xattrs(args):
    record = json.loads(args[0])
    assert record["path"] == "/data/first.txt"
    assert record["type"] == "file"
    assert record["xattrs"] == [
        {"name": "user.status", "value": "ONLINE"},
        {"name": "user.test", "value": "fixture"},
    ]


def child(args):
    records = [json.loads(line) for line in args[0].splitlines()]
    assert len(records) == 1
    assert records[0]["path"] == "/data/subdir/nested.txt"
    assert isinstance(records[0]["checksum"], str)
    assert records[0]["checksum"]


def webdav(args):
    endpoint = args[0]
    direct = json.loads(args[1])
    listing = [json.loads(line) for line in args[2].splitlines()]
    head = json.loads(args[3])
    assert direct["path"] == endpoint + "/json-file"
    assert direct["extended"] is False
    assert direct["mtime"] == 784111777
    assert direct["atime"] == 0
    assert direct["ctime"] == 0
    assert direct["flag_names"] == ["IsReadable"]
    assert direct["xattrs"] == []
    assert all(direct[name] is None for name in (
        "mode", "permissions", "owner", "group", "checksum"
    ))
    assert [record["path"] for record in listing] == [
        endpoint + "/json-directory/child"
    ]
    assert listing[0]["mtime"] == 784111777
    assert head["mtime"] == 1445412480


if __name__ == "__main__":
    checks = {
        "stat": stat,
        "listing": listing,
        "invalid_xattr": invalid_xattr,
        "checksums": checksums,
        "urls": urls,
        "directory": directory,
        "xattrs": xattrs,
        "child": child,
        "webdav": webdav,
    }
    checks[sys.argv[1]](sys.argv[2:])
