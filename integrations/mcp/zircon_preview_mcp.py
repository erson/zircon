"""Resolve the installed CLI and supply our isolated SDK interpreter."""
import os
from shutil import which
import sys


def main():
    binary = which('zircon')
    if not binary:
        sys.exit('Install Zircon and add it to PATH first: https://github.com/erson/zircon')
    os.environ['ZIRCON_MCP_PYTHON'] = sys.executable
    os.execv(binary, [binary, 'mcp', *sys.argv[1:]])
