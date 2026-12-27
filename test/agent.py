"""Exercise the public JSON Lines contract using only the standard library."""
import json
import os
from pathlib import Path
import select
import socket
import subprocess
import tempfile
from contextlib import contextmanager
from http.client import HTTPConnection
from urllib.parse import urlsplit

binary = Path(os.getenv('ZIRCON_BIN', 'bin/zircon')).resolve()


def invoke(*args, ok=False):
    p = subprocess.run([binary, 'agent', *args], stdin=subprocess.DEVNULL,
                       capture_output=True, text=True, timeout=6)
    assert p.returncode == (0 if ok else 1), (args, p.stderr)
    event = json.loads(p.stdout)
    assert event['schema'] == 1
    if not ok:
        assert event['event'] == 'error'
    return event


def get(url, path):
    address = urlsplit(url)
    c = HTTPConnection(address.hostname, address.port, timeout=3)
    try:
        c.request('GET', path)
        r = c.getresponse()
        assert r.status == 200
        return r.read()
    finally:
        c.close()


@contextmanager
def preview(*args, pipe=True):
    proc = subprocess.Popen([binary, 'agent', *args], text=True, stdout=subprocess.PIPE,
                            stdin=subprocess.PIPE if pipe else subprocess.DEVNULL)
    try:
        assert select.select([proc.stdout], [], [], 6)[0], 'startup timeout'
        ready = json.loads(proc.stdout.readline())
        assert ready['schema'] == 1 and ready['event'] == 'ready'
        assert ready['pid'] == proc.pid and ready['stdin_pipe'] == pipe
        assert ready['reload'] and ready['health']
        assert urlsplit(ready['url']).port == ready['port'] > 0
        assert get(ready['url'], '/readyz') == b'ok\n'
        yield ready
    finally:
        if pipe:
            proc.stdin.close()
        elif proc.poll() is None:
            proc.terminate()
        try:
            proc.wait(timeout=9)
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.wait()
            raise
        remaining = proc.stdout.read()
        proc.stdout.close()
        assert proc.returncode == 0 and json.loads(remaining) == {
            'event': 'stopped', 'code': 'ok', 'schema': 1}


assert invoke('--describe', ok=True)['event'] == 'capabilities'
with tempfile.TemporaryDirectory() as tmp:
    parent = Path(tmp)
    root = parent/'quoted "site"'
    root.mkdir()
    (root/'index.html').write_text('one')
    assert invoke('--check', root, ok=True)['event'] == 'valid'
    assert invoke('--check', root, '--bind', '::')['event'] == 'error'
    (root/'_redirects').write_text('/readyz /other 302\n')
    for flags in [[], [parent/'missing'], [root, '--bind', '0.0.0.0'], [root, '--bind', '::'],
                  [root, '--open'], [root, '--inspect'], [root, '--qr'], [root, '--platform-info']]:
        assert invoke(*flags)['code'] == 'invalid_config'
    with socket.socket() as busy:
        busy.bind(('127.0.0.1', 0))
        busy.listen()
        port = str(busy.getsockname()[1])
        assert invoke('--check', root, '--port', port, ok=True)['event'] == 'valid'
        assert invoke(root, '--port', port)['code'] == 'server_failed'
    with preview(root, '--json-log') as first:
        assert first['workers'] == 1 and first['url'].startswith('http://127.0.0.1:')
        with preview(root, '--workers', '2', '--bind', '::1', '--live') as other:
            assert other['workers'] == 2 and other['url'].startswith('http://[::1]:')
            assert other['pid'] != first['pid'] and other['live']
            assert b'/__zircon/live.js' in get(other['url'], '/')
        assert not first['live'] and get(first['url'], '/') == b'one'
    config = parent/'zircon.conf'
    config.write_text(f'root={root}\n')
    with preview('--config', config, pipe=False) as server:
        config.write_text(f'root={root}\nbind=0.0.0.0\n')
        cmd = [binary, 'reload', str(server['pid'])]
        assert subprocess.run(cmd, timeout=12).returncode == 1
        assert get(server['url'], '/') == b'one'
        (parent/'index.html').write_text('two')
        config.write_text(f'root={parent}\n')
        subprocess.run(cmd, check=True, timeout=12)
        assert get(server['url'], '/') == b'two'
