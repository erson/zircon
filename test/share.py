"""Run only under sudo unshare -n, with an isolated private loopback alias."""
import base64
from http.client import HTTPSConnection
import ssl
import subprocess
import socket

ip = '192.168.99.17'
if socket.if_nameindex() != [(1, 'lo')]:
    raise SystemExit('Run inside a new network namespace with unshare -n')
subprocess.run(['ip','link','set','lo','up'],check=True)
subprocess.run(['ip','addr','add',ip+'/32','dev','lo'],check=True)
for seconds in [4, 90]:
    with subprocess.Popen(['bin/zircon','share','examples/dist','--seconds',str(seconds)],
                          stdout=subprocess.PIPE,text=True) as child:
        try:
            for line in child.stdout:
                if 'Password: ' in line:
                    password = line.split()[-1]
                    break
            auth = base64.b64encode(('zircon:'+password).encode()).decode()
            for headers, status in [({},401), ({'Authorization':'Basic '+auth},200)]:
                conn = HTTPSConnection(ip,8443,context=ssl._create_unverified_context(),timeout=3)
                conn.request('GET','/',headers=headers)
                response = conn.getresponse()
                assert response.status == status, response.status
                if status == 200:
                    assert b'html' in response.read()
                conn.close()
            if seconds == 90:
                child.terminate()
            assert child.wait(timeout=6) == 0
            try:
                conn.connect()
            except ConnectionRefusedError:
                continue
            raise AssertionError('Share still listening')
        finally:
            if child.poll() is None:
                child.terminate()
