"""Exercise detection, routing, diagnosis and worktree lifecycle as a user."""
from contextlib import contextmanager
import json
from pathlib import Path
import select
import subprocess as sp
import tempfile
from urllib.request import urlopen

cli = Path('bin/zircon').resolve()


@contextmanager
def start(project, *args):
    p = sp.Popen([cli, *args], cwd=project, stdout=sp.PIPE, text=True)
    try:
        assert select.select([p.stdout], [], [], 8)[0]
        yield p
    finally:
        p.terminate()
        assert p.wait(12) == 0


def get(url):
    return urlopen(url, timeout=4).read()


with tempfile.TemporaryDirectory() as tmp:
    base = Path(tmp).resolve()
    for kind, folder, spa in [('vite','dist',True), ('react','build',True), ('vue','dist',True),
                              ('next','out',False), ('astro','dist',False),
                              ('flutter','build/web',True), ('hugo','public',False)]:
        project = base / kind
        site = project / folder
        (site/'guide').mkdir(parents=True)
        (site/'guide/index.html').write_text('nested')
        (site/'index.html').write_text('<img src="404.png"><a href="/guide">guide</a>')
        if kind == 'hugo':
            (project/'hugo.toml').touch()
        elif kind == 'flutter':
            (project/'pubspec.yaml').touch()
        else:
            (project/'package.json').write_text(json.dumps({'dependencies': {kind: '*'}}))
        with start(project, 'preview', '--no-open') as child:
            assert str(site) in child.stdout.readline()
            url = child.stdout.readline().split()[1].rstrip('/') + '/'
            assert b'404.png' in get(url) and b'nested' in get(url+'guide/')
            with urlopen(url+'guide?lang=en', timeout=4) as response:
                assert response.url.endswith('/guide/?lang=en') and b'nested' in response.read()
            if spa:
                assert b'404.png' in get(url+'dashboard')
        result = sp.run([cli,'doctor',site,'--report','--json'], cwd=project, capture_output=True)
        assert result.returncode == 1
        report = json.loads(result.stdout)
        assert report == json.loads((project/'zircon-report/zircon.json').read_text())
        assert 'Missing image alt' in (project/'zircon-report/zircon.html').read_text()
        assert report['broken_links'] == 1 and report['valid_links'] == 1
        assert sp.run([cli,'doctor',site,'--max-errors','1','--max-warnings','0'],
                      capture_output=True).returncode == 1
    root = base/'repo'
    root.mkdir()
    def git(*args):
        sp.run(['git','-c','user.name=Fixture','-c','user.email=fixture@example.org',
                '-c','commit.gpgsign=false',*args], cwd=root, check=True, capture_output=True)
    git('init','-b','main')
    git('commit','--allow-empty','-m','test')
    second = base/'linked site'
    git('worktree','add','-b','feature/ui',second)
    for project in (root, second):
        (project/'dist').mkdir()
        (project/'dist/index.html').write_text(project.name)
    invalid = base/'invalid'
    git('worktree','add','-b','invalid',invalid)
    (invalid/'package.json').write_text('{"dependencies":null}')
    with start(root,'worktrees') as child:
        for project, label in [(root, 'main'), (second, 'feature-ui')]:
            line = child.stdout.readline()
            assert label+'.localhost:' in line and get(line.split()[-1]) == project.name.encode()
        assert child.poll() is None
    (root/'dist/index.html').write_text('<meta name=title content=Hello>')
    report = json.loads(sp.check_output([cli,'doctor','dist','--json'],cwd=root))
    assert 'Missing title: index.html' in report['warnings']
    (root/'dist/index.html').write_text('repo')
    for client in ('cursor','claude','codex','vscode','opencode'):
        out = sp.check_output([cli,'setup',client,'--dry-run'],cwd=root)
        assert b'ZIRCON_MCP_PYTHON' in out
    assert not (root/'.mcp.json').exists()
    (root/'dist/private+name.txt').write_text('private-body')
    with start(root,'record') as child:
        url = child.stdout.readline().split()[1]
        assert get(url.rstrip('/')+'/private+name.txt?token=private-query') == b'private-body'
        sp.run([cli, 'reload'], cwd=root, check=True)
        assert get(url) == b'repo'
    trace = (root/'session.json').read_text()
    assert 'private' not in trace and 'http' not in trace
    assert b'Replayed 2 requests' in sp.check_output([cli,'replay','session.json'],cwd=root)
    malformed = json.loads(trace)
    malformed['requests'] = [['GET','https://example.invalid']]
    (root/'session.json').write_text(json.dumps(malformed))
    assert sp.run([cli,'replay','session.json'],cwd=root,capture_output=True).returncode
