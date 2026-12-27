"""Drive the inspector through a terminal without changing the invoking tty."""
import http.client
import os
import pty
import select
import subprocess
import time
from urllib.parse import urlsplit


def read_until(marker):
    data = bytearray()
    deadline = time.monotonic() + 4
    while marker not in data:
        wait = max(0, deadline - time.monotonic())
        assert select.select([master], [], [], wait)[0], data
        data.extend(os.read(master, 4096))
    assert b'secret' not in data
    return data


master, slave = pty.openpty()
server = subprocess.Popen(['bin/zircon', 'www', '--port', 'auto', '--inspect', '--keep-alive'],
                          stdin=slave, stderr=slave, stdout=subprocess.PIPE, text=True)
try:
    url = urlsplit(server.stdout.readline().split()[1])
    read_until(b'Inspector')
    c = http.client.HTTPConnection(url.hostname, url.port, timeout=3)
    def get(path):
        c.request('GET', path + '?token=secret', headers={'Range':'bytes=0-2','Cookie':'secret'})
        c.getresponse().read()

    get('/index.html')
    line = read_until(b'Range=bytes=0-2')
    assert b'GET /index.html' in line and b'206' in line and b'Content-Type=text/html' in line
    os.write(master, b'p\n')
    read_until(b'Inspector paused')
    get('/paused.txt')
    os.write(master, b'/index.html\np\n')
    assert b'paused.txt' not in read_until(b'Inspector resumed')
    get('/filtered.txt')
    get('/index.html')
    line = read_until(b'Range=bytes=0-2')
    assert b'filtered.txt' not in line and b'reused' in line
    c.close()
    os.write(master, b'c\n')
    read_until(b'\033[2J')
    os.write(master, b'q\n')
    assert server.wait(timeout=5) == 0
finally:
    if server.poll() is None:
        server.terminate()
        server.wait(timeout=5)
    os.close(slave)
    os.close(master)
