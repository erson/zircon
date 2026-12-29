"""Native packaging, offline inspection and response shaping on loopback."""
import gzip
import json
import http.client
import select
import shutil
import signal
import socket
import subprocess
import tempfile
import time
from pathlib import Path

zircon = Path('bin/zircon').resolve()
with tempfile.TemporaryDirectory() as tmp:
    base = Path(tmp)
    site = base / 'dist'
    site.mkdir()
    index = site / 'index.html'
    index.write_text('<a href="a.txt">a</a>')
    doctor = [zircon, 'doctor', site]
    prior = base / 'previous.json'
    prior.write_bytes(subprocess.run(doctor + ['--json'], capture_output=True, check=False).stdout)
    out = base / 'reports'
    watch = doctor + ['--watch', '--json', '--report', out, '--compare', prior, '--max-file-bytes', '64']
    with subprocess.Popen(watch, stdout=subprocess.PIPE, stderr=subprocess.PIPE) as child:
        def next_report():
            assert select.select([child.stdout], [], [], 8)[0], 'Timed out waiting for Doctor'
            row = json.loads(child.stdout.readline())
            assert row == json.loads((out / 'zircon.json').read_text())
            return row

        try:
            assert next_report()['broken_links'] == 1
            assert not select.select([child.stdout], [], [], 1.2)[0]
            (site / 'a.txt').write_text('ok')
            fixed = next_report()
            assert fixed['comparison']['delta']['broken_links'] == -1
            assert len(fixed['comparison']['resolved']['errors']) == 1
            index.write_text('<a href="b.txt">b</a>')  # Same byte count.
            assert 'b.txt' in next_report()['errors'][0]
            (site / 'a.txt').unlink()
            assert next_report()['files'] == 1
            site.rename(base / 'old')
            assert select.select([child.stderr], [], [], 5)[0]
            assert b'Waiting' in child.stderr.readline()
            site.mkdir()
            index.write_text('x' * 65)
            assert next_report()['budgets'][0]['exceeded']
            child.send_signal(signal.SIGINT)
            assert child.wait(timeout=5) == 1
            assert not child.stderr.read()
        finally:
            if child.poll() is None:
                child.kill()

    with subprocess.Popen(doctor + ['--watch', '--json'], stdout=subprocess.PIPE) as child:
        try:
            assert select.select([child.stdout], [], [], 5)[0]
            assert not json.loads(child.stdout.readline())['errors']
            child.send_signal(signal.SIGINT)
            assert child.wait(timeout=5) == 0
        finally:
            if child.poll() is None:
                child.kill()

with tempfile.TemporaryDirectory() as tmp:
    base = Path(tmp)
    site = base / 'public'
    site.mkdir()
    index = site / 'index.html'
    link = '<a href="lost.html">lost</a>'
    index.write_text(link * 2)
    doctor = [zircon, 'doctor', site]
    prior = base / 'before' / 'zircon.json'
    before = json.loads(subprocess.check_output(doctor + [
        '--max-errors', '2', '--json', '--report', prior.parent]))
    assert 'comparison' not in before and before['broken_links'] == 2
    compare = doctor + ['--compare', prior]
    unchanged = subprocess.run(compare + ['--json'], capture_output=True)
    assert unchanged.returncode == 1  # Existing errors still count.
    diff = json.loads(unchanged.stdout)['comparison']
    assert not any(diff['delta'].values()) and diff['new'] == diff['resolved'] == dict(errors=[], warnings=[])

    index.write_text(link + '<title>Page</title><a href="new.html">new</a>')
    (site / 'extra.map').write_text('abc')
    out = base / 'after'
    current = json.loads(subprocess.check_output(compare + [
        '--json', '--report', out, '--max-errors', '2']))
    assert current == json.loads((out / 'zircon.json').read_text())
    diff = current['comparison']
    growth = index.stat().st_size + 3 - before['bytes']
    assert diff['delta'] == dict(bytes=growth, estimated_compressed_bytes=growth,
                                 files=1, valid_links=0, broken_links=0)
    assert diff['resolved']['errors'] == before['errors'][:1]
    assert len(diff['new']['errors']) == 1 and 'new.html' in diff['new']['errors'][0]
    assert any('extra.map' in msg for msg in diff['new']['warnings'])
    assert diff['resolved']['warnings'] == ['Missing title: index.html']
    assert 'Resolved errors: 1' in (out / 'zircon.html').read_text()
    assert subprocess.run(compare + ['--report', prior.parent], capture_output=True).returncode != 0
    assert json.loads(prior.read_text()) == before

    index.write_text('')
    (site / 'extra.map').unlink()
    assert 'Files: -1' in subprocess.check_output(doctor + ['--compare', out / 'zircon.json'], text=True)
    before['warnings'].append('<script>alert(1)</script>')
    prior.write_text(json.dumps(before))
    subprocess.run(compare + ['--report', out], check=True, capture_output=True)
    assert '&lt;script&gt;' in (out / 'zircon.html').read_text()
    for malformed in ('{', '[]', '{}', json.dumps(dict(before, bytes=True)),
                      json.dumps(dict(before, errors=[{}]))):
        prior.write_text(malformed)
        result = subprocess.run(compare + ['--json'], capture_output=True)
        assert result.returncode == 2 and json.loads(result.stdout)['errors']
    prior.unlink()
    assert subprocess.run(compare + ['--json'], capture_output=True).returncode == 2

with tempfile.TemporaryDirectory() as tmp:
    root = Path(tmp) / 'site'
    app = Path(tmp) / 'my app'
    (root / 'css').mkdir(parents=True)
    (root / 'index.html').write_text('<link href="css/site.css?v=1"><a href="https://example.com">x</a>')
    css = b'x' * 60000
    file = root / 'css/site.css'
    file.write_bytes(css)
    (root / 'empty.txt').touch()
    (root / '.env').touch()
    doctor = [zircon, 'doctor', root]
    pack = [zircon, 'pack', root, '-o', app]
    assert subprocess.run(pack).returncode == 1 and not app.exists()
    file.unlink()
    report = subprocess.run(doctor, capture_output=True, text=True)
    assert report.returncode == 1 and '.env' in report.stderr and 'Broken link' in report.stderr
    (root / '.env').unlink()
    file.write_bytes(css)
    assert 'compression' in subprocess.check_output(doctor, text=True)
    gz = gzip.compress(css)
    (root / 'css/site.css.gz').write_bytes(gz)
    original = (root / 'index.html').stat().st_size
    total, compressed = original + len(css), original + len(gz)
    assert 'budgets' not in json.loads(subprocess.check_output(doctor + ['--json']))
    limits = ['--max-bytes', str(total), '--max-compressed-bytes', str(compressed),
              '--max-file-bytes', '60000B']
    result = json.loads(subprocess.check_output(doctor + limits + ['--json']))
    assert len(result['budgets']) == 3
    assert all(b['bytes'] == b['limit'] and not b['exceeded'] for b in result['budgets'])
    for option, limit in [('--max-bytes', str(total-1)), ('--max-compressed-bytes', str(compressed-1)),
                          ('--max-file-bytes', '1KiB')]:
        failed = subprocess.run(doctor + [option, limit, '--max-errors', '99'], capture_output=True)
        assert failed.returncode == 1 and b'Exceeded' in failed.stdout
    folder = Path(tmp) / 'reports'
    failed = subprocess.run(doctor + ['--max-file-bytes', '0', '--json', '--report', folder],
                            capture_output=True)
    assert failed.returncode == 1
    result = json.loads(failed.stdout)
    assert result == json.loads((folder / 'zircon.json').read_text())
    assert [b['path'] for b in result['budgets']] == ['css/site.css', 'index.html']
    assert 'Exceeded — css/site.css' in (folder / 'zircon.html').read_text()
    for invalid in ('-1', '1.5MiB', '12xyz'):
        assert subprocess.run(doctor + ['--max-bytes', invalid], capture_output=True).returncode == 2
    subprocess.run(pack, check=True)
    assert b"Verified" in subprocess.check_output([app, "--verify"])
    assert subprocess.check_output([app, "--about"]).strip() == b"Zircon site dev"
    assert subprocess.run(pack).returncode == 1
    assert subprocess.run([app, "--root", root], timeout=3).returncode == 1
    shutil.rmtree(root)
    for profile, minimum in [('3g', .8), ('4g', .09), ('off', 0)]:
        with socket.socket() as probe:
            probe.bind(('127.0.0.1', 0))
            port = probe.getsockname()[1]
        args = [app, '--port', str(port), '--network', profile, '--keep-alive']
        if profile == '4g':
            args += ['--workers', '2']
        server = subprocess.Popen(args, cwd=tmp, stdout=subprocess.DEVNULL)
        client = http.client.HTTPConnection('127.0.0.1', port, timeout=5)
        try:
            for _ in range(100):
                try:
                    client.connect()
                    break
                except ConnectionRefusedError:
                    assert server.poll() is None
                    time.sleep(.02)
            start = time.monotonic()
            client.request('GET', '/css/site.css')
            response = client.getresponse()
            latency = time.monotonic() - start
            assert response.read() == css
            elapsed = time.monotonic() - start
            print(profile, 'headers', round(latency, 3), 'total', round(elapsed, 3))
            assert elapsed >= minimum and latency >= minimum / 3
            client.request('GET', '/css/site.css', headers={'Accept-Encoding':'gzip'})
            assert client.getresponse().read() == gz
            client.request('GET', '/empty.txt')
            response = client.getresponse()
            assert response.status == 200 and not response.read()
        finally:
            client.close()
            server.terminate()
            assert server.wait(timeout=5) == 0

with tempfile.TemporaryDirectory() as tmp:
    staging = Path(tmp)/'source'
    staging.mkdir()
    dest = Path(tmp)/'isolated'
    dest.mkdir()
    files = {'index.html':b'home','large.zip':bytes(range(256))*16384}
    for ext in 'htm css js txt ico png jpg jpeg gif webp svg woff woff2 ttf eot json xml pdf zip'.split():
        files['example.'+ext] = b'fixture:'+ext.encode()
    for name, body in files.items():
        (staging/name).write_bytes(body)
    binary = Path(tmp)/'packed'
    subprocess.run([zircon,'pack',staging,'-o',binary],check=True)
    binary = binary.rename(dest/'app')
    shutil.rmtree(staging)
    proc = subprocess.Popen([binary,'--port','auto','--keep-alive'],cwd=dest,env={'PATH':''},
                            stdout=subprocess.PIPE,text=True)
    try:
        port = int(proc.stdout.readline().split()[1].rsplit(':',1)[1])
        private = Path(proc.stdout.readline().split()[-1])
        assert private.is_dir()
        client = http.client.HTTPConnection('127.0.0.1',port,timeout=5)
        for name,body in files.items():
            client.request('GET','/'+name)
            r = client.getresponse()
            assert r.status==200 and r.read()==body
        client.close()
    finally:
        proc.terminate()
        assert proc.wait(timeout=6)==0
    assert not private.exists()

# Doctor and Pack must agree about a corrupt but newer compressed asset.
with tempfile.TemporaryDirectory() as tmp:
    root = Path(tmp)/'public'
    root.mkdir()
    (root/'index.html').write_text('<title> </title><link href="main.css"><img srcset="one.png 1x, missing.png 2x">')
    (root/'main.css').write_text('/* url(skip.png) */\n@import "theme.css";\na {background:url("missing.jpg")}\n')
    (root/'theme.css').write_text('a { background:url(one.png) }')
    (root/'one.png').write_bytes(b'\xff\xd8\xff')
    (root/'unused.png').write_bytes(b'image')
    sidecar = root/'theme.css.gz'
    app = Path(tmp)/'app'
    for bad in (b'not gzip', gzip.compress(b'wrong file'), gzip.compress(b'x')[:-3]):
        sidecar.write_bytes(bad)
        p = subprocess.run([zircon,'doctor',root,'--json'],capture_output=True)
        assert p.returncode == 1
        report = json.loads(p.stdout)
        assert report['broken_links'] == 2 and report['valid_links'] == 4, report
        assert 'Invalid gzip content: theme.css.gz' in report['errors']
        assert 'Broken link in main.css:3: missing.jpg' in report['errors']
        assert 'MIME mismatch: one.png looks like jpeg' in report['warnings']
        assert 'Missing title: index.html' in report['warnings']
        assert 'No static reference found, verify usage: unused.png' in report['warnings']
        assert subprocess.run([zircon,'pack',root,'-o',app],capture_output=True).returncode != 0
        assert not app.exists()
    sidecar.unlink()
    (root/'empty.txt').touch()
    empty = root/'empty.txt.gz'
    empty.touch()
    p = subprocess.run([zircon,'doctor',root,'--json'],capture_output=True)
    assert 'Invalid gzip content: empty.txt.gz' in json.loads(p.stdout)['errors']
    assert subprocess.run([zircon,'pack',root,'-o',app],capture_output=True).returncode != 0
    empty.write_bytes(gzip.compress(b''))
    (root/'_headers').write_text('/*\n  X-Pack: verified\n')
    redirects = root/'_redirects'
    redirects.write_text('/old /old 301\n')
    assert subprocess.run([zircon,'pack',root,'-o',app],capture_output=True).returncode != 0
    redirects.write_text('/old /index.html 302\n')
    subprocess.run([zircon,'pack',root,'-o',app],check=True)
    shutil.rmtree(root)
    proc = subprocess.Popen([app,'--port','auto'],stdout=subprocess.PIPE,text=True,env={'PATH':''})
    try:
        port = int(proc.stdout.readline().split()[1].rsplit(':',1)[1])
        c = http.client.HTTPConnection('127.0.0.1',port,timeout=3)
        c.request('GET','/old')
        r = c.getresponse()
        assert r.status == 302 and r.getheader('Location') == '/index.html'
        r.read()
        c.request('GET','/')
        r = c.getresponse()
        assert r.status == 200 and r.getheader('X-Pack') == 'verified'
        r.read()
        c.close()
    finally:
        proc.terminate()
        assert proc.wait(timeout=6)==0
