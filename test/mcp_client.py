"""Real MCP stdio client, temporary site and real loopback HTTP requests."""
import asyncio
from contextlib import asynccontextmanager
from http.client import HTTPConnection
import os
from pathlib import Path
import socket
import sys
import tempfile
from urllib.parse import urlsplit

from mcp import ClientSession, StdioServerParameters
from mcp.client.stdio import stdio_client

binary = Path(os.getenv('ZIRCON_BIN', 'bin/zircon')).resolve()


@asynccontextmanager
async def connect(root, *flags):
    params = StdioServerParameters(command=str(binary), args=['mcp', str(root), *flags],
                                   env={'ZIRCON_MCP_PYTHON': sys.executable})
    async with stdio_client(params) as streams, ClientSession(*streams) as session:
        await session.initialize()
        tools = {t.name: t for t in (await session.list_tools()).tools}
        assert set(tools) == {'serve','inspect','stop','doctor','snapshot','rollback','bench'}
        assert tools['rollback'].annotations.destructiveHint
        assert tools['doctor'].annotations.readOnlyHint

        async def call(tool, *, error=False, **args):
            result = await session.call_tool(tool, args)
            assert result.isError == error, (tool, result.content)
            return result.structuredContent
        yield call


async def exercise(root):
    page = root/'index.html'
    page.write_text('<a href="missing.html">broken</a>')
    async with connect(root) as call:
        assert (await call('doctor'))['broken_links'] == 1
        page.write_text('first')
        await call('snapshot', action='create', name='one')
        page.write_text('second')
        await call('snapshot', action='create', name='two')
        assert 'one' in (await call('snapshot'))['output']
        assert (await call('snapshot', action='info', name='two'))['entries'] == 1
        assert 'index.html' in (await call('snapshot', action='diff', name='one', other='two'))['output']
        await call('snapshot', action='create', name='../bad', error=True)
        await call('rollback', name='one', apply=True, error=True)
        assert not (await call('rollback', name='one'))['applied']
        assert page.read_text() == 'second'
        ready = await call('serve')
        assert ready == await call('serve')
        url = urlsplit(ready['url'])
        assert url.hostname == '127.0.0.1'
        c = HTTPConnection(url.hostname, url.port, timeout=4)
        c.request('GET', '/?token=secret', headers={'Authorization':'secret', 'Cookie':'secret'})
        assert c.getresponse().read() == b'second'
        c.request('GET', '/missing.txt')
        assert c.getresponse().status == 404
        c.close()
        for _ in range(50):
            report = await call('inspect')
            if len(report['requests']) == 2:
                break
            await asyncio.sleep(.05)
        first, second = report['requests']
        assert 'secret' not in str(report)
        assert first['method'] == 'GET' and first['encoding'] == 'identity'
        assert first['path'] == '/' and first['bytes'] == 6 and first['status'] == 200
        assert second['reused'] and second['status'] == 404 and second['path'] == '<unlisted>'
        assert (await call('inspect', limit=1))['requests'] == [second]
        await call('bench', path='https://example.com', error=True)
        await call('bench', seconds=11, error=True)
        sample = await call('bench', seconds=1, connections=2)
        assert sample['requests'] > 0 and sample['errors'] == 0
    # Disconnect without stop must release the child.
    for _ in range(50):
        with socket.socket() as sock:
            sock.settimeout(.2)
            if sock.connect_ex((url.hostname, url.port)) != 0:
                break
        await asyncio.sleep(.1)
    else:
        raise AssertionError('Preview survived session EOF')
    async with connect(root, '--allow-rollback') as call:
        assert (await call('serve', live=True))['live']
        await call('rollback', name='one', apply=True, error=True)
        moved = root.rename(root.with_name('moved'))
        await call('doctor', error=True)
        await call('stop')
        await call('stop')
        moved.rename(root)
        await call('rollback', name='one', apply='true', error=True)
        assert page.read_text() == 'second'
        assert (await call('rollback', name='one', apply=True))['applied']
        assert page.read_text() == 'first'
        recovery, = root.parent.glob('.zircon-public/recovery-*')
        assert (recovery/'index.html').read_text() == 'second'


with tempfile.TemporaryDirectory() as folder:
    site = Path(folder)/'public'
    site.mkdir()
    asyncio.run(asyncio.wait_for(exercise(site), timeout=60))
