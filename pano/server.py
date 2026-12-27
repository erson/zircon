"""Local editor on 18745. Only Zircon serves the read-only publications on 18746."""
import base64
import json
import os
import secrets
import shutil
import subprocess
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from tempfile import TemporaryDirectory

HERE = Path(__file__).resolve().parent
DIST = HERE / 'dist'
PUBLIC = HERE / 'published'
EDITOR = '127.0.0.1:18745'


def publish(data):
    if (not isinstance(data, dict) or not isinstance(data.get('title'), str) or
            not isinstance(data.get('items'), list) or len(data['items']) > 200):
        raise ValueError
    key = secrets.token_hex(12)
    with TemporaryDirectory(dir=PUBLIC.parent) as temp:
        directory = Path(temp)
        for i, item in enumerate(data['items']):
            if (not isinstance(item, dict) or item.get('kind') not in ('text', 'link', 'image', 'art')
                    or not isinstance(item.get('value'), str)
                    or not all(isinstance(item.get(field), (int, float)) and abs(item[field]) < 1e6
                               for field in ('x', 'y', 'size', 'angle'))):
                raise ValueError
            if item.get('kind') != 'image':
                continue
            src = item['value']
            if src in ('/sea.jpg', '/lemon.jpg'):
                continue
            if not isinstance(src, str) or not src.startswith('data:image/jpeg;base64,'):
                raise ValueError
            content = base64.b64decode(src.split(',', 1)[1], validate=True)
            if not content.startswith(b'\xff\xd8\xff'):
                raise ValueError
            (directory / f'{i}.jpg').write_bytes(content)
            item['value'] = f'/pages/{key}/{i}.jpg'
        (directory / 'page.json').write_text(json.dumps(data))
        directory.rename(PUBLIC / 'pages' / key)
    return f'http://127.0.0.1:18746/?p={key}'


class Editor(SimpleHTTPRequestHandler):
    def do_POST(self):
        if (self.path != '/publish' or self.headers.get('Host') != EDITOR or
                self.headers.get('Origin') != 'http://' + EDITOR or
                self.headers.get_content_type() != 'application/json'):
            return self.send_error(403)
        try:
            size = int(self.headers.get('Content-Length', '0'))
            if not 0 < size <= 6_000_000:
                return self.send_error(413)
            url = publish(json.loads(self.rfile.read(size)))
        except (ValueError, TypeError, KeyError, RecursionError):
            return self.send_error(400)
        except OSError:
            return self.send_error(500)
        self.send_response(201)
        self.send_header('Content-Type', 'text/plain')
        self.end_headers()
        self.wfile.write(url.encode())


if __name__ == '__main__':
    shutil.copytree(DIST, PUBLIC, dirs_exist_ok=True)
    (PUBLIC / 'pages').mkdir(exist_ok=True)
    os.chdir(DIST)
    with ThreadingHTTPServer(('127.0.0.1', 18745), Editor) as server:
        zircon = subprocess.Popen([HERE.parent / 'bin/zircon', '--root', PUBLIC, '--port', '18746'])
        try:
            print('Pano → http://' + EDITOR, flush=True)
            server.timeout = 0.5
            while zircon.poll() is None:
                server.handle_request()
            raise SystemExit('Zircon stopped')
        except KeyboardInterrupt:
            pass
        finally:
            zircon.terminate()
            zircon.wait()
