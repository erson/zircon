"""Check precompression, repeat runs and delivery from a private preview."""
import gzip
from http.client import HTTPConnection
import json
import os
from pathlib import Path
import select
import shutil
import subprocess as sp
import sys
from tempfile import TemporaryDirectory
from urllib.parse import urlsplit

cli = Path('bin/zircon').resolve()
brotli = shutil.which('brotli')


def optimize(*flags, env=None, ok=True):
    result = sp.run([cli, 'optimize', site, '--json', *flags], capture_output=True, env=env, timeout=10)
    assert (result.returncode == 0) == ok, (result.stdout, result.stderr)
    return json.loads(result.stdout)


def serve():
    sp.run([cli, 'agent', '--check', site], check=True, capture_output=True)
    with sp.Popen([cli, 'agent', site], stdin=sp.PIPE, stdout=sp.PIPE, text=True) as child:
        try:
            assert select.select([child.stdout], [], [], 8)[0]
            ready = json.loads(child.stdout.readline())
            assert ready['schema'] == 1 and ready['event'] == 'ready' and ready['pid'] == child.pid
            address = urlsplit(ready['url'])
            client = HTTPConnection(address.hostname, address.port, timeout=5)
            try:
                for encoding, expected in variants.items():
                    headers = {'Accept-Encoding': encoding}
                    for method in ('GET', 'HEAD'):
                        client.request(method, '/', headers=headers)
                        response = client.getresponse()
                        assert response.status == 200 and response.getheader('Content-Encoding') == encoding
                        assert int(response.getheader('Content-Length')) == expected.stat().st_size
                        assert response.read() == (expected.read_bytes() if method == 'GET' else b'')
                    client.request('GET', '/', headers={**headers, 'If-None-Match': response.getheader('ETag')})
                    cached = client.getresponse()
                    assert cached.status == 304 and not cached.read()
            finally:
                client.close()
        finally:
            child.stdin.close()
            try:
                assert child.wait(8) == 0
            except sp.TimeoutExpired:
                child.kill()
                raise


with TemporaryDirectory() as tmp:
    base = Path(tmp)
    site = base / 'public'
    site.mkdir()
    index = site / 'index.html'
    index.write_bytes(b'hello world ' * 1024)
    (site / 'small.css').write_text('x')
    (site / 'photo.png').write_bytes(b'x' * 4096)
    variants = {'gzip': site / 'index.html.gz'}
    if brotli:
        variants['br'] = site / 'index.html.br'
    else:
        print('Skipping Brotli delivery test. No brotli command.')
    dry = optimize('--dry-run')
    assert dry['dry_run'] and dry['files'] == 1 and dry['created'] == len(variants)
    assert len(list(site.iterdir())) == 3
    first = optimize()
    assert first == dict(dry, dry_run=False)
    assert first['transfer_bytes'] == min(path.stat().st_size for path in variants.values())
    assert first['saved_bytes'] == index.stat().st_size - first['transfer_bytes']
    assert index.read_bytes() == b'hello world ' * 1024
    stamps = [path.stat().st_mtime_ns for path in variants.values()]
    assert optimize()['current'] == len(variants)
    assert [path.stat().st_mtime_ns for path in variants.values()] == stamps
    index.write_bytes(b'new content ' * 1024)
    for path in variants.values():
        os.utime(path, (1, 1))
    assert optimize()['updated'] == len(variants)
    assert gzip.decompress(variants['gzip'].read_bytes()) == index.read_bytes()
    if brotli:
        assert sp.check_output([brotli, '-dc', variants['br']]) == index.read_bytes()
    serve()
    assert optimize('--format', 'gzip', '--min-size', '1B')['skipped'] == 1
    assert not (site / 'small.css.gz').exists()
    tools = base / 'tools'
    tools.mkdir()
    (tools / 'python3').symlink_to(sys.executable)
    env = dict(os.environ, PATH=str(tools))
    assert optimize(env=env)['formats'] == ['gzip']
    assert 'brotli' in optimize('--format', 'both', env=env, ok=False)['errors'][0]
    # A failed encoder must leave the old variant in place and clean up staging.
    (tools / 'brotli').symlink_to(shutil.which('false'))
    br = site / 'index.html.br'
    br.write_bytes(b'old')
    os.utime(br, (1, 1))
    snapshot = set(site.iterdir())
    optimize('--format', 'br', env=env, ok=False)
    assert br.read_bytes() == b'old' and set(site.iterdir()) == snapshot
    variants['gzip'].unlink()
    variants['gzip'].symlink_to(index)
    assert 'symbolic' in optimize(ok=False)['errors'][0]
    assert index.read_bytes() == b'new content ' * 1024
