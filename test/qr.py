"""Decode the actual terminal cells. Requires qrencode, Pillow and zxing-cpp."""
import subprocess
import sys
import time


def capture():
    proc = subprocess.Popen(['bin/zircon', 'www', '--port', 'auto', '--qr',
                             '--browser', '/usr/bin/true', '--open-path', '/index.html'], stdout=subprocess.PIPE, text=True, bufsize=1)
    try:
        banner = proc.stdout.readline()
        assert banner.startswith('Zircon   http://127.0.0.1:')
        time.sleep(1)
    finally:
        proc.terminate()
        proc.wait(timeout=5)
    output = proc.stdout.read()
    assert proc.returncode == 0
    return banner + output


def decode(output):
    from PIL import Image
    import zxingcpp
    url = output.splitlines()[0].split()[1]
    cells = {' ': (0,0), '▀': (255,0), '▄': (0,255), '█': (255,255)}
    rows = [line for line in output.splitlines() if line and all(c in cells for c in line)]
    assert rows and url.endswith('/index.html')
    image = Image.new('L', (len(rows[0]), len(rows)*2))
    image.putdata([cells[c][i] for row in rows for i in (0,1) for c in row])
    result = zxingcpp.read_barcode(image.resize((image.width*10,image.height*10), Image.Resampling.NEAREST))
    assert result and result.text == url
    print('Verified terminal QR and URL', url)


if __name__ == '__main__':
    if '--capture' in sys.argv:
        print(capture())
    else:
        decode(sys.stdin.read() if '--stdin' in sys.argv else capture())
