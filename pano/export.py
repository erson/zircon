"""Pack one publication without including any other drafts or pages."""
import argparse
import re
import shutil
import subprocess
from tempfile import TemporaryDirectory
from pathlib import Path
from urllib.parse import parse_qs, urlsplit

here = Path(__file__).resolve().parent
parser = argparse.ArgumentParser()
parser.add_argument('url')
parser.add_argument('-o', required=True, type=Path)
args = parser.parse_args()
key = parse_qs(urlsplit(args.url).query).get('p', [''])[0]
if not re.fullmatch('[0-9a-f]{24}', key):
    parser.error('Expected a Pano publication URL')
page = here / 'published/pages' / key
if not (page / 'page.json').is_file():
    parser.error('Unknown publication')
with TemporaryDirectory() as tmp:
    root = Path(tmp) / 'site'
    shutil.copytree(here / 'dist', root)
    shutil.copytree(page, root / 'pages' / key)
    index = root / 'index.html'
    index.write_text(index.read_text().replace('<body>', f'<body data-page="{key}">'))
    subprocess.run([here.parent / 'bin/zircon', 'pack', root, '-o', args.o], check=True)
