"""Compare local builds in alternating order. Verify every response byte."""
from concurrent.futures import ThreadPoolExecutor
import http.client
import json
from pathlib import Path
import socket
import subprocess
import sys
import tempfile
import time


reuse = sys.argv[1] == '--reuse'
if reuse:
    del sys.argv[1]


def trial(port, path, expected, count):
    def exercise(_):
        c = http.client.HTTPConnection('127.0.0.1', port, timeout=4)
        try:
            for _ in range(count//8):
                c.request('GET', path, headers={} if reuse else {'Connection':'close'})
                r = c.getresponse()
                if r.status != 200 or r.read() != expected or (reuse and r.will_close):
                    raise RuntimeError('Invalid response, discarding run')
                if not reuse:
                    c.close()
        finally:
            c.close()
    start = time.monotonic()
    with ThreadPoolExecutor(8) as pool:
        list(pool.map(exercise, range(8)))
    return count/(time.monotonic()-start)


def run(binary, root, expected):
    with socket.socket() as probe:
        probe.bind(('127.0.0.1',0))
        port = probe.getsockname()[1]
    server = subprocess.Popen([binary, '--root', root, '--port', str(port), *(['--keep-alive'] if reuse else [])],stdout=subprocess.DEVNULL)
    try:
        for _ in range(100):
            if server.poll() is not None:
                raise RuntimeError('Server stopped')
            try:
                with socket.create_connection(('127.0.0.1',port),timeout=2):
                    break
            except ConnectionRefusedError:
                time.sleep(.03)
        count = 160 if reuse else 2000
        trial(port,'/',expected,40 if reuse else 200)
        rps = trial(port,'/',expected,count)
        print(json.dumps(dict(build=Path(binary).name, requests=count, errors=0, rps=rps)),flush=True)
    finally:
        server.terminate()
        server.wait(timeout=6)


if sys.argv[1] == '--fixture':
    port = int(sys.argv[2])
    fixture = Path(sys.argv[3]).read_bytes()
    trial(port,'/file.txt',fixture,200)
    for _ in range(3):
        print(json.dumps(dict(requests=2000,errors=0,rps=trial(port,'/file.txt',fixture,2000))))
else:
    with tempfile.TemporaryDirectory() as tmp:
        fixture = bytes(range(256))*(1 if reuse else 64)
        Path(tmp,'index.html').write_bytes(fixture)
        for i in range(3):
            for binary in (sys.argv[1:] if i%2==0 else sys.argv[:0:-1]):
                run(binary,tmp,fixture)
