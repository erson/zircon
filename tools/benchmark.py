"""Closed-loop local correctness benchmark. No external targets."""
import hashlib
import gzip
import http.client
import json
import math
import resource
import subprocess
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path


def register(commands):
    p = commands.add_parser('bench')
    p.add_argument('root', type=Path)
    p.add_argument('--duration', default='5s')
    p.add_argument('--connections', type=int, default=8)
    p.add_argument('--path', action='append', help='repeat for a mixed workload')
    p.add_argument('--conditional', action='store_true')
    p.add_argument('--gzip', action='store_true')
    p.add_argument('--close', action='store_true')
    p.add_argument('--json', action='store_true')
    p.add_argument('--save', type=Path)
    p.add_argument('--compare', type=Path)


def fingerprint(stream):
    h = hashlib.sha256()
    size = 0
    for chunk in iter(lambda: stream.read(65536), b''):
        h.update(chunk)
        size += len(chunk)
    return size, h.hexdigest()


def run(args):
    seconds = int(args.duration.removesuffix('s'))
    if not 1 <= seconds <= 3600 or not 1 <= args.connections <= 256:
        raise ValueError('Expected 1–3600 seconds and 1–256 connections')
    paths = args.path or ['/']
    workload = dict(paths=paths, connections=args.connections, seconds=seconds,
                    conditional=args.conditional, gzip=args.gzip, close=args.close)
    baseline = json.loads(args.compare.read_text()) if args.compare else None
    cases = []
    for path in paths:
        if not path.startswith('/') or '..' in path or '//' in path or '?' in path:
            raise ValueError('Expected a local URL path')
        file = args.root / (path[1:] or 'index.html')
        original = file
        if args.gzip:
            file = Path(str(file)+'.gz')
        if not file.is_file() or not file.resolve().is_relative_to(args.root.resolve()):
            raise ValueError(f'Expected regular asset: {file}')
        if args.gzip:
            if not original.is_file() or not original.resolve().is_relative_to(args.root.resolve()):
                raise ValueError('Missing original')
            with gzip.open(file, 'rb') as decoded, original.open('rb') as plain:
                if fingerprint(decoded) != fingerprint(plain):
                    raise ValueError('Invalid gzip variant')
        with file.open('rb') as stream:
            cases.append((path, fingerprint(stream), {'Accept-Encoding':'gzip' if args.gzip else 'identity'}))
    workload['digests'] = [expected[1] for _, expected, _ in cases]
    if baseline and (baseline['workload'] != workload or baseline['errors']):
        raise ValueError('Invalid or incompatible baseline')
    command = [Path(__file__).resolve().parents[1]/'zircon', 'agent', '--root', args.root]
    if not args.close:
        command.append('--keep-alive')
    server = subprocess.Popen(command, stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
    try:
        line = server.stdout.readline()
        event = json.loads(line)
        if event.get('schema') != 1 or event.get('event') != 'ready':
            raise ValueError('Server startup failed')
        port = event['port']

        def client():
            return http.client.HTTPConnection('127.0.0.1', port, timeout=5)

        def fetch(c, case):
            path, expected, headers = case
            previous = c.sock
            c.request('GET', path, headers={**headers, 'Connection':'close' if args.close else 'keep-alive'})
            r = c.getresponse()
            actual = fingerprint(r)
            if r.will_close != args.close or (not args.close and previous and previous is not c.sock):
                raise ValueError('Unexpected connection reuse policy')
            if 'If-None-Match' in headers:
                if r.status != 304 or actual[0] or r.getheader('ETag') != headers['If-None-Match']:
                    raise ValueError('Invalid conditional response')
            elif r.status != 200 or actual != expected or r.getheader('Content-Encoding') != ('gzip' if args.gzip else None):
                raise ValueError(f'Unexpected response for {path} ({r.status})')
            return actual[0], r.getheader('ETag')

        warm = client()
        try:
            for case in cases:
                _, tag = fetch(warm, case)
                if args.conditional:
                    if not tag:
                        raise ValueError('Missing ETag')
                    case[2]['If-None-Match'] = tag
                    fetch(warm, case)
        finally:
            warm.close()

        def exercise(index):
            c = client()
            timings = []
            total = errors = 0
            try:
                while time.monotonic() < deadline:
                    before = time.monotonic_ns()
                    try:
                        size, _ = fetch(c, cases[index % len(cases)])
                        total += size
                        timings.append(time.monotonic_ns() - before)
                    except (OSError, http.client.HTTPException, ValueError):
                        errors += 1
                        c.close()
                    index += 1
            finally:
                c.close()
            return timings, total, errors

        with ThreadPoolExecutor(args.connections) as pool:
            start = time.monotonic()
            deadline = start + seconds
            results = list(pool.map(exercise, range(args.connections)))
            elapsed = time.monotonic() - start
        # ru_maxrss can include the Python launcher before exec. Sample
        # the live server alone, outside the measured request window.
        try:
            rss = 1024 * int(subprocess.check_output(
                ['ps', '-p', str(server.pid), '-o', 'rss='], stderr=subprocess.DEVNULL))
        except (OSError, ValueError, subprocess.CalledProcessError):
            rss = None
        helpers = resource.getrusage(resource.RUSAGE_CHILDREN)
    finally:
        server.stdin.close()
        try:
            server.wait(timeout=9)
        except subprocess.TimeoutExpired:
            server.kill()
            server.wait()
            raise ValueError('Benchmark server failed to drain')
        server.stdout.close()
    samples = sorted(n for times, _, _ in results for n in times)
    def percentile(p):
        return samples[math.ceil(p*len(samples))-1] / 1e6 if samples else None
    usage = resource.getrusage(resource.RUSAGE_CHILDREN)
    report = dict(workload=workload, elapsed_s=elapsed, requests=len(samples),
                  errors=sum(row[2] for row in results), rps=len(samples)/elapsed,
                  bytes_per_second=sum(row[1] for row in results)/elapsed,
                  mean_ms=sum(samples)/len(samples)/1e6 if samples else None,
                  p50_ms=percentile(.5), p95_ms=percentile(.95), p99_ms=percentile(.99),
                  max_ms=percentile(1), cpu_seconds=(usage.ru_utime - helpers.ru_utime + usage.ru_stime - helpers.ru_stime),
                  rss_bytes=rss)
    if baseline:
        report['delta_rps'] = report['rps'] - baseline['rps']
    if args.save:
        with args.save.open('x') as out:
            json.dump(report, out, indent=2)
    print(json.dumps(report, indent=None if args.json else 2))
    return int(bool(report['errors'] or not samples or server.returncode))
