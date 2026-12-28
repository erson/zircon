"""Exercise the real server on loopback with a private document root."""
from contextlib import contextmanager
import gzip
import http.client
import json
import os
import socket
import subprocess
import tempfile
import time
from pathlib import Path

with tempfile.TemporaryDirectory() as directory:
    root = Path(directory)
    data = bytes(range(256)) * 600
    (root / "index.html").write_bytes(data)
    (root / "empty.txt").touch()
    (root / "index.html.gz").write_bytes(gzip.compress(data))
    (root / "link.txt").symlink_to(root / "index.html")
    args = [os.getenv("ZIRCON_BIN", "bin/zircon"), "serve", "--port", "auto", "--root",
                               directory, "--keep-alive", "--json-log"]
    if os.getenv("ZIRCON_TEST_WORKERS"):
        args.extend(["--workers", "2"])

    @contextmanager
    def running(*flags):
        log = (root / "requests.log").open("w")
        server = subprocess.Popen([*args, *flags], stdout=subprocess.PIPE, text=True, stderr=log)
        line = server.stdout.readline()
        assert line.startswith("Zircon "), (root / "requests.log").read_text()
        port = int(line.split()[1].rsplit(":", 1)[1])
        client = http.client.HTTPConnection("127.0.0.1", port, timeout=3)
        try:
            for _ in range(100):
                try:
                    client.connect()
                    break
                except ConnectionRefusedError:
                    assert server.poll() is None
                    time.sleep(.025)

            def get(status, expected, path="/", method="GET", **headers):
                client.request(method, path, headers=headers)
                r = client.getresponse()
                body = r.read()
                assert r.status == status and body == expected, (path, headers, r.status, len(body))
                return r.headers

            yield client, get
        finally:
            client.close()
            server.terminate()
            result = server.wait(timeout=5)
            log.close()
            records = (root / "requests.log").read_text()
            assert result == 0, records

    (root / "about.html").write_bytes(b"about")
    (root / "app.0123abcd.js").write_bytes(b"js")
    (root / "style-deadbeef.css").write_bytes(b"css")
    (root / "logo.png").write_bytes(b"png")
    with running() as (_, get):
        get(403, b"Forbidden", "/about")
        get(404, b"Not Found", "/missing.js")
        assert get(200, b"js", "/app.0123abcd.js")["Cache-Control"] == "no-cache"
    with running("--clean-urls") as (_, get):
        get(200, b"about", "/about?v=1")
        get(404, b"Not Found", "/unknown")
    with running("--spa") as (_, get):
        get(200, data, "/about")
        get(200, data, "/settings/")
        get(404, b"Not Found", "/missing.js")
    with running("--spa", "--clean-urls", "--immutable") as (client, get):
        first = get(200, data, "/?v=2")
        assert first["Content-Type"] == "text/html"
        assert first["Cache-Control"] == "no-cache"
        assert first["X-Frame-Options"] == "DENY" and first["X-Content-Type-Options"] == "nosniff"
        assert first["Content-Security-Policy"] and first["X-XSS-Protection"]
        assert "Strict-Transport-Security" not in first
        assert get(200, b"png", "/logo.png")["Content-Type"] == "image/png"
        get(200, b"about", "/about")
        get(200, data, "/settings/profile")
        (root / "docs").mkdir()
        get(200, data, "/docs/profile")
        (root / "linked.html").symlink_to(root / "about.html")
        get(404, b"Not Found", "/linked")
        (root / "app.123abcd.js").write_bytes(b"short")
        assert get(200, b"short", "/app.123abcd.js")["Cache-Control"] == "no-cache"
        get(304, b"", "/settings/profile", **{"If-None-Match": first["ETag"]})
        js = get(200, b"js", "/app.0123abcd.js")
        assert js["Content-Type"] == "application/javascript"
        assert js["Cache-Control"] == "public, max-age=31536000, immutable"
        css = get(200, b"css", "/style-deadbeef.css")
        assert css["Content-Type"] == "text/css" and css["Cache-Control"] == js["Cache-Control"]
        assert get(416, b"", "/app.0123abcd.js", Range="bytes=99-")["Cache-Control"] == "no-store"
        (root / "404.html").write_bytes(b"missing")
        (root / "403.html").write_bytes(b"denied")
        error = get(404, b"missing", "/missing.js")
        assert error["Content-Type"] == "text/html" and error["Cache-Control"] == "no-store"
        assert get(404, b"", "/missing.js", method="HEAD")["Content-Length"] == "7"
        get(403, b"denied", "/../outside")
        get(403, b"denied", "/file.php")
        (root / "404.html").unlink()
        (root / "404.html").symlink_to(root / "index.html")
        get(404, b"Not Found", "/missing.js")
        connection = client.sock
        assert connection
        part = get(206, data[9:100001], Range="bytes=9-100000")
        assert part["Content-Range"] == "bytes 9-100000/153600"
        get(206, data[-4:], Range="bytes=-4")
        get(206, data[10:], Range="bytes=10-")
        get(200, data, Range="bytes=0-1,3-4")
        get(200, data, Range="bytes=1-", **{"If-Range": '"old"'})
        assert get(416, b"", Range="bytes=999999-")["Content-Range"] == "bytes */153600"
        get(416, b"", "/empty.txt", Range="bytes=-1")
        get(304, b"", **{"if-none-match": first["ETag"]})
        get(304, b"", **{"If-Modified-Since": first["Last-Modified"]})
        get(200, b"", method="HEAD", Range="bytes=1-")
        get(404, b"", "/link.txt", method="HEAD")
        get(200, data, **{"Accept-Encoding": "gzip;q=0"})
        get(406, b"Not Acceptable", **{"Accept-Encoding": "identity;q=0"})
        gz = get(200, (root / "index.html.gz").read_bytes(), **{"Accept-Encoding": "br,gzip"})
        assert gz["Content-Encoding"] == "gzip" and gz["ETag"] != first["ETag"]
        assert connection is client.sock
        (root / "index.html.br").write_bytes(b"fixture")
        assert get(200, b"fixture", **{"Accept-Encoding": "br,gzip"})["Content-Encoding"] == "br"
        get(200, data, Connection="close")
        assert client.sock is None
    responses = [json.loads(line) for line in (root / "requests.log").read_text().splitlines() if line.startswith("{")]
    assert {200, 206, 304, 404, 406, 416} <= {r["status"] for r in responses}
    assert all(r["duration_ms"] >= 0 for r in responses)
    # A sender that adds one byte at a time must not hold a connection past the timeout.
    with running("--timeout", "1") as (client, get):
        slow = socket.create_connection(("127.0.0.1", client.port), timeout=2)
        slow.sendall(b"GET / HTTP/1.1\r\nHost: x\r\nX-Slow: ")
        try:
            for _ in range(8):
                time.sleep(.5)
                slow.sendall(b"a")
            # Activity never stopped, so only the request deadline can close it.
            slow.sendall(b"\r\n\r\n")
            assert slow.recv(16) == b"", "slow request got a response"
        except (BrokenPipeError, ConnectionResetError):
            pass
        slow.close()
        fresh = http.client.HTTPConnection("127.0.0.1", client.port, timeout=3)
        fresh.request("GET", "/empty.txt")
        assert fresh.getresponse().status == 200
        fresh.close()
