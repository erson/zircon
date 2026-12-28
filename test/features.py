"""Exercise production and development switches on private listeners."""
import json
import os
import subprocess
import tempfile
import time
from contextlib import contextmanager
from http.client import HTTPConnection
from pathlib import Path
from urllib.parse import urlsplit

binary = os.environ.get('ZIRCON_BIN', 'bin/zircon')
info = subprocess.check_output([binary, '--platform-info'], text=True)
for section in ('OS:', 'Architecture:', 'Compiler:', 'Event Backend:', 'I/O Features:', 'SIMD Capabilities:'):
    assert section in info, info
assert b'Jack Hills' in subprocess.check_output([binary, '--about'])
assert subprocess.check_output([binary, '--version']).splitlines() == [
    ('zircon ' + Path('include/version.h').read_text().split('"')[1]).encode()]


@contextmanager
def serve(*args, inherited=False):
    command = [binary, '--port', 'auto', '--keep-alive', *args]
    if inherited:
        command = ['python3', '-c', '''import os, socket, sys
s = socket.socket()
s.bind(('127.0.0.1', 0))
s.listen()
os.dup2(s.fileno(), 3)
os.set_inheritable(3, True)
os.environ.update(LISTEN_PID=str(os.getpid()), LISTEN_FDS="1")
os.execv(sys.argv[1], sys.argv[1:])''', *command]
    with tempfile.TemporaryFile(mode='w+') as log:
        server = subprocess.Popen(command, stdout=subprocess.PIPE, stderr=log, text=True)
        try:
            line = server.stdout.readline()
            assert line.startswith('Zircon '), line
            url = urlsplit(line.split()[1])
            client = HTTPConnection(url.hostname, url.port, timeout=4)
            try:
                yield client, server
            finally:
                client.close()
        finally:
            server.terminate()
            result = server.wait(timeout=5)
            log.seek(0)
            output = log.read()
            assert result == 0 and 'secret' not in output, output


def request(c, path='/', status=200, method='GET', **headers):
    c.request(method, path, headers=headers)
    r = c.getresponse()
    data = r.read()
    assert r.status == status, (r.status, path, data[:100])
    return data, r.headers


with tempfile.TemporaryDirectory() as tmp:
    root = Path(tmp)
    a, b, api = [root/d for d in ('a', 'b', 'api')]
    for d in (a,b,api):
        d.mkdir()
        (d/'index.html').write_bytes(d.name.encode())
    (a/'_headers').write_text('/*\n  X-Site: alpha\n  Cache-Control: private\n')
    (a/'_redirects').write_text('/old/* /guide/:splat 302\n')
    (a/'large.txt').write_bytes(b'x'*16384)
    (api/'users.json').write_text('[1]')
    (api/'users').mkdir()
    (api/'users/[id].json').write_text('{"fixture":1}')
    (api/'users.conf').write_text('status=201\nmethod=POST\ndelay=120ms\nX-Source: fixture\n')
    conf = root/'site.conf'
    conf.write_text(f'[site:a.test]\nroot={a}\ncors_origin=https://a.test, https://second.test\ncors_credentials=true\ncors_expose=ETag\ncors_methods=GET, HEAD\ncors_headers=Range\njson_log=true\n[site:b.test]\nroot={b}\nspa=true\n')
    for flags in [[], ['--workers','2']]:
        with serve('--config', conf, '--health', '--metrics', '--inspect', *flags) as (c, server):
            data, h = request(c, '/?token=secret', Host='A.TEST:80', Origin='https://a.test', Authorization='secret')
            assert data == b'a' and h['X-Site']=='alpha' and h['Cache-Control']=='private'
            assert h['Access-Control-Allow-Origin']=='https://a.test'
            assert h['Access-Control-Allow-Credentials']=='true' and h['Access-Control-Expose-Headers']=='ETag'
            sock = c.sock
            data, h = request(c, '/route', Host='b.test')
            assert c.sock is sock and data == b'b' and not h.get('X-Site')
            request(c, Host='unknown', status=421)
            assert request(c,'/old/x?v=1',302,Host='a.test')[1]['Location']=='/guide/x?v=1'
            request(c,method='OPTIONS',status=403,Host='a.test',Origin='https://a.test',
                    **{'Access-Control-Request-Method':'GET','Access-Control-Request-Headers':'X-Not-Allowed'})
            request(c,method='OPTIONS',Host='a.test',Origin='https://a.test',**{'Access-Control-Request-Method':'GET'})
            for path in ('/healthz','/readyz'):
                assert request(c,path,Host='b.test')[0]==b'ok\n'
            assert b'zircon_requests_total' in request(c,'/metrics',Host='a.test')[0]
            request(c,'/metrics',403,Host='a.test',**{'X-Forwarded-For':'203.0.113.9'})
            request(c,'/metrics',403,Host='a.test',Via='1.1 proxy')
            assert subprocess.run([binary, '--root', a, '--port', str(c.port), *flags],
                                  capture_output=True,timeout=3).returncode == 1
        with serve('--root', a, '--mock', api, '--spa', '--bandwidth','512kbps',*flags) as (c, server):
            start = time.monotonic()
            data,h = request(c,'/api/users',201,'POST')
            assert data==b'[1]' and h['X-Source']=='fixture' and time.monotonic()-start >= .11
            for method in ('POST', 'PUT', 'PATCH', 'DELETE'):
                (api/'update.json').write_bytes(b'{"done":true}')
                (api/'update.conf').write_text(f'method={method}\n')
                c.putrequest(method, '/api/update')
                c.putheader('Content-Length', '12')
                c.endheaders(b'{"')
                time.sleep(.02)
                c.send(b'secret":1}')
                r = c.getresponse()
                assert r.status == 200 and r.read() == b'{"done":true}'
                previous = c.sock
                assert previous and request(c, '/api/update', 405)[1]['Allow'] == method
                assert c.sock is previous
            for code in (204, 205, 206, 304):
                (api/'update.conf').write_text(f'status={code}\n')
                request(c, '/api/update', 500)
            for headers, status in [({'Content-Length':'99999999'}, 413),
                                    ({'Content-Length':'20','Expect':'100-continue'}, 417)]:
                c.request('POST','/api/users',headers=headers)
                r = c.getresponse()
                assert r.status == status and r.will_close
                r.read()
            request(c,'/api/unknown',404)
            assert request(c,'/api/users',405)[1]['Allow']=='POST'
            assert json.loads(request(c,'/api/users/42')[0]) == {'fixture':1}
            start=time.monotonic()
            assert len(request(c,'/large.txt')[0])==16384
            assert .21 < time.monotonic()-start < 2
        with serve('--root', b, '--bind', '::1', *flags) as (c, _):
            assert request(c)[0] == b'b'
    if os.uname().sysname == 'Linux':
        with serve('--root', b, inherited=True) as (c, _):
            assert request(c)[0] == b'b'
    (a/'_redirects').write_text('/one /two 301\n/two /one 302\n')
    assert subprocess.run([binary,'check',a],capture_output=True).returncode == 1
    report = subprocess.run(['bin/zircon','doctor',b,'--json','--strict'],capture_output=True)
    assert report.returncode==1 and json.loads(report.stdout)['warnings']
    import socket
    import signal
    (a/'_redirects').unlink()
    conf.write_text(f'root={a}\nbandwidth=512kbps\n')
    with serve('--config',conf) as (c, server):
        c.request('GET','/large.txt')
        r = c.getresponse()
        assert r.read(10)==b'x'*10
        conf.write_text(f'root={b}\n')
        subprocess.run([binary,'reload',str(server.pid)],check=True)
        assert r.read()==b'x'*(16384-10)
        other = HTTPConnection(c.host,c.port,timeout=3)
        assert request(other)[0]==b'b'
        conf.write_text('unknown=bad\n')
        server.send_signal(signal.SIGHUP)
        time.sleep(.1)
        other.close()
        assert request(other)[0]==b'b'
        other.close()
        for fields in (b'',b'Host: a\r\nHost: b\r\n',b'Host: a\r\nContent-Length: 0\r\nContent-Length: 1\r\n'):
            with socket.create_connection((c.host,c.port),timeout=3) as sock:
                sock.sendall(b'GET / HTTP/1.1\r\n'+fields+b'\r\n')
                assert sock.recv(256).startswith(b'HTTP/1.1 400')
        with socket.create_connection((c.host,c.port),timeout=3) as sock:
            sock.sendall(b'GET / HTTP/1.1\r\n')
            time.sleep(.02)
            sock.sendall(b'Host: localhost\r\nConnection: close\r\n\r\n')
            sock.shutdown(socket.SHUT_WR)
            assert sock.recv(256).startswith(b'HTTP/1.1 200')
    with serve('--root',b,'--min-workers','1','--max-workers','2','--metrics') as (c, server):
        conns = [socket.create_connection((c.host,c.port),timeout=3) for _ in range(36)]
        for _ in range(40):
            if b'zircon_workers 2\n' in request(c,'/metrics')[0]:
                break
            time.sleep(.1)
        else:
            raise AssertionError('Adaptive pool did not grow')
        for sock in conns:
            sock.close()
        assert request(c)[0]==b'b'
    baseline = root/'baseline'
    cmd = ['bin/zircon','bench',b,'--duration','1s','--connections','2','--conditional','--json']
    result = json.loads(subprocess.check_output([*cmd,'--save',baseline]))
    assert result['requests'] and result['bytes_per_second']==result['errors']==0
    assert result['rss_bytes'] > 0 and result['cpu_seconds'] > 0
    assert 'delta_rps' in json.loads(subprocess.check_output([*cmd,'--compare',baseline]))
    (a/'_headers').write_text('/*\n' + ''.join(f'  X-{i}: '+('y'*450)+'\n' for i in range(5)))
    assert subprocess.run([binary, 'check', a],capture_output=True).returncode == 1
    (a/'_headers').unlink()
    for flags in [[], ['--workers','2']]:
        conf.write_text(f'root={a}\nbandwidth=512kbps\nmetrics=true\n')
        with serve('--config',conf,*flags) as (c,server):
            doc = a/'hot.txt'
            doc.write_bytes(b'old')
            for _ in range(2):
                assert request(c,'/hot.txt')[0]==b'old'
            (a/'new.txt').write_bytes(b'new')
            (a/'new.txt').replace(doc)
            assert request(c,'/hot.txt')[0]==b'new'
            doc.write_bytes(b'changed')
            assert request(c,'/hot.txt')[0]==b'changed'
            doc.unlink()
            request(c,'/hot.txt',404)
            doc.symlink_to(b/'index.html')
            request(c,'/hot.txt',404)
            doc.unlink()
            assert b'zircon_cache_hits_total 0\n' not in request(c,'/metrics')[0]
            c.request('GET','/large.txt')
            r = c.getresponse()
            assert r.read(1)==b'x'
            conf.write_text(f'root={b}\n')
            server.send_signal(signal.SIGHUP)
            assert r.read()==b'x'*16383
            for _ in range(40):
                other = HTTPConnection(c.host,c.port,timeout=3)
                data, _ = request(other)
                other.close()
                if data == b'b':
                    break
                time.sleep(.05)
            assert data == b'b'
    opener = root/'browser'
    opened = root/'opened'
    opener.write_text(f'#!/bin/sh\necho "$1" >>"{opened}"\nsleep 2\n')
    opener.chmod(0o700)
    with serve('--root',b,'--browser',opener,'--open-path','/index.html','--domain','myapp.localhost') as (c,server):
        client = HTTPConnection('127.0.0.1',c.port,timeout=1)
        assert request(client)[0]==b'b'
        client.close()
        for _ in range(50):
            if opened.exists() and opened.stat().st_size:
                break
            time.sleep(.02)
        assert opened.read_text().splitlines()==[f'http://myapp.localhost:{c.port}/index.html']
