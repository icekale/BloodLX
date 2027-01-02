#!/usr/bin/env python3
"""Checks lx_http.c against curl: each request goes to a server on this computer twice, over a connection that is kept and then by the curl command,
and the server must see the same request and the script the same answer. Then it checks what only the first can do: one connection for many requests.
Prints one line per failed check, then a summary.

usage: python3 -I test/http_check.py /path/to/http_tool   (run from app/lxsdk, after: clang -std=c17 -O2 -Ivendor/include -Inative -o http_tool test/http_tool.c native/*.c vendor/lib/libqjs.a -lm -lpthread -ldl)
"""
import gzip
import json
import os
import re
import socket
import subprocess
import sys
import threading

passed = failed = 0
seen = []  # (number of the connection, request line, headers, body)
lock = threading.Lock()
opened = 0


def check(label, got, want):
    global passed, failed
    if got == want:
        passed += 1
    else:
        failed += 1
        print("FAIL", label, "\n  got ", str(got)[:600], "\n  want", str(want)[:600])


def answer(path, sock):
    """Sends the answer. True when the connection stays open."""
    def say(head, body=b""):
        sock.sendall(head.replace("\n", "\r\n").encode() + b"\r\n" + body)
    if path == "/chunked":
        say("HTTP/1.1 200 OK\nTransfer-Encoding: chunked\n", b"5\r\nhello\r\n6;x=y\r\n world\r\n0\r\n\r\n")
    elif path == "/gzip":
        zipped = gzip.compress(b"packed", mtime=0)
        say(f"HTTP/1.1 200 OK\nContent-Encoding: gzip\nContent-Length: {len(zipped)}\n", zipped)
    elif path == "/headers":
        say("HTTP/1.1 200 OK\nSet-Cookie: a=1; Path=/\nSet-Cookie: b=2\nX-Name: 晴天\nX-Empty:\nx-Spaces:   two  words  \nContent-Length: 2\n", b"ok")
    elif path == "/json":
        say("HTTP/1.1 200 OK\nContent-Type: application/json\nContent-Length: 17\n", '{"名":"晴天"} '.encode())
    elif path == "/gone":
        say("HTTP/1.1 404 Not Found\nContent-Length: 4\n", b"gone")
    elif path == "/none":
        say("HTTP/1.1 204 No Content\n")
    elif path == "/to":
        say("HTTP/1.1 302 Found\nX-First: 1\nLocation: /end?a=b\nContent-Length: 3\n", b"see")
    elif path == "/to-file":
        say("HTTP/1.1 302 Found\nLocation: file:///etc/hostname\nContent-Length: 0\n")
    elif path == "/around":
        say("HTTP/1.1 302 Found\nLocation: /around\nContent-Length: 0\n")
    elif path == "/cut":
        say("HTTP/1.1 200 OK\nContent-Length: 1000\n", bytes(500))
        return False
    elif path == "/cut-chunk":
        say("HTTP/1.1 200 OK\nTransfer-Encoding: chunked\n", b"5\r\nhel")
        return False
    elif path == "/close":
        say("HTTP/1.1 200 OK\n", b"until the end")
        return False
    elif path == "/drop":
        say("HTTP/1.1 200 OK\nContent-Length: 4\n", b"last")
        return False
    elif path == "/silent":
        return False
    elif path == "/large":
        say("HTTP/1.1 200 OK\nContent-Length: 99999999999\n")
    elif path == "/large-unsaid":
        say("HTTP/1.1 200 OK\nTransfer-Encoding: chunked\n")
        for _ in range(66):
            sock.sendall(b"100000\r\n" + bytes(1 << 20) + b"\r\n")
    elif path == "/hang":
        return True
    else:
        say(f"HTTP/1.1 200 OK\nContent-Length: {len(path.encode())}\n", path.encode())
    return True


def serve(sock, number):
    buf = b""
    try:
        while True:
            while b"\r\n\r\n" not in buf:
                got = sock.recv(65536)
                if not got:
                    return
                buf += got
            head, buf = buf.split(b"\r\n\r\n", 1)
            lines = head.decode("latin-1").split("\r\n")
            length = next((int(x.split(":")[1]) for x in lines if x.lower().startswith("content-length:")), 0)
            while len(buf) < length:
                buf += sock.recv(65536)
            method, path, _ = lines[0].split(" ", 2)
            with lock:
                # curl of Windows' own version and the one lx_http.c names may be two.
                seen.append((number, lines[0], sorted(re.sub(r"(?i)^(user-agent: curl/)[\d.]+", r"\1*", re.sub(r"^[^:]*", lambda m: m[0].lower(), x)) for x in lines[1:]), buf[:length]))
            buf = buf[length:]
            if method == "HEAD":
                sock.sendall(b"HTTP/1.1 200 OK\r\nX-Head: 1\r\nContent-Length: 77\r\n\r\n")
            elif not answer(path.split("?")[0], sock):
                return
    except OSError:
        pass
    finally:
        sock.close()


def accept(door):
    global opened
    while True:
        sock, _ = door.accept()
        opened += 1
        threading.Thread(target=serve, args=(sock, opened), daemon=True).start()


door = socket.create_server(("127.0.0.1", 0))
threading.Thread(target=accept, args=(door,), daemon=True).start()
at = f"http://127.0.0.1:{door.getsockname()[1]}"
shut = socket.create_server(("127.0.0.1", 0))  # a port where nobody listens, once it is closed
nobody = f"http://127.0.0.1:{shut.getsockname()[1]}/"
shut.close()


class Tool:
    def __init__(self, **more):
        self.p = subprocess.Popen([sys.argv[1], "testdata/request.js"], stdin=subprocess.PIPE, stdout=subprocess.PIPE, env={**os.environ, **more})

    def ask(self, request, stop=0):
        """The answer to the request and the ms it took, or the ms since the stop."""
        song = {"source": "kw", "quality": "128k", "musicInfo": {"name": json.dumps(request)}}
        self.p.stdin.write(f"{stop} {json.dumps(song)}\n".encode())
        self.p.stdin.flush()
        took, said = self.p.stdout.readline().decode().split(" ", 1)
        said = json.loads(said)
        return json.loads(said["value"]) if said["ok"] else said, int(took)


kept = Tool()
by_curl = Tool(SSL_CERT_FILE="testdata/none.pem")  # with a setting of curl's own, curl is run; for http it does nothing else

requests = {
    "a page": {"url": "/a"},
    "a query": {"url": "/a?b=c&d=%E6%99%B4+x%20y"},
    "no path": {"url": ""},
    "no path, but a query": {"url": "?a=1"},
    "letters that are not ASCII in the address": {"url": "/晴天?q=晴天"},
    "marks in the address": {"url": "/a[1-2]{b,c}|'\"^`<>$"},
    "dots in the address": {"url": "/a/../b/./c"},
    "a part after #": {"url": "/a#b"},
    "a space in the address": {"url": "/a b"},
    "headers of the script": {"url": "/a", "headers": {"User-Agent": "Mozilla/5.0 (x)", "Referer": "http://a.b/", "Cookie": "a=1; b=2", "Accept": "text/html", "Accept-Encoding": "gzip", "csrf": "ABC"}},
    "a Connection of the script": {"url": "/a", "headers": {"Connection": "keep-alive"}},
    "a Connection of the script that closes": {"url": "/a", "headers": {"Connection": "close"}},
    "a header in letters that are not ASCII": {"url": "/a", "headers": {"X-Name": "晴天"}},
    "a header without a value": {"url": "/a", "headers": {"X-None": "", "Accept": ""}},
    "a header that is a file": {"url": "/a", "headers": {"@test/http_check.py": "x"}},
    "a header of two lines": {"url": "/a", "headers": {"X-Two": "a\nX-Three: b"}},
    "a Host of the script": {"url": "/a", "headers": {"Host": "u.y.qq.com"}},
    "a length of the script": {"url": "/a", "method": "POST", "body": "abc", "headers": {"Content-Length": "3"}},
    "a form": {"url": "/a", "method": "POST", "form": {"a": "晴天", "b": [1, 2]}},
    "JSON": {"url": "/a", "method": "post", "headers": {"Content-Type": "application/json"}, "body": {"名": "晴天"}},
    "a long body": {"url": "/a", "method": "POST", "body": "x" * 20000},
    "POST without a body": {"url": "/a", "method": "POST"},
    "GET with JSON": {"url": "/a", "headers": {"Content-Type": "application/json"}, "body": {"a": 1}},
    "PUT": {"url": "/a", "method": "PUT", "body": "abc"},
    "DELETE": {"url": "/a", "method": "DELETE"},
    "HEAD": {"url": "/a", "method": "HEAD"},
    "chunks": {"url": "/chunked"},
    "a packed body": {"url": "/gzip"},
    "headers of the answer": {"url": "/headers"},
    "a JSON answer": {"url": "/json"},
    "404": {"url": "/gone"},
    "204": {"url": "/none"},
    "an answer without a length": {"url": "/close"},
    "an answer that leads elsewhere": {"url": "/to"},
    "POST to an answer that leads elsewhere": {"url": "/to", "method": "POST", "body": "abc"},
    "an answer that leads to a file": {"url": "/to-file"},
    "an answer that leads to itself": {"url": "/around"},
    "a cut answer": {"url": "/cut"},
    "a cut answer in chunks": {"url": "/cut-chunk"},
    "no answer": {"url": "/silent"},
    "an answer that is too large": {"url": "/large"},
    "an answer that is too large, and does not say so": {"url": "/large-unsaid"},
    "a server that never answers": {"url": "/hang", "timeout": 500},
    "a port where nobody listens": {"url": nobody},
    "a file": {"url": "file:///etc/hostname"},
    "another kind of address": {"url": "ftp://127.0.0.1/"},
    "no address": {"url": "x y"},
    "a server with no address": {"url": "http://no-such-server.invalid/"},
}
asked_again = {"/around", "/silent", "/cut", "/cut-chunk", "/to", "/to-file", "/headers"}  # by curl, on Windows
winhttp_adds = {"connection: keep-alive", "content-length: 0"}
for name, request in requests.items():
    if not request["url"] or request["url"][0] in "/?":
        request = {**request, "url": at + request["url"]}
    both = []
    for tool in (kept, by_curl):
        seen.clear()
        got, _ = tool.ask(request)
        with lock:
            both.append((got, [x[1:] for x in seen]))
    (new, new_seen), (old, old_seen) = both
    check(name + ": the answer", new, old)
    if os.name == "nt":
        new_seen, old_seen = ([(line, [x for x in head if x.lower() not in winhttp_adds], body) for line, head, body in one] for one in (new_seen, old_seen))
        if request["url"][len(at):] in asked_again:
            new_seen = new_seen[-len(old_seen):]
    check(name + ": what the server sees", new_seen, old_seen)

seen.clear()
before = opened
for i in range(20):
    kept.ask({"url": f"{at}/{i}", "method": "POST" if i % 3 else "GET", "body": "a=1"})
kept.ask({"url": at + "/a", "method": "HEAD"})
kept.ask({"url": at + "/chunked"})
kept.ask({"url": at + "/none"})
kept.ask({"url": at + "/a"})
check("24 requests over one connection", (len(seen), len({x[0] for x in seen}), opened - before <= 1), (24, 1, True))

for i in range(10):
    kept.ask({"url": at + "/drop"})
    check("a request after the server closed the connection", kept.ask({"url": at + "/a", "method": "POST", "body": "a=1"})[0].get("body"), "/a")

got, took = kept.ask({"url": at + "/hang", "timeout": 900})
check("a server that never answers ends in time", (got, 900 <= took < 1600), ({"error": "curl exit 28"}, True))
_, took = kept.ask({"url": at + "/hang"}, stop=200)
check("a request that is stopped ends at once", took < 200, True)
check("a request after one that was stopped", kept.ask({"url": at + "/a"})[0].get("body"), "/a")

before = opened
by_curl.ask({"url": at + "/a"})
by_curl.ask({"url": at + "/a"})
check("the other half ran curl", opened - before, 2)
for tool in (kept, by_curl):
    tool.p.stdin.close()
    check("the tool ends well", tool.p.wait(10), 0)
print(f"passed {passed}, failed {failed}")
sys.exit(failed != 0)
