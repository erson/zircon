"""Loopback, connection-close profile. Alternate builds to reduce ordering bias."""
import http.client
import re
import socket
import subprocess
import sys
import tempfile
import time
from pathlib import Path


def measure(binary, root, data):
    with socket.socket() as probe:
        probe.bind(('127.0.0.1',0))
        port = probe.getsockname()[1]
    with subprocess.Popen([binary, root, '--port', str(port), '--keep-alive'],
                          stdout=subprocess.DEVNULL) as server:
        try:
            for _ in range(100):
                if server.poll() is not None:
                    raise RuntimeError('Server failed to start')
                client = http.client.HTTPConnection('127.0.0.1',port,timeout=3)
                try:
                    client.connect()
                    break
                except ConnectionRefusedError:
                    time.sleep(.02)
            client.request('GET','/')
            r = client.getresponse()
            if r.status != 200 or r.read() != data:
                raise RuntimeError('Incorrect fixture')
            client.close()
            for count in (1000,10000,10000,10000):
                report = subprocess.check_output(['ab','-q','-n',str(count),'-c','8',
                                                  f'http://127.0.0.1:{port}/'],text=True,timeout=30)
                print(report,flush=True)
                if not re.search(r'Failed requests:\s+0\n',report) or 'Non-2xx responses:' in report:
                    raise RuntimeError('Invalid run')
        finally:
            server.terminate()


with tempfile.TemporaryDirectory() as directory:
    fixture = b'x'*16384
    Path(directory,'index.html').write_bytes(fixture)
    for run in range(3):
        for path in (sys.argv[1:] if run % 2 == 0 else sys.argv[:0:-1]):
            print('BUILD',Path(path).name,flush=True)
            measure(path,directory,fixture)
