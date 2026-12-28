"""Create project-local integrations. Never execute a project's configuration."""
import json
import os
from pathlib import Path
import sys

from preview import BINARY, detect

CONFIG = {
    'codex': '.codex/config.toml',
    'claude': '.mcp.json',
    'cursor': '.cursor/mcp.json',
    'opencode': 'opencode.json',
    'vscode': '.vscode/mcp.json',
}


def register(commands):
    parser = commands.add_parser('setup', help='Create project-local MCP settings and agent skills')
    parser.add_argument('client', choices=CONFIG)
    parser.add_argument('--root', type=Path, help='Public output folder (default: detect build)')
    parser.add_argument('--dry-run', action='store_true', help='Show the proposed files without writing them')


def run(args):
    root = args.root or detect(Path.cwd())[1]
    if root.is_symlink() or not root.is_dir() or not (root/'index.html').is_file():
        raise ValueError('Select a public build directory that contains index.html.')
    root = root.resolve()
    if root == Path.cwd() or root in Path.cwd().parents or (root/'.git').exists() or (root/'package.json').exists():
        raise ValueError('Choose a public build directory, not a checkout')
    client = args.client
    python = os.environ.get('ZIRCON_MCP_PYTHON') or sys.executable
    server = dict(command=str(BINARY), args=['mcp', str(root)], env={'ZIRCON_MCP_PYTHON': python})
    if client == 'codex':
        content = ('[mcp_servers.zircon]\n' +
                   ''.join(f'{key} = {json.dumps(server[key], ensure_ascii=False)}\n' for key in ('command', 'args')) +
                   '[mcp_servers.zircon.env]\nZIRCON_MCP_PYTHON = ' + json.dumps(python, ensure_ascii=False) + '\n')
    else:
        key = 'mcpServers'
        if client == 'opencode':
            key = 'mcp'
            server = dict(type='local', command=[server['command'], *server['args']], environment=server['env'])
        if client == 'vscode':
            key = 'servers'
            server['type'] = 'stdio'
        content = json.dumps({key: {'zircon': server}}, indent=2) + '\n'
    files = {Path(CONFIG[client]): content}
    if client in ('claude', 'codex'):
        base = '.agents' if client == 'codex' else '.claude'
        files[Path(base)/'skills/zircon/SKILL.md'] = Path(__file__).with_name('SKILL.md').read_text()
    for path, text in files.items():
        if any(p.is_symlink() for p in (path, *path.parents)) or root in path.absolute().parents:
            raise ValueError(f'Unsafe configuration path: {path}')
        if args.dry_run:
            print(f'{path}\n{text}')
        elif path.exists() and path.read_text() != text:
            raise ValueError(f'Zircon did not change {path}. Use --dry-run to see the proposed settings. Merge them manually.')
    if not args.dry_run:
        for path, text in files.items():
            if not path.exists():
                path.parent.mkdir(parents=True, exist_ok=True)
                with path.open('x', encoding='utf-8') as out:
                    out.write(text)
                print(f'Created {path}')
        print(f'Configured {client} for {root}. Restart the client and review permissions.')
    return 0
