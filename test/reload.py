"""Verify acknowledged local reload without guessing a process ID."""
from contextlib import contextmanager
from pathlib import Path
from urllib.request import urlopen
import os
import subprocess
import tempfile

binary = Path(os.getenv('ZIRCON_BIN','bin/zircon')).resolve()


@contextmanager
def serve(directory, flags):
    proc = subprocess.Popen([binary, '--config', 'zircon.conf', '--port', 'auto', *flags],
                            cwd=directory, stdout=subprocess.PIPE, text=True)
    try:
        url = proc.stdout.readline().split()[1]
        yield proc, url
    finally:
        proc.terminate()
        assert proc.wait(timeout=8) == 0


def reload_at(directory, *args, ok=True):
    p = subprocess.run([binary, 'reload', *args], cwd=directory, capture_output=True,
                       text=True, timeout=12)
    assert p.returncode == (0 if ok else 1), (p.stdout, p.stderr)
    return p.stdout if ok else p.stderr


def body(url):
    with urlopen(url, timeout=3) as response:
        return response.read()


with tempfile.TemporaryDirectory() as tmp:
    cwd = Path(tmp)
    conf = cwd/'zircon.conf'
    for sub in ('a','b'):
        (cwd/sub).mkdir()
        (cwd/sub/'index.html').write_text(sub)
    reload_at(cwd, ok=False)
    for flags in ([], ['--workers','2']):
        conf.write_text('root=a\n')
        with serve(cwd, flags) as (proc, url):
            assert body(url) == b'a'
            conf.write_text('root=missing\n')
            assert 'rejected' in reload_at(cwd, ok=False)
            assert body(url) == b'a'
            conf.unlink()
            os.mkfifo(conf)
            assert 'rejected' in reload_at(cwd, ok=False)
            assert body(url) == b'a'
            conf.unlink()
            conf.write_text('root=b\n')
            assert 'reloaded' in reload_at(cwd)
            assert body(url) == b'b'
            with serve(cwd, flags) as (_, second):
                conf.write_text('root=a\n')
                assert 'Multiple' in reload_at(cwd, ok=False)
                assert body(url) == body(second) == b'b'
                reload_at(cwd/'a', str(proc.pid))
                assert body(url) == b'a' and body(second) == b'b'
        reload_at(cwd, str(proc.pid), ok=False)
