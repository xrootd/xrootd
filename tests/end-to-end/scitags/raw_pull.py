#!/usr/bin/env python3
"""Start a third-party copy with the CGI exactly as it is given.

raw_pull.py <source port> <path> <destination port> <path> <cgi>

The XRootD client keeps only the last of two CGI keys with the same name, so it
cannot send both of them.
"""

import struct
import sys

sys.dont_write_bytecode = True  # The import would write to the source tree

from raw_client import KXR_OPEN_READ, check, login, open_file, request

KXR_SYNC = 3016
KXR_NEW, KXR_OPEN_UPDT = 0x08, 0x20
KEY = "0123456789abcdef01234567"


def main():
    src_port, src_path, dst_port, dst_path, cgi = sys.argv[1:]
    with login(dst_port) as dst, login(src_port) as src:
        handle = open_file(
            dst,
            f"{dst_path}?{cgi}&tpc.key={KEY}&tpc.src=localhost:{src_port}"
            f"&tpc.lfn={src_path}&tpc.spr=root&tpc.tpr=root&tpc.dlgon=0"
            "&tpc.stage=copy",
            0o644, KXR_NEW | KXR_OPEN_UPDT)
        sync = struct.pack("!4s12x", handle)
        # The first one asks for the permission, the second one copies
        check(request(dst, KXR_SYNC, sync), "the setup of the copy")
        open_file(src, f"{src_path}?tpc.key={KEY}&tpc.dst=localhost&tpc.stage=copy",
                  0, KXR_OPEN_READ)
        check(request(dst, KXR_SYNC, sync), "the copy")


main()
