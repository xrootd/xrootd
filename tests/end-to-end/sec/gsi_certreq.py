#!/usr/bin/env python3

# Sends the first step of a gsi handshake (kXGC_certreq) to a server, with
# the buckets of a test. The client has no credentials: the server answers
# the request before it verifies a certificate.
#
# Usage: gsi_certreq.py [options] HOST PORT
#
# For each kXR_auth request, the script prints one line: "authmore" when the
# server asks for the next step, "error <code>" when it refuses the request,
# or "closed" when the connection ends without a response.

import argparse
import re
import socket
import struct
import sys

KXR_AUTH = 3000
KXR_PROTOCOL = 3006
KXR_LOGIN = 3007
KXR_OK = 0
KXR_ERROR = 4003
KXR_AUTHMORE = 4002

KXGC_CERTREQ = 1000

KXRS_CRYPTOMOD = 3000
KXRS_MAIN = 3001
KXRS_RTAG = 3006
KXRS_VERSION = 3014
KXRS_CLNT_OPTS = 3019
KXRS_ISSUER_HASH = 3023

GSI_VERSION = 10700


def sut_buffer(step, buckets):
    data = b"gsi\0" + struct.pack(">i", step)
    for kind, value in buckets:
        data += struct.pack(">ii", kind, len(value)) + value
    return data + struct.pack(">i", 0)


def receive(sock, size):
    data = b""
    while len(data) < size:
        chunk = sock.recv(size - len(data))
        if not chunk:
            raise EOFError
        data += chunk
    return data


def response(sock):
    _, status, dlen = struct.unpack(">2sHi", receive(sock, 8))
    return status, receive(sock, dlen) if dlen > 0 else b""


def request(sock, header, body=b""):
    sock.sendall(b"\0\1" + header + struct.pack(">i", len(body)) + body)
    return response(sock)


def login(sock):
    """Do the handshake and the login; return the CA hash of the server."""
    sock.sendall(struct.pack(">iiiii", 0, 0, 0, 4, 2012))
    receive(sock, 16)
    request(sock, struct.pack(">Hi", KXR_PROTOCOL, 0x520) + b"\0" * 12)
    status, body = request(sock, struct.pack(">Hi", KXR_LOGIN, 1234)
                           + b"gsitest\0" + b"\0\0\5\0")
    if status != KXR_OK:
        raise RuntimeError(f"login failed with status {status}")
    found = re.search(rb"ca:([0-9a-f]{8})", body)
    return found.group(1) if found else b"00000000"


def certreq(sock, args, cahash):
    buckets = [(KXRS_VERSION, struct.pack(">i", GSI_VERSION)),
               (KXRS_CRYPTOMOD, args.cryptomod.encode()),
               (KXRS_ISSUER_HASH, cahash),
               (KXRS_MAIN, sut_buffer(KXGC_CERTREQ,
                                      [(KXRS_RTAG, b"ABCDEFGH")]))]
    if args.options is not None:
        buckets.append((KXRS_CLNT_OPTS, struct.pack(">I", args.options)))
    cred = sut_buffer(KXGC_CERTREQ, buckets)
    status, body = request(sock, struct.pack(">H", KXR_AUTH) + b"\0" * 12
                           + b"gsi\0", cred)
    if status == KXR_AUTHMORE:
        return "authmore"
    if status == KXR_ERROR:
        return f"error {struct.unpack('>i', body[:4])[0]}"
    return f"status {status}"


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--cryptomod", default="ssl",
                        help="the name of the crypto module (default: ssl)")
    parser.add_argument("--options", type=lambda x: int(x, 0),
                        help="the client options (kXRS_clnt_opts)")
    parser.add_argument("--count", type=int, default=1,
                        help="the number of kXGC_certreq steps to send")
    parser.add_argument("host")
    parser.add_argument("port", type=int)
    args = parser.parse_args()

    with socket.create_connection((args.host, args.port), timeout=10) as sock:
        cahash = login(sock)
        for _ in range(args.count):
            try:
                print(certreq(sock, args, cahash))
            except (EOFError, ConnectionError):
                print("closed")
                break
    return 0


if __name__ == "__main__":
    sys.exit(main())
