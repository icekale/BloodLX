#!/usr/bin/env python3
"""A web server on this computer that has every kind of picture answer pics_check.sh needs. Prints its port, then serves until it is ended."""
import http.server
import threading
import time

LARGE = 9 << 20
lock = threading.Lock()
now = most = 0


class Handler(http.server.BaseHTTPRequestHandler):
    # curl opens several connections at once only to a server that keeps them open.
    protocol_version = "HTTP/1.1"

    def do_GET(self):
        try:
            self.answer()
        except (BrokenPipeError, ConnectionResetError):
            pass

    def answer(self):
        global now, most
        path = self.path
        if path.startswith("/late/"):
            with lock:
                now += 1
                most = max(most, now)
            time.sleep(0.1)
            with lock:
                now -= 1
        if path == "/slow":
            time.sleep(3)
        if path == "/hang":
            time.sleep(60)
        if path == "/gone":
            return self.send(404, b"not here")
        if path == "/large":
            return self.send(200, bytes(LARGE))
        if path == "/large-unsaid":
            return self.send(200, bytes(LARGE), length=None)
        if path == "/cut":
            self.close_connection = True
            return self.send(200, bytes(500), length=1000)
        if path.startswith("/to?"):
            return self.send(302, b"", to=path[4:])
        if path == "/most":  # the most /late/ pictures asked for at the same time since the last /most
            with lock:
                body, most = str(most).encode(), 0
            return self.send(200, body)
        self.send(200, path.encode("latin-1"))

    def send(self, status, body, length=0, to=None):
        self.send_response(status)
        if length is None:
            self.send_header("Connection", "close")
        else:
            self.send_header("Content-Length", str(length or len(body)))
        if to:
            self.send_header("Location", to)
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args):
        pass


# Python lets 5 connections wait, which would hide a curl that opens more than it should.
http.server.ThreadingHTTPServer.request_queue_size = 64
server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
server.daemon_threads = True
server.handle_error = lambda *args: None  # a client that was stopped is no error
print(server.server_port, flush=True)
server.serve_forever()
