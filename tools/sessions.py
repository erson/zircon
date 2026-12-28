"""Bounded static request traces and temporary private previews."""
from contextlib import contextmanager
import hashlib
import http.client
import json
from pathlib import Path
import signal
import subprocess

from preview import BINARY, stop

LIMIT = 10000


def register(commands):
    parser = commands.add_parser('share', help='Temporary private LAN HTTPS (Caddy and qrencode)')
    parser.add_argument('root', type=Path)
    parser.add_argument('--bind', help='Private IPv4 address (default: detect single address)')
    parser.add_argument('--seconds', type=int, default=600, help='Expires after 1–3600 seconds (default: 600)')
    parser.add_argument('--port', type=int, default=8443)
    for name, help_text in [('record', 'Save static GET and HEAD order without URLs or headers'),
                            ('replay', 'Replay a trace against a fresh loopback preview')]:
        parser = commands.add_parser(name, help=help_text)
        parser.add_argument('--root', type=Path, help='Public folder (default: detect build)')
        if name == 'record':
            parser.add_argument('-o', dest='session', type=Path, default=Path('session.json'))
        else:
            parser.add_argument('session', type=Path)


@contextmanager
def agent(root, record=False):
    argv = [BINARY, 'agent', root]
    if record:
        argv.append('--json-log')
    child = subprocess.Popen(argv, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                             stderr=subprocess.PIPE if record else None, text=True)
    try:
        ready = json.loads(child.stdout.readline())
        if ready['event'] != 'ready':
            raise ValueError(f"Preview failed: {ready.get('code')}")
        yield child, ready
    finally:
        if record:
            child.stderr.close()
        stop(child)


def run(args, files):
    paths = ['/', *sorted('/' + p for p in files if p.isascii() and p.isprintable()
                         and not any(c in p for c in ' ?#'))]
    digest = hashlib.sha256(json.dumps(paths).encode()).hexdigest()
    if args.cmd == 'record':
        if args.root.resolve() in args.session.resolve().parents:
            raise ValueError('Choose a session file outside the site')
        indexes = {p: i for i, p in enumerate(paths)}
        requests = []
        with agent(args.root, True) as (child, ready), args.session.open('x') as out:
            signal.signal(signal.SIGTERM, signal.default_int_handler)
            print(f"Recording {ready['url']} (Ctrl+C to save)", flush=True)
            try:
                for line in child.stderr:
                    # Reload diagnostics share stderr with JSON request events.
                    try:
                        event = json.loads(line)
                    except json.JSONDecodeError:
                        continue
                    if not isinstance(event, dict) or not {'path', 'method', 'status'} <= event.keys():
                        continue
                    index = indexes.get(event['path'])
                    if index is not None and event['method'] in ('GET', 'HEAD') and event['status'] == 200:
                        requests.append([event['method'], index])
                        if len(requests) == LIMIT:
                            break
            except KeyboardInterrupt:
                pass
            json.dump(dict(inventory=digest, requests=requests), out)
        print(f'Saved {len(requests)} requests to {args.session}')
        return 0

    if not args.session.is_file() or args.session.stat().st_size > 500000:
        raise ValueError('Expected a regular session file up to 500 KB')
    data = json.loads(args.session.read_text())
    if not isinstance(data, dict) or data.get('inventory') != digest:
        raise ValueError('Session requires the same set of public filenames')
    requests = data.get('requests')
    if not isinstance(requests, list) or len(requests) > LIMIT or any(
            not isinstance(r, list) or len(r) != 2 or r[0] not in ('GET','HEAD') or
            type(r[1]) is not int or not 0 <= r[1] < len(paths) for r in requests):
        raise ValueError('Invalid request list')
    with agent(args.root) as (_, ready):
        for method, index in requests:
            conn = http.client.HTTPConnection('127.0.0.1', ready['port'], timeout=10)
            try:
                conn.request(method, paths[index])
                with conn.getresponse() as response:
                    if response.status != 200:
                        raise ValueError(f'File {index} returned HTTP {response.status}')
                    while response.read(65536):
                        pass
            finally:
                conn.close()
    print(f'Replayed {len(requests)} requests')
    return 0


def share(args):
    import ipaddress
    import os
    import re
    import secrets
    import socket
    import ssl
    import tempfile
    import time

    ranges = '10.0.0.0/8 172.16.0.0/12 192.168.0.0/16'

    def private(address):
        return any(ipaddress.IPv4Address(address) in ipaddress.ip_network(net) for net in ranges.split())

    if not args.bind:
        cmd = ['ifconfig'] if os.uname().sysname == 'Darwin' else ['ip', '-4', 'addr']
        interfaces = subprocess.check_output(cmd, text=True)
        addresses = {ip for ip in re.findall(r'\binet (\d+\.\d+\.\d+\.\d+)', interfaces) if private(ip)}
        if len(addresses) != 1:
            raise ValueError('Select one private LAN address with --bind')
        args.bind = addresses.pop()
    if not private(args.bind) or not 1 <= args.seconds <= 3600 or not 1024 <= args.port <= 65535:
        raise ValueError('Use a private IPv4 address, 1–3600 seconds and a port from 1024 to 65535')

    url = f'https://{args.bind}:{args.port}'
    qr = subprocess.check_output(['qrencode', '-t', 'ANSIUTF8', url], text=True)
    password = secrets.token_urlsafe(15)
    hashed = subprocess.check_output(['caddy', 'hash-password'], input=password + "\n", text=True).strip()
    with agent(args.root) as (_, ready), tempfile.TemporaryDirectory() as tmp:
        config = Path(tmp)/'Caddyfile'
        config.write_text(f"""{{
    admin off
    auto_https disable_redirects
    skip_install_trust
    servers {{
        protocols h1 h2
    }}
}}
{url} {{
    bind {args.bind}
    tls internal
    @outside not remote_ip {ranges}
    route {{
        abort @outside
        basic_auth {{
            zircon {hashed}
        }}
        reverse_proxy 127.0.0.1:{ready['port']} {{
            header_up -Authorization
            header_up -Cookie
        }}
    }}
}}
""")
        env = dict(PATH=os.environ['PATH'], HOME=tmp, XDG_DATA_HOME=tmp, XDG_CONFIG_HOME=tmp)
        proxy = subprocess.Popen(['caddy', 'run', '--config', config], env=env, cwd=tmp,
                                 stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        signal.signal(signal.SIGTERM, signal.default_int_handler)
        try:
            context = ssl.SSLContext(ssl.PROTOCOL_TLS_CLIENT)
            context.check_hostname = False
            context.verify_mode = ssl.CERT_NONE
            for _ in range(100):
                if proxy.poll() is not None:
                    raise ValueError('Could not start Caddy. Check Caddy version, address and port.')
                try:
                    with socket.create_connection((args.bind, args.port), timeout=1) as sock:
                        with context.wrap_socket(sock, server_hostname=args.bind) as tls:
                            fingerprint = hashlib.sha256(tls.getpeercert(True)).hexdigest()
                    break
                except OSError:
                    time.sleep(.1)
            else:
                raise ValueError('Local TLS failed to start')
            # Do not announce a URL if another process already owned the listener.
            proxy.wait(timeout=.3)
            raise ValueError('Share stopped during startup')
        except subprocess.TimeoutExpired:
            try:
                print(f'{url} · {args.seconds}s · Ctrl+C to revoke\n{qr}\n'
                      f'Check the temporary TLS certificate SHA256 before signing in: {fingerprint}\n'
                      f'User: zircon  Password: {password}', flush=True)
                proxy.wait(timeout=args.seconds)
                raise ValueError('Share stopped early')
            except (KeyboardInterrupt, subprocess.TimeoutExpired):
                pass
        finally:
            proxy.kill()
            proxy.wait()
    return 0
