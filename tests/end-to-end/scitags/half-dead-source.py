#!/usr/bin/env python3
"""Serve a directory over HTTP on 127.0.0.1, with a dead port on ::1.

usage: half-dead-source.py <directory> <port file>

Both addresses belong to the name localhost. The port on ::1 listens, but its
queue is full and nobody accepts, so a new connection gets no answer. The port
is written to the file, or "none" if the host has no ::1.
"""

import http.server
import os
import socket
import socketserver
import sys


class Server(socketserver.ThreadingMixIn, http.server.HTTPServer):
    """The ThreadingHTTPServer of the library, which Python 3.6 does not have."""

    daemon_threads = True


def main():
    directory, port_file = sys.argv[1:]
    port_file = os.path.abspath(port_file)
    os.chdir(directory)  # The handler of Python 3.6 serves only this one
    server = Server(("127.0.0.1", 0), http.server.SimpleHTTPRequestHandler)
    port = server.server_address[1]

    clients = []
    try:
        dead = socket.socket(socket.AF_INET6)
        dead.setsockopt(socket.IPPROTO_IPV6, socket.IPV6_V6ONLY, 1)
        dead.bind(("::1", port))
        dead.listen(0)
        for _ in range(4):
            client = socket.socket(socket.AF_INET6)
            client.setblocking(False)
            client.connect_ex(("::1", port))
            clients.append(client)
    except OSError:
        port = "none"

    with open(port_file + ".tmp", "w") as out:
        out.write(f"{port}\n")
    os.rename(port_file + ".tmp", port_file)
    if port != "none":
        server.serve_forever()


main()
