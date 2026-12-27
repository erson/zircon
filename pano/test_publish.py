import base64
import json
from pathlib import Path
from tempfile import TemporaryDirectory
from urllib.parse import parse_qs, urlsplit

import server

with TemporaryDirectory() as tmp:
    server.PUBLIC = Path(tmp)
    (server.PUBLIC / 'pages').mkdir()
    photo = Path(__file__).parent / 'site/lemon.jpg'
    src = 'data:image/jpeg;base64,' + base64.b64encode(photo.read_bytes()).decode()
    item = dict(kind='image', value=src, x=1, y=1, size=200, angle=0)
    url = server.publish(dict(title='Test', items=[item]))
    key = parse_qs(urlsplit(url).query)['p'][0]
    page = server.PUBLIC / 'pages' / key
    assert (page / '0.jpg').read_bytes() == photo.read_bytes()
    saved = json.loads((page / 'page.json').read_text())
    assert saved['items'][0]['value'] == f'/pages/{key}/0.jpg'
    for invalid in ('../../test.jpg', 'https://example.org/a.jpg', 'data:image/jpeg;base64,AAAA'):
        try:
            server.publish(dict(title='Test', items=[dict(item, value=invalid)]))
        except ValueError:
            continue
        raise AssertionError('Unexpected image accepted')
    assert list((server.PUBLIC / 'pages').iterdir()) == [page]
