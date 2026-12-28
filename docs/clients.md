# Connect a coding agent

The SDK is optional. For a loopback preview with JSON Lines and no Python,
see [agent mode](agents.md). For a client with tools, use a stable virtual
environment outside the build. On Debian install python3-venv first.

```sh
python3 -m venv .venv
.venv/bin/python -m pip install 'mcp>=1.26,<2'
export ZIRCON_MCP_PYTHON="$PWD/.venv/bin/python"
zircon setup codex --root examples/dist --dry-run
```

Run from the project you want to configure. Replace examples/dist with the
public build. With no --root, setup detects the project's output like preview.
Use one command below. Config files include absolute local paths. Review them
before granting access and keep them out of shared commits. If a file already
contains other settings, use --dry-run and merge the displayed block yourself.

| Command | Files created |
| --- | --- |
| `zircon setup codex --root examples/dist` | .codex/config.toml and .agents/skills/zircon/SKILL.md |
| `zircon setup claude --root examples/dist` | .mcp.json and .claude/skills/zircon/SKILL.md |
| `zircon setup cursor --root examples/dist` | .cursor/mcp.json |
| `zircon setup opencode --root examples/dist` | opencode.json |
| `zircon setup vscode --root examples/dist` | .vscode/mcp.json |

Restart the client, review its trust prompt and ask it to serve the site,
inspect the latest requests, run Doctor and stop. The default setup does not
allow restore commits. See [MCP permissions](mcp.md). Remove only the generated
entries to disconnect. For standalone use copy [the skill](../skills/zircon/SKILL.md)
into a supported skills directory. A separate [VS Code extension](../integrations/vscode)
runs Preview and Doctor as editor tasks.
