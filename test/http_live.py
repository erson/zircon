"""Exercise the real server on loopback with a private document root."""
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
    with socket.socket() as sock:
        sock.bind(("127.0.0.1", 0))
        port = sock.getsockname()[1]
    args = [os.getenv("ZIRCON_BIN", "bin/zircon"), "serve", "--port", str(port), "--root",
                               directory, "--keep-alive", "--json-log"]
    if os.getenv("ZIRCON_TEST_WORKERS"):
        args.extend(["--workers", "2"])
    log = (root / "requests.log").open("w")
    server = subprocess.Popen(args, stdout=subprocess.DEVNULL, stderr=log)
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

        first = get(200, data, "/?v=2")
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
    finally:
        client.close()
        server.terminate()
        result = server.wait(timeout=5)
        log.close()
        records = (root / "requests.log").read_text()
        assert result == 0, records
    responses = [json.loads(line) for line in records.splitlines() if line.startswith("{")]
    assert {200, 206, 304, 404, 406, 416} <= {r["status"] for r in responses}
    assert all(r["duration_ms"] >= 0 for r in responses)
