"""Offline commands for Zircon. No network access required."""
import argparse
import platform
import tarfile
import json
import hashlib
import gzip
import re
import os
import stat
import subprocess
import sys
import time
import zlib
from collections import Counter
from html.parser import HTMLParser
from html import escape
from pathlib import Path
from tempfile import TemporaryDirectory
from urllib.parse import urljoin, urlsplit

ASSETS = set("html htm css js mjs wasm webmanifest txt ico png jpg jpeg gif webp svg woff woff2 ttf eot json xml pdf zip".split())
TOOLS = Path(__file__).resolve().parent


CONTROL_FILES = {'_headers', '_redirects'}
SIGNATURES = {
    b'\x89PNG\r\n\x1a\n': 'png', b'\xff\xd8\xff': 'jpeg',
    b'GIF87a': 'gif', b'GIF89a': 'gif', b'%PDF-': 'pdf',
    b'wOFF': 'woff', b'wOF2': 'woff2', b'PK\x03\x04': 'zip',
}


def gzip_matches(path, original):
    """Stop at the first mismatch, including excess decompressed bytes."""
    # gzip.GzipFile accepts a missing first member as an empty stream.
    if not path.stat().st_size:
        return False
    try:
        with gzip.open(path, 'rb') as encoded, original.open('rb') as source:
            while chunk := source.read(65536):
                if encoded.read(len(chunk)) != chunk:
                    return False
            return not encoded.read(1)
    except (gzip.BadGzipFile, EOFError, zlib.error):
        return False


# Restrict CSS checks to literal URLs. Skip comments, escaped values and
# generated content rather than guessing what a CSS preprocessor evaluates.
CSS = re.compile(r'''/\*.*?\*/|"(?:\\.|[^"\\])*"|'(?:\\.|[^'\\])*'|
    (?:\burl\(\s*|@import\s+)
    (?:"(?P<double>[^"\\]+)"|'(?P<single>[^'\\]+)'|(?P<bare>[^()\s'"\\]+)\s*\))''',
    re.IGNORECASE | re.DOTALL | re.VERBOSE)


def css_links(text):
    line, start = 1, 0
    for match in CSS.finditer(text):
        line += text.count('\n', start, match.start())
        start = match.start()
        if match.lastgroup:
            value = match[match.lastgroup]
            if not value.startswith('#'):
                yield line, value


class Links(HTMLParser):
    def __init__(self):
        super().__init__()
        self.urls = []
        self.features = set()
        self.missing_alt = []
        self.base = None
        self.in_title = False

    def handle_data(self, data):
        if self.in_title and data.strip():
            self.features.add('title')

    def handle_endtag(self, tag):
        if tag == 'title':
            self.in_title = False

    def handle_starttag(self, tag, attrs):
        values = dict(attrs)
        if tag == 'html' and values.get('lang'):
            self.features.add('lang')
        if tag == 'meta' and (values.get('content') or '').strip():
            feature = (values.get('name') or values.get('property') or '').lower()
            if feature in ('viewport', 'description', 'og:title', 'og:image', 'og:description'):
                self.features.add(feature)
        if tag == 'img' and 'alt' not in values and values.get('role') not in ('none', 'presentation') and values.get('aria-hidden') != 'true':
            self.missing_alt.append(self.getpos()[0])
        if tag == 'title':
            self.in_title = True
        if tag == 'link' and 'icon' in (values.get('rel') or '').split():
            self.features.add('favicon')
        for name, value in attrs:
            if tag == 'base' and name == 'href' and self.base is None:
                self.base = value
            elif value and name == 'srcset' and 'data:' not in value.lower():
                for item in value.split(','):
                    if item.strip():
                        self.urls.append((self.getpos()[0], item.split()[0]))
            elif value and name in ('href', 'src', 'poster') and not value.startswith('#'):
                self.urls.append((self.getpos()[0], value))


def inventory(root):
    files, errors = {}, []
    def fail(error):
        raise error
    for folder, dirs, names in os.walk(root, onerror=fail):
        for name in sorted(dirs + names):
            path = Path(folder) / name
            rel = path.relative_to(root).as_posix()
            if path.is_symlink() or name.startswith('.') or '..' in name or '\\' in name:
                errors.append(f'Hidden, unsafe or symbolic path: {rel}')
                if name in dirs:
                    dirs.remove(name)
            elif name in names:
                if not path.is_file():
                    errors.append(f'Not a regular file: {rel}')
                else:
                    files[rel] = path
    return files, errors


def byte_limit(value):
    match = re.fullmatch(r'([0-9]+)(B|KiB|MiB|GiB)?', value, re.IGNORECASE)
    if not match:
        raise argparse.ArgumentTypeError('Use a whole number of bytes or a size such as 512KiB or 2MiB')
    unit = (match[2] or 'B').lower()
    return int(match[1]) * 1024 ** ('b', 'kib', 'mib', 'gib').index(unit)


DOCTOR_METRICS = ('bytes', 'estimated_compressed_bytes', 'files', 'valid_links', 'broken_links')


def compare_reports(current, path):
    if not path.is_file():
        raise ValueError(f'Expected a Doctor JSON report file: {path}')
    try:
        previous = json.loads(path.read_text(encoding='utf-8'))
    except (ValueError, RecursionError) as error:
        raise ValueError(f'Invalid Doctor JSON report: {path}') from error
    if not isinstance(previous, dict):
        raise ValueError(f'Expected a Doctor report object: {path}')
    delta = {}
    for key in DOCTOR_METRICS:
        if type(previous.get(key)) is not int or previous[key] < 0:
            raise ValueError(f'Invalid or missing {key} in Doctor report: {path}')
        delta[key] = current[key] - previous[key]
    comparison = {'delta': delta, 'new': {}, 'resolved': {}}
    for key in ('errors', 'warnings'):
        entries = previous.get(key)
        if not isinstance(entries, list) or not all(isinstance(s, str) for s in entries):
            raise ValueError(f'Invalid or missing {key} in Doctor report: {path}')
        # A repeated URL on the same line can produce identical findings.
        before, after = Counter(entries), Counter(current[key])
        comparison['new'][key] = list((after - before).elements())
        comparison['resolved'][key] = list((before - after).elements())
    return comparison


def comparison_summary(comparison):
    for key, change in comparison['delta'].items():
        yield f"{key.replace('_', ' ').capitalize()}: {change:+d}"
    for group in ('new', 'resolved'):
        for key, messages in comparison[group].items():
            yield f'{group.capitalize()} {key}: {len(messages)}'
            for message in messages:
                yield '  ' + (message if message.isprintable() else repr(message))


def doctor(files, errors, args):
    total = compressed = links = broken = 0
    warnings, seen = [], {}
    budgets = []
    largest_size, largest_path = 0, None

    def check_budget(metric, actual, limit, path=None):
        if limit is None:
            return
        item = dict(metric=metric, bytes=actual, limit=limit, exceeded=actual > limit)
        if path is not None:
            item['path'] = path
        budgets.append(item)

    referenced = {'favicon.ico'}
    dynamic = any(name.lower().endswith('.js') for name in files)
    invalid_gzip = set()
    for name, path in files.items():
        if name.endswith('.gz') and name[:-3] in files and not gzip_matches(path, files[name[:-3]]):
            errors.append(f'Invalid gzip content: {name}')
            invalid_gzip.add(name)
    if 'index.html' not in files:
        errors.append('Missing index.html')
    for name, path in sorted(files.items()):
        suffix = path.suffix.lower()[1:]
        size = path.stat().st_size
        if suffix in ('gz', 'br') and name[:-3] in files:
            if path.stat().st_mtime_ns < files[name[:-3]].stat().st_mtime_ns:
                warnings.append(f'Stale compression: {name}')
            continue
        if name in CONTROL_FILES:
            continue
        total += size
        if args.max_file_bytes is not None:
            if largest_path is None or size > largest_size:
                largest_size, largest_path = size, name
            if size > args.max_file_bytes:
                check_budget('file', size, args.max_file_bytes, name)
        if path.name.lower() in ('package.json', 'package-lock.json', 'zircon.conf') or suffix in ('key', 'pem', 'map', 'bak', 'sql'):
            warnings.append(f'Review private or development file: {name}')
        if suffix not in ASSETS:
            warnings.append(f'Unsupported MIME extension: {name}')
        if size:
            h = hashlib.sha256()
            with path.open('rb') as src:
                for block in iter(lambda: src.read(131072), b''):
                    h.update(block)
            with path.open('rb') as header:
                magic = header.read(12)
            actual = next((ext for sig, ext in SIGNATURES.items() if magic.startswith(sig)), None)
            if magic.startswith(b'RIFF') and magic[8:] == b'WEBP':
                actual = 'webp'
            if actual and actual != ('jpeg' if suffix == 'jpg' else suffix):
                warnings.append(f'MIME mismatch: {name} looks like {actual}')
            other = seen.setdefault(h.digest(), name)
            if other != name:
                warnings.append(f'Duplicate asset: {name} matches {other}')
        if suffix in ('jpg', 'jpeg', 'webp', 'png', 'gif') and size > 1024 * 1024:
            warnings.append(f'Large image (>1 MiB): {name}')
        if suffix in ('js', 'css') and size > 256 * 1024:
            warnings.append(f'Large bundle (>256 KiB): {name}')
            if not re.search(r'[.-][0-9a-fA-F]{8,}\.', name):
                warnings.append(f'Consider fingerprinting for immutable caching: {name}')
        estimate = size
        if suffix in ('html', 'htm', 'js', 'css', 'json', 'svg', 'txt', 'xml') and size >= 1024:
            variants = [files[name+s] for s in ('.gz', '.br') if name+s in files and name+s not in invalid_gzip]
            fresh = [v.stat().st_size for v in variants if v.stat().st_mtime_ns >= path.stat().st_mtime_ns]
            if fresh:
                estimate = min(size, *fresh)
            else:
                compressor = zlib.compressobj(wbits=31)
                with path.open('rb') as src:
                    count = sum(len(compressor.compress(b)) for b in iter(lambda: src.read(131072), b''))
                estimate = min(size, count + len(compressor.flush()))
                if estimate < size:
                    warnings.append(f'Missing fresh compression: {name} (save {size-estimate} bytes with gzip)')
        compressed += estimate
        if suffix == 'css':
            urls = css_links(path.read_text(encoding='utf-8', errors='replace'))
            base_href = ''
        elif suffix in ('html', 'htm'):
            parser = Links()
            parser.feed(path.read_text(encoding='utf-8', errors='replace'))
            parser.close()
            for line in parser.missing_alt:
                warnings.append(f'Missing image alt attribute: {name}:{line}')
            for feature in ('title', 'lang', 'viewport', 'favicon', 'description', 'og:title', 'og:image', 'og:description'):
                if feature not in parser.features and not (feature == 'favicon' and 'favicon.ico' in files):
                    warnings.append(f'Missing {feature}: {name}')
            urls, base_href = parser.urls, parser.base or ''
        else:
            continue
        for line, url in urls:
            try:
                base = urljoin('/'+name, base_href)
                target = urlsplit(urljoin(base, url))
            except ValueError:
                errors.append(f'Invalid URL in {name}:{line}: {url}')
                continue
            if target.scheme or target.netloc:
                continue
            dest = target.path.lstrip('/')
            if not dest or dest.endswith('/'):
                dest += 'index.html'
            elif not Path(dest).suffix and dest + '.html' in files:
                dest += '.html'
            elif not Path(dest).suffix and dest + '/index.html' in files:
                dest += '/index.html'
            if not dest.isascii() or " " in dest or dest not in files or Path(dest).suffix.lower()[1:] not in ASSETS:
                broken += 1
                errors.append(f'Broken link in {name}:{line}: {url}')
            else:
                links += 1
                referenced.add(dest)
    if not dynamic:
        for name in sorted(files.keys() - referenced):
            if Path(name).suffix.lower() in ('.css', '.png', '.jpg', '.jpeg', '.gif', '.webp', '.woff', '.woff2'):
                warnings.append(f'No static reference found, verify usage: {name}')
    report = dict(files=len(files), valid_links=links, broken_links=broken,
                  bytes=total, estimated_compressed_bytes=compressed,
                  errors=errors, warnings=warnings)
    changes = []
    if args.compare:
        report['comparison'] = compare_reports(report, args.compare)
        changes = list(comparison_summary(report['comparison']))
    # List every oversized file, or the largest file if they all fit.
    if not budgets:
        check_budget('file', largest_size, args.max_file_bytes, largest_path)
    check_budget('total', total, args.max_bytes)
    check_budget('estimated_compressed', compressed, args.max_compressed_bytes)
    if budgets:
        report['budgets'] = budgets
    budget_lines = []
    for item in budgets:
        status = 'Exceeded' if item['exceeded'] else 'OK'
        label = item.get('path', item['metric'].replace('_', ' '))
        budget_lines.append(f"{status} — {label}: {item['bytes']} bytes (limit {item['limit']})")
    if args.report:
        folder = args.report.resolve()
        if folder == args.root.resolve() or args.root.resolve() in folder.parents:
            raise ValueError('Choose a report directory outside the public site')
        if args.compare and args.compare.resolve() in (folder/'zircon.json', folder/'zircon.html'):
            raise ValueError('Choose a different report directory to preserve the comparison file')
        folder.mkdir(parents=True, exist_ok=True)
        findings = ''.join(f'<h2>{key.title()} ({len(report[key])})</h2><ul>' +
                           ''.join(f'<li>{escape(item)}</li>' for item in report[key]) + '</ul>'
                           for key in ('errors', 'warnings'))
        if budget_lines:
            findings = ('<h2>Size budgets</h2><ul>' +
                        ''.join(f'<li>{escape(line)}</li>' for line in budget_lines) + '</ul>' + findings)
        if changes:
            findings = ('<h2>Changes since previous report</h2><ul>' +
                        ''.join(f'<li>{escape(line)}</li>' for line in changes) + '</ul>' + findings)
        page = ('<!doctype html><html lang="en"><meta charset="utf-8">'
                '<meta name="viewport" content="width=device-width,initial-scale=1">'
                '<title>Zircon Doctor</title><style>body{max-width:54rem;margin:5% auto;'
                'padding:1rem;font:1rem/1.6 system-ui;color:#073b32;overflow-wrap:anywhere}'
                'li{border-top:1px solid #bdccc4;padding:.5rem}</style><h1>Zircon Doctor</h1>'
                f'<p>{len(files)} files · {links} valid links · {broken} broken · '
                f'{total-compressed} bytes estimated savings</p>{findings}</html>')
        for ext, content in [('html', page), ('json', json.dumps(report, indent=2))]:
            with TemporaryDirectory(dir=folder) as tmp:
                staged = Path(tmp) / 'report'
                staged.write_text(content + '\n', encoding='utf-8')
                staged.replace(folder / f'zircon.{ext}')
        if not args.json:
            print(f'Reports: {folder}/zircon.html and zircon.json')
    if args.json:
        print(json.dumps(report))
    else:
        print(f'Zircon Doctor   {len(files)} files   {links} valid links   {broken} broken')
        for warning in warnings:
            print('!', warning)
        for error in errors:
            print('x', error, file=sys.stderr)
        print(f'{total} bytes, estimated compressed {compressed} bytes, savings {total-compressed} bytes')
        for line in budget_lines:
            print(line)
        if changes:
            print('Changes since previous report', *changes, sep='\n')
    return int(any(item['exceeded'] for item in budgets) or
               len(errors) > args.max_errors or (args.strict and bool(warnings)) or
               (args.max_warnings is not None and len(warnings) > args.max_warnings))


def site_sample(files, errors):
    stamps = {}
    for name, path in files.items():
        info = path.lstat()
        if not stat.S_ISREG(info.st_mode):
            return None  # Entry changed type after inventory. Retry next poll.
        stamps[name] = (info.st_ino, info.st_size, info.st_mtime_ns, info.st_ctime_ns)
    return stamps, sorted(errors)


def watch_doctor(args):
    """Poll metadata only. Wait for two matching samples after a change."""
    last = pending = None
    waiting = False
    status = 0
    if not args.json:
        print('Watching site files. Press Ctrl+C to stop.', file=sys.stderr)
    try:
        while True:
            if args.root.is_symlink():
                raise ValueError('Do not use a symbolic link as the watched site.')
            if not args.root.is_dir():
                if not waiting:
                    print('Waiting for the site directory to return...', file=sys.stderr)
                waiting = True
                pending = None
                time.sleep(0.5)
                continue
            try:
                files, errors = inventory(args.root)
                sample = site_sample(files, errors)
                stable_change = sample == pending and (waiting or sample != last)
                if sample is not None and (last is None or stable_change):
                    status = doctor(files, errors, args)
                    sys.stdout.flush()
                    last = sample
                    waiting = False
                pending = sample
            except (FileNotFoundError, NotADirectoryError) as error:
                # Build tools can replace files between inventory and inspection.
                if not error.filename or not Path(error.filename).absolute().is_relative_to(args.root.absolute()):
                    raise
                pending = None
            time.sleep(0.5)
    except KeyboardInterrupt:
        return status


def pack(files, args):
    output = args.o
    host = ({"Darwin": "macos", "Linux": "linux"}.get(platform.system(), "") + "-" +
            {"aarch64": "arm64", "x86_64": "x64"}.get(platform.machine(), platform.machine()))
    cross = args.target and args.target != host
    if cross and args.target != 'linux-x64':
        raise ValueError(f'{args.target} requires a native host. Cross-linking supports linux-x64.')
    if any(not re.fullmatch(r'[A-Za-z0-9][A-Za-z0-9 ._-]{0,63}', v) for v in (args.name, args.app_version)):
        raise ValueError('Use 1–64 letters, digits, spaces, periods, dashes or underscores for metadata')
    if args.root.resolve() in output.resolve().parents:
        raise ValueError('Choose an output outside the site')
    if 'index.html' not in files:
        raise ValueError('Missing index.html')
    output = output.absolute()
    if output.exists() or output.is_symlink():
        raise ValueError(f'Output already exists: {output}')
    with TemporaryDirectory(dir=output.parent) as tmp:
        stage = Path(tmp)
        with (stage/'data').open('wb') as blob, (stage/'assets.h').open('w') as table:
            for name, path in sorted(files.items()):
                base = name[:-3] if name.endswith(('.br', '.gz')) else name
                if name not in CONTROL_FILES and (base not in files or Path(base).suffix.lower()[1:] not in ASSETS):
                    raise ValueError(f'Unsupported asset: {name}')
                if not name.isascii() or not name.isprintable() or len(os.fsencode(base)) > 254 or any(c in name for c in '?# \t\r\n'):
                    raise ValueError(f'Unsupported URL path: {name}')
                if name != base and path.stat().st_mtime_ns < files[base].stat().st_mtime_ns:
                    raise ValueError(f'Stale compressed file: {name}')
                if name.endswith('.gz') and not gzip_matches(path, files[base]):
                    raise ValueError(f'Invalid gzip content: {name}')
                offset = blob.tell()
                compressor = zlib.compressobj()
                length = 0
                with path.open('rb') as src:
                    for block in iter(lambda: src.read(131072), b''):
                        length += len(block)
                        blob.write(compressor.compress(block))
                blob.write(compressor.flush())
                encoded = ''.join(f'\\{b:03o}' for b in os.fsencode(name))
                table.write(f'{{"{encoded}",{offset},{blob.tell()-offset},{length}}},\n')
        binary = stage/'app'
        (stage/'metadata.h').write_text(f'#define SITE_INFO "{args.name} {args.app_version}"\n')
        if cross:
            version = subprocess.check_output([TOOLS.parent/'zircon', '--version'], text=True).split()[1]
            with (stage/'input.tar').open('w+b') as stream, binary.open('xb') as out:
                with tarfile.open(fileobj=stream, mode='w') as archive:
                    for name in ('metadata.h', 'assets.h', 'data'):
                        archive.add(stage/name, arcname=name)
                stream.seek(0)
                subprocess.run(['docker', 'run', '--rm', '-i', '--platform', 'linux/amd64',
                                '--pull=never', '--network=none', f'zircon-pack:{version}'],
                               stdin=stream, stdout=out, check=True)
            binary.chmod(0o755)
        else:
            subprocess.run(['cc', '-O2', str(TOOLS/'packed.c'), '-I.', str(TOOLS/'libzircon.a'),
                            '-lpthread', '-lz', '-o', str(binary)], cwd=stage, check=True)
            subprocess.run([binary, '--verify'], stdout=subprocess.DEVNULL, check=True)
        os.link(binary, output)
    print(f'Packed {len(files)} files into {args.o}')


def main():
    parser = argparse.ArgumentParser(prog='zircon')
    commands = parser.add_subparsers(dest='cmd', required=True)
    for command in ('doctor', 'pack'):
        sub = commands.add_parser(command)
        sub.add_argument('root', type=Path)
        if command == 'doctor':
            sub.add_argument('--json', action='store_true', help='Print machine-readable findings')
            sub.add_argument('--watch', action='store_true',
                             help='Repeat checks when site files change. Use Ctrl+C to stop')
            sub.add_argument('--compare', type=Path, metavar='FILE',
                             help='Compare sizes, counts and findings with a previous Doctor JSON report')
            sub.add_argument('--report', nargs='?', const=Path('zircon-report'), type=Path,
                             metavar='DIR', help='Save HTML and JSON outside the site (default: zircon-report)')
            sub.add_argument('--max-bytes', type=byte_limit, metavar='SIZE',
                             help='Limit total original size (bytes, KiB, MiB or GiB)')
            sub.add_argument('--max-compressed-bytes', type=byte_limit, metavar='SIZE',
                             help='Limit estimated compressed size')
            sub.add_argument('--max-file-bytes', type=byte_limit, metavar='SIZE',
                             help='Limit each original file size')
            sub.add_argument('--max-warnings', type=int, help='Fail if the number of warnings exceeds this limit')
            sub.add_argument('--max-errors', default=0, type=int, help='Fail if the number of errors exceeds this limit (default: 0)')
            sub.add_argument('--strict', action='store_true', help='Fail on any warning or error')
        if command == 'pack':
            sub.add_argument('-o', required=True, type=Path, help='Write the executable outside the site directory')
            sub.add_argument('--target', choices=['macos-arm64','linux-x64','linux-arm64'],
                             help='Default: host. Cross-link Linux x64 with tools/pack-image.sh and Docker')
            sub.add_argument('--name', default='Zircon site', help='Label shown by the app with --about')
            sub.add_argument('--app-version', default='dev', help='Version shown by the app with --about')
    sys.path.insert(0, str(TOOLS))
    import optimize
    optimize.register(commands, byte_limit)
    import integrations
    integrations.register(commands)
    import sessions
    sessions.register(commands)
    import preview
    preview.register(commands)
    import history
    import benchmark
    benchmark.register(commands)
    history.register(commands)
    mcp = commands.add_parser('mcp', help='Serve tools over stdio for one site')
    mcp.add_argument('root', type=Path, help='Trusted public site directory')
    mcp.add_argument('--allow-rollback', action='store_true', help='Allow the rollback tool to replace the site when apply is true')
    args = parser.parse_args()
    if args.cmd == 'doctor':
        if args.max_errors < 0 or (args.max_warnings is not None and args.max_warnings < 0):
            parser.error('Use zero or a positive integer for each limit.')
        if args.strict:
            args.max_errors = 0
    if args.cmd == 'setup':
        if not args.dry_run:
            try:
                import mcp_server
            except ModuleNotFoundError as error:
                raise ValueError("MCP SDK missing. Set ZIRCON_MCP_PYTHON to a Python with mcp>=1.26,<2 installed.") from error
        return integrations.run(args)
    if args.cmd in ('preview', 'worktrees'):
        return preview.run(args)
    if args.cmd == 'mcp':
        try:
            import mcp_server
        except ModuleNotFoundError as error:
            raise ValueError("Install the optional SDK in a virtualenv: python3 -m pip install 'mcp>=1.26,<2'") from error
        return mcp_server.run(args.root, args.allow_rollback)
    if args.cmd == 'bench':
        return benchmark.run(args)
    if args.cmd in ('snapshot', 'rollback'):
        return history.run(args)
    if args.cmd in ('record', 'replay') and not args.root:
        args.root = preview.detect(Path.cwd())[1]
    if not args.root.is_dir() or args.root.is_symlink():
        raise ValueError('Specify an existing site directory. Do not use a symbolic link.')
    if args.cmd == 'doctor' and args.watch:
        return watch_doctor(args)
    files, errors = inventory(args.root)
    if args.cmd == 'doctor':
        return doctor(files, errors, args)
    if args.cmd == 'optimize':
        if errors:
            raise ValueError('\n'.join(errors))
        return optimize.run(files, args)
    if not errors:
        if args.cmd == "share":
            return sessions.share(args)
        if args.cmd in ('record', 'replay'):
            return sessions.run(args, files)
        if CONTROL_FILES.intersection(files):
            subprocess.run([TOOLS.parent/'zircon', 'check', '--root', args.root],
                           stdout=subprocess.DEVNULL, check=True)
        pack(files, args)
    for error in errors:
        print(error, file=sys.stderr)
    return int(bool(errors))


if __name__ == '__main__':
    try:
        sys.exit(main())
    except (OSError, ValueError, KeyError, TypeError, EOFError, subprocess.CalledProcessError) as error:
        if '--json' in sys.argv and sys.argv[1] in ('doctor', 'optimize'):
            print(json.dumps(dict(errors=[str(error)], warnings=[])))
            sys.exit(2)
        sys.exit(str(error))
