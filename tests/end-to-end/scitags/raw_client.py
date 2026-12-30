#!/usr/bin/env python3
"""Send requests that the XRootD client would not send.

raw_client.py <port> <path> <request>...

The file is opened for reading and has the handle 0. A request is one of

readv:<element>,...  A vector read. An element is <handle>:<offset>:<length>.
write:<length>       A write to the file, which has to fail.
pgwrite:<offset>:<length>  The same with a checksum for each page.
cut:<length>:<sent>  A write that stops after a part of the data. The client
                     waits and disconnects, so this is the last request.

Print the status of each request and the number of data bytes which arrived for
it.
"""

import socket
import struct
import sys
import time

KXR_AUTH, KXR_CLOSE, KXR_LOGIN = 3000, 3003, 3007
KXR_OPEN, KXR_WRITE, KXR_READV = 3010, 3019, 3025
KXR_PGWRITE = 3026
KXR_OPEN_READ = 0x10
KXR_OKSOFAR, KXR_ATTN, KXR_WAITRESP = 4000, 4001, 4006
ELEMENT = struct.Struct("!iiq")


def receive(sock, size):
    data = b""
    while len(data) < size:
        part = sock.recv(size - len(data))
        if not part:
            sys.exit("the server closed the connection")
        data += part
    return data


def request(sock, code, params=b"", body=b""):
    """Return the error message, if any, and the data of all responses."""
    sock.sendall(struct.pack("!2sH16si", b"\0\1", code, params, len(body)) + body)
    payload = []
    while True:
        _, status, size = struct.unpack("!2sHi", receive(sock, 8))
        data = receive(sock, size)
        if status == KXR_WAITRESP:
            continue
        if status == KXR_ATTN:  # The response that the server announced
            _, status, _ = struct.unpack_from("!2sHi", data, 8)
            data = data[16:]
        if status not in (0, KXR_OKSOFAR):
            return data[4:].rstrip(b"\0").decode(errors="replace"), payload
        payload.append(data)
        if status == 0:
            return None, payload


def check(result, what):
    error, payload = result
    if error is not None:
        sys.exit(f"{what} failed: {error}")
    return payload[0]


def count(payload):
    """Add the lengths of the elements in each response."""
    total = 0
    for data in payload:
        while data:
            if len(data) < ELEMENT.size:
                sys.exit("a response ends inside an element header")
            _, length, _ = ELEMENT.unpack_from(data)
            if not 0 <= length <= len(data) - ELEMENT.size:
                sys.exit(f"an element of {length} bytes does not fit its response")
            total += length
            data = data[ELEMENT.size + length:]
    return total


def login(port):
    sock = socket.create_connection(("127.0.0.1", int(port)), timeout=30)
    sock.sendall(struct.pack("!5i", 0, 0, 0, 4, 2012))
    receive(sock, 16)
    check(request(sock, KXR_LOGIN, struct.pack("!i8s4x", 1, b"test")), "login")
    check(request(sock, KXR_AUTH, struct.pack("!12x4s", b"unix"),
                  b"unix\0test test\0"), "authentication")
    return sock


def open_file(sock, path, mode=0, options=KXR_OPEN_READ):
    """Return the handle of the file."""
    params = struct.pack("!HH12x", mode, options)
    return check(request(sock, KXR_OPEN, params, path.encode()), "open")[:4]


def readv(sock, elements):
    body = b""
    for element in elements.split(","):
        number, offset, length = map(int, element.split(":"))
        # The server uses the handle as an integer of its own order
        body += struct.pack("=i", number) + struct.pack("!iq", length, offset)
    return request(sock, KXR_READV, b"", body)


def crc32c(data):
    crc = 0xFFFFFFFF
    for byte in data:
        crc ^= byte
        for _ in range(8):
            crc = crc >> 1 ^ (0x82F63B78 if crc & 1 else 0)
    return crc ^ 0xFFFFFFFF


def pages(offset, length):
    """Return zeros in the format of a page write."""
    units = {}
    body = []
    while length:
        size = min(4096 - offset % 4096, length)
        if size not in units:
            units[size] = struct.pack("!I", crc32c(bytes(size))) + bytes(size)
        body.append(units[size])
        offset += size
        length -= size
    return b"".join(body)


def main():
    port, path, *requests = sys.argv[1:]
    with login(port) as sock:
        handle = open_file(sock, path)
        if handle != bytes(4):
            sys.exit(f"the file handle is {handle!r}, not 0")
        for text in requests:
            kind, value = text.split(":", 1)
            if kind == "readv":
                error, payload = readv(sock, value)
            elif kind == "pgwrite":
                offset, length = map(int, value.split(":"))
                error, payload = request(
                    sock, KXR_PGWRITE, handle + struct.pack("!q4x", offset),
                    pages(offset, length))
            elif kind == "cut":
                length, sent = map(int, value.split(":"))
                sock.sendall(struct.pack("!2sH4s12xi", b"\0\1", KXR_WRITE, handle,
                                         length) + bytes(sent))
                # The server drops the buffer that it is reading when the
                # connection ends. So let its read time out before that.
                time.sleep(3)
                return
            else:
                error, payload = request(
                    sock, KXR_WRITE, handle + bytes(12), bytes(int(value)))
            print("ok" if error is None else "error", count(payload))
        request(sock, KXR_CLOSE, handle)


if __name__ == "__main__":
    main()
