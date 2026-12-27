"""Private sibling history for trusted, quiescent static trees."""
import ctypes
from contextlib import contextmanager
import fcntl
import hashlib
import json
import os
import re
import shutil
import stat
import sys
import tempfile
import time
from pathlib import Path


def digest(path):
    h = hashlib.sha256()
    with path.open('rb') as src:
        for block in iter(lambda: src.read(131072), b''):
            h.update(block)
    return h.hexdigest()


def sync(path):
    fd = os.open(path, os.O_RDONLY | os.O_NOFOLLOW)
    try:
        os.fsync(fd)
    finally:
        os.close(fd)


def exchange(left, right):
    libc = ctypes.CDLL(None, use_errno=True)
    a, b = os.fsencode(left), os.fsencode(right)
    if sys.platform == 'darwin':
        rc = libc.renamex_np(a, b, 2)
    elif hasattr(libc, 'renameat2'):
        rc = libc.renameat2(-100, a, -100, b, 2)
    else:
        raise ValueError('Atomic directory exchange unavailable')
    if rc:
        raise OSError(ctypes.get_errno(), 'Atomic directory exchange failed')


def register(commands):
    for cmd in ('snapshot', 'rollback'):
        parser = commands.add_parser(cmd)
        if cmd == 'snapshot':
            parser.add_argument('action', choices=['create', 'list', 'info', 'diff', 'prune'])
            parser.add_argument('--name')
            parser.add_argument('--keep', type=int)
        parser.add_argument('versions', nargs='*')
        parser.add_argument('--root', type=Path, default=Path.cwd())
        parser.add_argument('--dry-run', action='store_true')


def run(args):
    root = args.root.resolve(strict=True)
    if root == root.parent or args.root.is_symlink() or not root.is_dir():
        raise ValueError('Expected a non-root site directory')
    action = args.action if args.cmd == 'snapshot' else 'rollback'
    if len(args.versions) != {'diff': 2, 'rollback': 1, 'info': 1}.get(action, 0):
        raise ValueError('Unexpected number of version names')
    if getattr(args, 'name', None) and action != 'create':
        raise ValueError('--name requires create')
    if getattr(args, 'keep', None) is not None and action != 'prune':
        raise ValueError('--keep requires prune')
    name = getattr(args, 'name', None) or str(time.time_ns())
    for v in [name, *args.versions]:
        if not re.fullmatch('[a-zA-Z0-9][a-zA-Z0-9._-]{0,99}', v):
            raise ValueError('Invalid version name')
    store = root.parent / ('.zircon-' + root.name)
    if not args.dry_run:
        store.mkdir(mode=0o700, exist_ok=True)
    if store.exists() or store.is_symlink():
        st = store.lstat()
        if not stat.S_ISDIR(st.st_mode) or st.st_uid != os.getuid() or st.st_mode & 0o077:
            raise ValueError('Expected private history directory')
    with directory_lock(store if store.exists() else root.parent):
        operate(root, store, name, action, args)


@contextmanager
def directory_lock(path):
    fd = os.open(path, os.O_RDONLY | os.O_DIRECTORY | os.O_NOFOLLOW)
    try:
        fcntl.flock(fd, fcntl.LOCK_EX)
        yield
    finally:
        os.close(fd)


def operate(root, store, name, action, args):
    objects = store/'objects'
    def load(v):
        doc = json.loads((store/(v+'.json')).read_text())
        checksum = doc.pop('checksum')
        if hashlib.sha256(json.dumps(doc, sort_keys=True).encode()).hexdigest() != checksum:
            raise ValueError('Invalid manifest checksum: ' + v)
        for rel, item in doc['files'].items():
            if not rel or rel == '.' or Path(rel).is_absolute() or '..' in Path(rel).parts or str(Path(rel)) != rel:
                raise ValueError('Invalid manifest path')
            if item is not None and not re.fullmatch('[a-f0-9]{64}', item['sha256']):
                raise ValueError('Invalid object id')
        return doc

    versions = sorted(store.glob('*.json'), key=lambda p: p.stat().st_mtime_ns, reverse=True)
    if action == 'create':
        manifest = store/(name+'.json')
        if manifest.exists():
            raise ValueError('Snapshot already exists')
        if not args.dry_run:
            objects.mkdir(exist_ok=True)
        files = {}
        modes = {".": root.stat().st_mode & 0o777}
        def fail(error):
            raise error
        for base, dirs, names in os.walk(root, onerror=fail):
            for leaf in sorted(dirs + names):
                path = Path(base)/leaf
                rel = str(path.relative_to(root))
                st = path.lstat()
                modes[rel] = st.st_mode & 0o777
                if stat.S_ISDIR(st.st_mode):
                    files[rel] = None
                    continue
                if not stat.S_ISREG(st.st_mode):
                    raise ValueError('Refusing special file or link: ' + rel)
                key = digest(path)
                files[rel] = dict(sha256=key, size=st.st_size, mtime=st.st_mtime_ns)
                obj = objects/key
                if obj.exists():
                    if digest(obj) != key:
                        raise ValueError('Corrupt stored object: ' + key)
                elif not args.dry_run:
                    with tempfile.TemporaryDirectory(dir=store) as tmp:
                        copy = Path(tmp)/'data'
                        shutil.copyfile(path, copy)
                        if digest(copy) != key:
                            raise ValueError('Changed during copy: ' + rel)
                        sync(copy)
                        os.replace(copy, obj)
        if not args.dry_run:
            with tempfile.TemporaryDirectory(dir=store) as tmp:
                path = Path(tmp)/'manifest'
                sync(objects)
                doc = dict(created=time.time_ns(), files=files, modes=modes)
                doc['checksum'] = hashlib.sha256(json.dumps(doc, sort_keys=True).encode()).hexdigest()
                path.write_text(json.dumps(doc, sort_keys=True))
                sync(path)
                os.link(path, manifest)
                sync(store)
                sync(root.parent)
        print(name, len(files), 'entries')
    elif action in ('list', 'prune'):
        keep = args.keep
        if action == 'prune' and (not keep or keep < 1):
            raise ValueError('Specify --keep N >= 1')
        retained = set()
        remove = []
        for i, path in enumerate(versions):
            doc = load(path.stem)
            if action == 'prune' and i >= keep:
                print('Remove', path.stem)
                remove.append(path)
            else:
                print(path.stem, doc['created'], len(doc['files']), 'entries')
                retained.update(f['sha256'] for f in doc['files'].values() if f)
        blobs = list(objects.glob('*'))
        print(sum(p.stat().st_size for p in blobs), 'stored object bytes before pruning')
        if action == 'prune' and not args.dry_run:
            for key in retained:
                if digest(objects/key) != key:
                    raise ValueError('Cannot prune with corrupt retained objects')
            for path in remove:
                path.unlink()
            sync(store)
            for path in blobs:
                if re.fullmatch('[a-f0-9]{64}', path.name) and path.name not in retained:
                    path.unlink()
    elif action == 'info':
        print(json.dumps(load(args.versions[0]), indent=2))
    elif action == 'diff':
        first, second = (load(v) for v in args.versions)
        a, b = first['files'], second['files']
        if first['modes']['.'] != second['modes']['.']:
            print('M .')
        for rel in sorted(a.keys() | b.keys()):
            if rel not in a or rel not in b or a[rel] != b[rel] or first['modes'][rel] != second['modes'][rel]:
                print('+' if rel not in a else '-' if rel not in b else 'M', rel)
    else:
        doc = load(args.versions[0])
        files = doc['files']
        modes = doc['modes']
        # Never auto-delete this directory. After the swap it owns the original tree.
        for rel, item in files.items():
            if item and digest(objects/item['sha256']) != item['sha256']:
                raise ValueError('Integrity check failed: ' + rel)
        stage = None if args.dry_run else Path(tempfile.mkdtemp(prefix='recovery-', dir=store))
        for rel, item in files.items():
            if item is None:
                if stage:
                    (stage/rel).mkdir(parents=True, exist_ok=True)
                continue
            obj = objects/item['sha256']
            if stage:
                dest = stage/rel
                dest.parent.mkdir(parents=True, exist_ok=True)
                shutil.copyfile(obj, dest)
                if digest(dest) != item['sha256']:
                    raise ValueError('Copy verification failed: ' + rel)
                os.utime(dest, ns=(item['mtime'], item['mtime']))
                dest.chmod(modes[rel] & 0o777)
                sync(dest)
        if stage:
            for rel in sorted((r for r in files if files[r] is None), key=len, reverse=True):
                (stage/rel).chmod(modes[rel] & 0o777)
                sync(stage/rel)
            stage.chmod(modes['.'] & 0o777)
            sync(stage)
            sync(store)
            print('Previous tree after exchange:', stage, flush=True)
            exchange(root, stage)
            sync(store)
            sync(root.parent)
            print('Reload or restart running servers to reopen the site root.')
        else:
            print('Verified', len(files), 'entries')
