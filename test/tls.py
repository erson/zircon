"""Optional integration test with Python h2, OpenSSL and trusted ephemeral certificates."""
import http.client
import socket
import ssl
import subprocess
import tempfile
import time
from pathlib import Path
from urllib.parse import urlsplit

from h2.connection import H2Connection
from h2.events import DataReceived, ResponseReceived, StreamEnded, StreamReset

with tempfile.TemporaryDirectory() as tmp:
    directory = Path(tmp)
    root = directory/'site'
    root.mkdir()
    data = bytes(range(256))*4096
    (root/'index.html').write_bytes(data)
    cert, key = directory/'cert.pem', directory/'key.pem'

    def generate():
        subprocess.run(['openssl','req','-x509','-newkey','rsa:2048','-nodes','-days','1',
                        '-subj','/CN=localhost','-addext','subjectAltName=IP:127.0.0.1',
                        '-keyout',key,'-out',cert],check=True,stderr=subprocess.PIPE)

    def context():
        return ssl.create_default_context(cafile=str(cert))

    generate()
    command = ['bin/zircon-tls',root,'--cert',cert,'--key',key,'--port','auto','--keep-alive']
    server = subprocess.Popen(command,stdout=subprocess.PIPE,text=True)
    try:
        url = urlsplit(server.stdout.readline().split()[1])
        assert url.scheme == 'https'
        def check_h1():
            c = http.client.HTTPSConnection(url.hostname,url.port,context=context(),timeout=4)
            for _ in range(2):
                c.request('GET','/')
                r=c.getresponse()
                assert r.status==200 and r.read()==data
            c.close()

        check_h1()
        ctx = context()
        ctx.set_alpn_protocols(['h2','http/1.1'])
        with socket.create_connection((url.hostname,url.port),timeout=4) as raw, ctx.wrap_socket(raw,server_hostname=url.hostname) as sock:
            assert sock.selected_alpn_protocol()=='h2'
            h = H2Connection()
            h.initiate_connection()
            for stream in (1,3,5):
                fields = [(':method','GET'),(':path','/'),(':scheme','https'),(':authority',url.netloc)]
                if stream == 3:
                    fields.append(('host',url.netloc))
                if stream==5:
                    fields.append(('range','bytes=2-12'))
                h.send_headers(stream,fields,end_stream=True)
            bodies = {i:bytearray() for i in (1,3,5)}
            ended=set()
            while len(ended)<3:
                sock.sendall(h.data_to_send())
                chunk=sock.recv(65536)
                assert chunk
                for event in h.receive_data(chunk):
                    assert not isinstance(event,StreamReset)
                    if isinstance(event,ResponseReceived):
                        assert dict(event.headers)[b':status']==(b'206' if event.stream_id==5 else b'200')
                    if isinstance(event,DataReceived):
                        h.acknowledge_received_data(event.flow_controlled_length,event.stream_id)
                        bodies[event.stream_id].extend(event.data)
                    if isinstance(event,StreamEnded):
                        ended.add(event.stream_id)
            assert bodies[1]==bodies[3]==data and bodies[5]==data[2:13]
        generate()
        subprocess.run(['bin/zircon-tls','reload',str(server.pid)],check=True)
        time.sleep(.3)
        check_h1()
    finally:
        server.terminate()
        assert server.wait(timeout=8)==0
