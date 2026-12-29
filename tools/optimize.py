"""Build smaller HTTP content variants without changing the originals."""
import gzip
import json
import os
from pathlib import Path
import shutil
import stat
import subprocess
from tempfile import TemporaryDirectory
from typing import NamedTuple

EXTENSIONS = {'.html', '.htm', '.css', '.js', '.mjs', '.json', '.webmanifest',
              '.svg', '.xml', '.txt', '.wasm'}


def register(commands, byte_limit):
    parser = commands.add_parser('optimize', help='Precompress site files for HTTP delivery')
    parser.add_argument('root', type=Path)
    parser.add_argument('--format', choices=('auto', 'gzip', 'br', 'both'), default='auto',
                        help='Default: gzip and, if installed, the brotli command')
    parser.add_argument('--min-size', type=byte_limit, default=1024, metavar='SIZE',
                        help='Minimum original size in bytes, KiB, MiB or GiB (default: 1KiB)')
    parser.add_argument('--dry-run', action='store_true', help='Measure without changing the site')
    parser.add_argument('--json', action='store_true', help='Print machine-readable results')


class Stamp(NamedTuple):
    device: int
    inode: int
    size: int
    mtime: int
    ctime: int
    mode: int


def stamp(path):
    info = path.lstat()
    if not stat.S_ISREG(info.st_mode):
        raise ValueError(f'Expected a regular file: {path}')
    return Stamp(info.st_dev, info.st_ino, info.st_size, info.st_mtime_ns, info.st_ctime_ns, info.st_mode)


def variant(source, suffix, original, dry_run, brotli):
    target = source.with_name(source.name + suffix)
    existing = stamp(target) if os.path.lexists(target) else None
    if existing and existing.size and existing.mtime >= original.mtime:
        return 'current', existing.size
    with TemporaryDirectory(prefix='.zircon-', dir=None if dry_run else source.parent) as folder:
        staged = Path(folder) / 'encoded'
        with source.open('rb') as src, staged.open('xb') as dst:
            if suffix == '.gz':
                with gzip.GzipFile(filename='', mode='wb', fileobj=dst, compresslevel=6, mtime=0) as stream:
                    shutil.copyfileobj(src, stream)
            else:
                subprocess.run([brotli, '-q', '5', '-c'], stdin=src, stdout=dst, check=True)
        size = staged.stat().st_size
        if not size:
            raise ValueError(f'Empty compressor output for {source}')
        if size >= original.size:
            return 'skipped', original.size
        if not dry_run:
            if stamp(source) != original or (stamp(target) if os.path.lexists(target) else None) != existing:
                raise ValueError(f'Files changed during compression: {source}')
            # Keep the variant as fresh as its source even with future build timestamps.
            os.utime(staged, ns=(original.mtime, original.mtime))
            staged.chmod(staged.stat().st_mode & original.mode & 0o666)
            staged.replace(target)
        return ('updated' if existing else 'created'), size


def run(files, args):
    brotli = shutil.which('brotli')
    if args.format in ('br', 'both') and not brotli:
        raise ValueError('Install the brotli command or use --format gzip')
    formats = {}
    if args.format != 'br':
        formats['gzip'] = '.gz'
    if args.format != 'gzip' and brotli:
        formats['br'] = '.br'
    counts = dict(created=0, updated=0, current=0, skipped=0)
    total = transfer = eligible = 0
    for source in sorted(files.values()):
        if source.suffix.lower() not in EXTENSIONS:
            continue
        original = stamp(source)
        if original.size < args.min_size:
            continue
        eligible += 1
        total += original.size
        best = original.size
        for suffix in formats.values():
            action, size = variant(source, suffix, original, args.dry_run, brotli)
            counts[action] += 1
            best = min(best, size)
        transfer += best
    report = dict(dry_run=args.dry_run, formats=list(formats), files=eligible,
                  bytes=total, transfer_bytes=transfer, saved_bytes=total-transfer, **counts)
    if args.json:
        print(json.dumps(report))
    else:
        print('Zircon Optimize' + (' (dry run)' if args.dry_run else ''),
              f"{eligible} files   {', '.join(formats)}", sep='   ')
        print('Variants   ' + '   '.join(f'{count} {action}' for action, count in counts.items()))
        print(f'{total} original bytes, {transfer} best-case transfer bytes, {total-transfer} bytes saved')
    return 0
