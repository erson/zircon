# Connect a coding agent

For a preview without Python, use [agent mode](agents.md). It writes JSON Lines to standard output.

For MCP tools, install the Python SDK outside the public site.
On Debian, install `python3-venv` first. Run the following commands in the project directory.
Replace `examples/dist` with the directory that contains your public files.

```sh
python3 -m venv .venv
.venv/bin/python -m pip install 'mcp>=1.26,<2'
export ZIRCON_MCP_PYTHON="$PWD/.venv/bin/python"
zircon setup codex --root examples/dist --dry-run
```

The last command shows the proposed Codex files. It does not write them.
If you omit `--root`, Zircon uses the same build detection as `zircon preview`.

1. Choose the command for your client.
2. Use `--dry-run` to review the files before you grant access.
3. If a file contains other settings, merge the proposed entries manually.
   Otherwise, run the command without `--dry-run`.

The files contain absolute paths on your computer. Keep them out of shared commits.

| Command | Files created |
| --- | --- |
| `zircon setup codex --root examples/dist` | .codex/config.toml and .agents/skills/zircon/SKILL.md |
| `zircon setup claude --root examples/dist` | .mcp.json and .claude/skills/zircon/SKILL.md |
| `zircon setup cursor --root examples/dist` | .cursor/mcp.json |
| `zircon setup opencode --root examples/dist` | opencode.json |
| `zircon setup vscode --root examples/dist` | .vscode/mcp.json |

Restart the client. Review the permissions in its trust prompt.
Ask the client to start a preview, inspect recent requests, run Doctor and stop the preview.

By default, the client can check a snapshot but cannot restore it.
See [MCP permissions](mcp.md). To disconnect the client, remove only the entries that Zircon added.

You can also copy [the skill](../skills/zircon/SKILL.md) into a directory that your client uses for skills.
The separate [VS Code extension](../integrations/vscode) runs Preview and Doctor as editor tasks.
