"""Exercise the actual curl | sh flow on a private release mirror."""
import functools
import http.server
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import threading

release = Path(sys.argv[1]).resolve(strict=True)
with tempfile.TemporaryDirectory() as folder:
    base = Path(folder)
    mirror = base / 'mirror'
    mirror.mkdir()
    for name in (release / 'install.sh', release / 'SHA256SUMS', *release.glob('*.tar.gz')):
        shutil.copy(name, mirror)
    handler = functools.partial(http.server.SimpleHTTPRequestHandler, directory=str(mirror))
    with http.server.ThreadingHTTPServer(('127.0.0.1', 0), handler) as server:
        threading.Thread(target=server.serve_forever, daemon=True).start()
        prefix = base / 'local tools'
        url = f'http://127.0.0.1:{server.server_port}'
        env = dict(os.environ, ZIRCON_RELEASE_URL=url, ZIRCON_PREFIX=str(prefix),
                   ZIRCON_VERSION=release.name, NO_PROXY='127.0.0.1')
        def install():
            return subprocess.run(['sh','-c','curl -fsSL "$ZIRCON_RELEASE_URL/install.sh" | sh'],
                                  env=env, cwd=base, timeout=30).returncode
        cli = prefix/'bin/zircon'
        assert install() == 0 and install() == 0
        assert subprocess.check_output([cli, '--version'], text=True).strip() == 'zircon ' + release.name[1:]
        subprocess.run([cli, 'doctor', 'examples/dist', '--strict'], check=True)
        subprocess.run([cli, 'pack', 'examples/dist', '-o', base/'site'], check=True)
        (mirror/'SHA256SUMS').write_text('')
        assert install() != 0 and cli.is_file()
        cli.unlink()
        cli.write_text('owned')
        assert install() != 0 and cli.read_text() == 'owned'
        server.shutdown()
