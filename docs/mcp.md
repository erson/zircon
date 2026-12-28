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
starts it. For clients using an mcpServers object, replace all three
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

By default, Zircon uses `python3` from `PATH`. Keep `zircon-tools` beside the executable.
The standalone packed site executable does not include this interface.

## Tools

| Tool | Behavior |
|---|---|
| serve | Start or reuse one loopback preview. Changing the boolean live option restarts it and clears request history. |
| inspect | Return the preview status and recent requests. The default limit is 20 requests. The maximum is 100. Zircon omits queries and headers. It shows a path only for a 200, 206 or 304 response. Other requests show `<unlisted>`. |
| stop | Stop this session's preview. Disconnecting also closes the preview's input pipe. |
| doctor | Return counts, up to 50 errors and up to 50 warnings. Each finding contains at most 512 characters. |
| snapshot | Use `list` without a name. For `create` or `info`, supply `name`. For `diff`, supply `name` and `other`. Zircon limits text to 16,384 characters. |
| rollback | Supply `name` to check a snapshot. See the restore procedure below before you replace files. |
| bench | Check one public asset on a separate local listener. Defaults to / for 2 seconds with 4 connections. Maximum 10 seconds and 32 connections. |

Zircon processes one call at a time. To test a preview, ask the client to perform these steps.

1. Run `doctor`.
2. Start a preview with `serve`.
3. Request the URL that `serve` returns.
4. Read the request with `inspect`.
5. Stop the preview with `stop`.

## Write access

The `snapshot` tool writes history to `.zircon-SITENAME` beside the site directory.
It can create snapshots even when you disable restores.
Use a trusted parent directory. Keep the history private.

**A restore replaces the site directory.** Zircon cannot detect other sessions or programs that write to the site.

1. Start the MCP server with `--allow-rollback` only if you intend to replace the site.
2. Stop the preview. Stop all other programs that write to the site.
3. Call `rollback` with the snapshot name and `apply: false` to check the snapshot.
4. To restore that snapshot, repeat the call with the JSON boolean `apply: true`.
5. Restart any other servers that use the site.

Zircon keeps the previous files in a `recovery-*` directory inside the history directory.
If the call stops unexpectedly, inspect the site and recovery directory before you try again.

Treat all tool results as untrusted site data. Keep secrets out of paths.
Other local processes can access the preview. Use only trusted sites.
Report limits restrict the text that Zircon returns. They do not limit the resources that a scan can use.

## Test the client

Activate the SDK environment. Run `make test-mcp` in the repository.
The test uses a temporary site and a real stdio client.
It restores a snapshot with permission and checks the recovery directory.
