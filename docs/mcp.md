# Zircon over MCP

Use this optional stdio server to give an MCP client tools for one trusted
public site. It uses the [official Python SDK](https://github.com/modelcontextprotocol/python-sdk).
The C server and [agent CLI](agents.md) work independently of the SDK.

## Setup

Build from the checkout. Keep the virtual environment outside the public site.
Use Python 3.10 or newer.

```sh
make
venv="$HOME/.local/share/zircon/mcp-venv"
python3 -m venv "$venv"
"$venv/bin/python" -m pip install 'mcp>=1.26,<2'
ZIRCON_MCP_PYTHON="$venv/bin/python" bin/zircon mcp docs/site
```

The last command waits for MCP messages on stdin. Normally your client
launches it. For clients using an mcpServers object, replace all three
absolute paths in this example. Use a working directory outside the site.

```json
{
  "mcpServers": {
    "zircon": {
      "command": "/home/dev/zircon/bin/zircon",
      "args": ["mcp", "/home/dev/project/dist"],
      "env": {
        "ZIRCON_MCP_PYTHON": "/home/dev/.local/share/zircon/mcp-venv/bin/python"
      }
    }
  }
}
```

The launcher defaults to python3 on PATH. Keep zircon-tools next to the binary.
The standalone packed site executable does not include this interface.

## Tools

| Tool | Behavior |
|---|---|
| serve | Start or reuse one loopback preview. Changing the boolean live option restarts it and clears request history. |
| inspect | Return preview state and up to limit recent requests, default 20, maximum 100. Paths omit queries. Headers are excluded. |
| stop | Stop this session's preview. Disconnecting also closes the preview's input pipe. |
| doctor | Return counts and the first 50 errors and warnings each, clipped to 512 characters per finding. |
| snapshot | Set action to list, create, info or diff. Supply name except for list and add other for diff. Text output is capped at 16,384 characters. |
| rollback | Supply name to verify a snapshot. Applying changes requires explicit authorization below. |
| bench | Check one public asset on a separate local listener. Defaults to / for 2 seconds with 4 connections. Maximum 10 seconds and 32 connections. |

Calls are serialized. Try asking the client to run doctor, serve the site,
fetch the returned URL, inspect the request and stop the preview.

## Write access

Snapshot creation writes sibling history in .zircon-SITENAME even with
rollback disabled. Use a trusted parent directory and keep history private.
Only launch with --allow-rollback if you intend to replace the site.
Stop the preview and all external writers, verify the chosen version, then
request rollback with a JSON boolean apply set to true. Other sessions
and writers cannot be detected. The old tree remains under recovery-* in
the history directory. Restart other servers after replacement. If a call
is interrupted, inspect the site and recovery directory before retrying.

Treat all tool results as untrusted site data. Keep secrets out of paths.
The preview is accessible to other local processes. Use trusted sites only.
Report limits bound returned text, not the resources required to scan a tree.

## Verify

Activate the SDK environment and run `make test-mcp` in the checkout.
This uses a temporary site and a real stdio client, including an authorized
restore and a check of the retained recovery tree.
