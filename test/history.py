import subprocess
import sys
import tempfile
from pathlib import Path


def cli(*args, success=True):
    p = subprocess.run(['bin/zircon', *args, '--root', root], capture_output=True, text=True)
    assert (p.returncode == 0) == success, p.stderr
    return p.stdout


with tempfile.TemporaryDirectory() as tmp:
    root = Path(tmp)/'site'
    root.mkdir()
    source = root/'index.html'
    source.write_text('first')
    root.chmod(0o755)
    source.chmod(0o640)
    (root/'empty').mkdir(mode=0o750)
    cli('snapshot','create','--name','one')
    cli('snapshot','create','--name','one',success=False)
    source.write_text('second')
    cli('snapshot','create','--name','two')
    assert 'index.html' in cli('snapshot','diff','one','two')
    assert 'two' in cli('snapshot','list')
    assert 'sha256' in cli('snapshot','info','one')
    cli('rollback','one','--dry-run')
    assert source.read_text() == 'second'
    cli('rollback','one')
    assert source.read_text() == 'first'
    assert root.stat().st_mode & 0o777 == 0o755
    assert source.stat().st_mode & 0o777 == 0o640
    assert (root/'empty').stat().st_mode & 0o777 == 0o750
    store = root.parent/'.zircon-site'
    assert (next(store.glob('recovery-*'))/'index.html').read_text() == 'second'
    for obj in (store/'objects').iterdir():
        obj.write_text('bad')
    cli('rollback','two',success=False)
    assert source.read_text() == 'first'
    cli('snapshot','prune','--keep','1','--dry-run')
    assert 'one' in cli('snapshot','list')
    cli('snapshot','prune','--keep','1',success=False)
    assert 'one' in cli('snapshot','list')
    (store/'one.json').write_text('{}')
    cli('rollback','one',success=False)
    assert source.read_text() == 'first'

# Terminate the restoring process on either side of the atomic commit.
# Bypass Python cleanup to exercise recovery from a real interrupted command.
interrupt = """
import os, sys
from argparse import Namespace
from pathlib import Path
sys.path.insert(0, 'tools')
import history
exchange = history.exchange
def stop(left, right):
    if sys.argv[2] == 'after':
        exchange(left, right)
    os._exit(77)
history.exchange = stop
history.run(Namespace(root=Path(sys.argv[1]), cmd='rollback', versions=['v1'], dry_run=False))
"""
for moment in ('before', 'after'):
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)/'site'
        root.mkdir()
        source = root/'index.html'
        source.write_text('saved')
        cli('snapshot', 'create', '--name', 'v1')
        source.write_text('current')
        assert subprocess.run([sys.executable, '-B', '-c', interrupt, root, moment]).returncode == 77
        recovery, = (root.parent/'.zircon-site').glob('recovery-*')
        assert source.read_text() == ('saved' if moment == 'after' else 'current')
        assert (recovery/'index.html').read_text() == ('current' if moment == 'after' else 'saved')
        cli('rollback', 'v1')
        assert source.read_text() == 'saved'
