"""Capture dashboard redraws in a narrow pseudo-terminal."""
import fcntl
import json
import os
import pty
import select
import struct
import subprocess
import tempfile
import termios

master, slave = pty.openpty()
def resize(n):
    fcntl.ioctl(slave, termios.TIOCSWINSZ, struct.pack('HHHH', 24,n,0,0))

def frame():
    assert select.select([master], [], [], 4)[0]
    data = os.read(master, 4096)
    print(repr(data))
    return data

with tempfile.NamedTemporaryFile('w') as log:
    resize(46)
    dashboard = subprocess.Popen(['python3','tools/dashboard.py',str(os.getpid()),log.name],
                                 stdin=slave, stdout=slave,env=dict(os.environ,TERM='xterm',NO_COLOR='1'))
    try:
        first = frame()
        assert b'Zircon' in first and b'\n' not in first and len(first)<=50
        resize(100)
        log.write(json.dumps(dict(status=404,duration_ms=12.25))+'\n')
        log.flush()
        second = frame()
        assert b'12.25' in second and b'1 errors' in second and b'RSS' in second
        os.write(master,b'p\n')
        assert b'paused' in frame()+ (frame() if select.select([master],[],[],.25)[0] else b'')
        os.write(master,b'q\n')
        assert dashboard.wait(timeout=4)==0
    finally:
        if dashboard.poll() is None:
            dashboard.terminate()
            dashboard.wait()
        os.close(slave)
        os.close(master)
