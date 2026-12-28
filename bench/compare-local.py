"""One load generator, identical bytes, loopback HTTP/1.1 without reuse."""
import json
import os
import platform
import socket
import statistics
import subprocess
import sys
import tempfile
import time
from pathlib import Path

servers = {
    'bin/zircon': ['--port', '{port}', '--root', '{root}'],
    'caddy': ['file-server', '--listen', '127.0.0.1:{port}', '--root', '{root}'],
    'static-web-server': ['--host', '127.0.0.1', '--port', '{port}', '--root', '{root}'],
    'miniserve': ['--interfaces', '127.0.0.1', '--port', '{port}', '{root}'],
}

with tempfile.TemporaryDirectory() as root:
    os.environ.update(XDG_CONFIG_HOME=root, XDG_DATA_HOME=root)
    fixture = Path(root, 'file.txt')
    fixture.write_bytes(bytes(range(256)) * 64)
    print(platform.platform(), platform.python_version())
    for binary, flags in servers.items():
        print(subprocess.check_output([binary, '--version'], text=True).splitlines()[0])
        with socket.socket() as probe:
            probe.bind(('127.0.0.1', 0))
            port = probe.getsockname()[1]
        command = [binary, *(f.format(port=port, root=root) for f in flags)]
        print(' '.join([binary, *flags]), flush=True)
        proc = subprocess.Popen(command, stdout=subprocess.DEVNULL)
        try:
            for _ in range(100):
                if proc.poll() is not None:
                    raise SystemExit(f'{binary} failed to start')
                try:
                    with socket.create_connection(('127.0.0.1', port), timeout=1):
                        break
                except ConnectionRefusedError:
                    time.sleep(.05)
            output = subprocess.check_output([sys.executable, 'bench/verified.py', '--fixture',
                                              str(port), fixture], text=True)
            runs = [json.loads(line) for line in output.splitlines()]
            print(output, 'median', round(statistics.median(r['rps'] for r in runs)))
        finally:
            proc.terminate()
            proc.wait(timeout=10)
