#!/usr/bin/env python3
"""Redirect each GET and HEAD to the same path of another server.

usage: redirecting-source.py <base URL> <port file>

It listens on 127.0.0.1 and writes its port to the file.
"""

import http.server
import os
import socketserver
import sys


class Handler(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def do_GET(self):
        self.send_response(307)
        self.send_header("Location", sys.argv[1] + self.path)
        self.send_header("Content-Length", "0")
        self.end_headers()

    do_HEAD = do_GET


class Server(socketserver.ThreadingMixIn, socketserver.TCPServer):
    """HTTPServer looks up the name of the host, which can take long on macOS."""

    daemon_threads = True


def main():
    port_file = sys.argv[2]
    server = Server(("127.0.0.1", 0), Handler)
    with open(port_file + ".tmp", "w") as out:
        out.write(f"{server.server_address[1]}\n")
    os.rename(port_file + ".tmp", port_file)
    server.serve_forever()


main()
