"""Check forward progress during stalled downloads and after clients disappear."""
import http.client
import socket
import subprocess
import tempfile
from pathlib import Path
from urllib.parse import urlsplit

with tempfile.TemporaryDirectory() as directory:
    root = Path(directory)
    (root/'index.html').write_bytes(b'available')
    with (root/'large.zip').open('wb') as f:
        f.truncate(32 * 1024 * 1024)
    for workers in (1, 2):
        proc = subprocess.Popen(['bin/zircon', root, '--port', 'auto', '--workers', str(workers)],
                                stdout=subprocess.PIPE, text=True)
        clients = []
        try:
            url = urlsplit(proc.stdout.readline().split()[1])
            for _ in range(3):
                for _ in range(16):
                    sock = socket.create_connection((url.hostname, url.port), timeout=3)
                    clients.append(sock)
                    sock.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 4096)
                    sock.sendall(b'GET /large.zip HTTP/1.1\r\nHost: localhost\r\n\r\n')
                    assert sock.recv(12, socket.MSG_WAITALL) == b'HTTP/1.1 200'
                for _ in range(8):
                    client = http.client.HTTPConnection(url.hostname, url.port, timeout=3)
                    client.request('GET', '/')
                    response = client.getresponse()
                    assert response.status == 200 and response.read() == b'available'
                    client.close()
                while clients:
                    clients.pop().close()
        finally:
            for sock in clients:
                sock.close()
            proc.terminate()
            assert proc.wait(timeout=8) == 0
