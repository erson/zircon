<img src="docs/site/zircon.svg" width="64" alt="">

# Zircon

**Preview, inspect and package websites from your terminal.**

Turn a static build into a single executable for a teammate. Or give a coding
agent a local URL, a link checker and a way to shut down its own preview.

```console
$ zircon pack examples/dist -o postcard
Packed 3 files into postcard
$ ./postcard --port 8080
Zircon   http://127.0.0.1:8080
```

[Get started](#try-it) · [Agent setup](docs/clients.md) · [Guide](docs/guide.md) ·
[Benchmark](docs/comparison.md) · [Changelog](CHANGELOG.md)

## Try it

From an existing checkout, start with `make`.

Build from source on macOS or Linux. Use Git, Make and a C compiler. The site
tools below require Python 3.10 or newer. Pack also needs zlib headers.
On Debian, install the prerequisites with
`apt-get install git make build-essential python3 python3-venv curl zlib1g-dev ca-certificates` as root.
On macOS use the Xcode Command Line Tools and a recent Python.

```sh
git clone https://github.com/erson/zircon.git
cd zircon
make
export PATH="$PWD/bin:$PATH"
zircon doctor examples/dist
zircon pack examples/dist -o postcard
./postcard --port 8080
```

Open [the postcard](http://127.0.0.1:8080) and stop it with Ctrl+C.
Move `postcard` to another directory and run it again. It carries the site
and server, extracts into a temporary directory and needs no Python at runtime.
Use a compatible OS and architecture. The contents are recoverable.
Pack refuses to overwrite an existing output. Run `./postcard --verify` to
check the payload. See [cross-platform Pack and private sharing](docs/guide.md#sharing-a-build).

The PATH change lasts for this shell. Keep `bin/zircon-tools` next to
`bin/zircon`. The C server runs independently. Prebuilt packages are still
in release testing. See [installation and release notes](docs/release.md).

## Bring your own build

Run your framework's build first. In a project directory, `zircon preview`
opens the detected output with live reload. Use `--no-open` for a headless
session. `zircon worktrees` prints a URL for each built Git worktree and
stops them together with Ctrl+C. It skips branches without a build.

For any other static folder, run `zircon ./dist --port auto --live`.
Serve only public build output. Never expose your checkout or secrets.

## Nine things to try

Run from the repository root with the PATH above. Stop each foreground
server with Ctrl+C before starting the next. Output excerpts omit variable
values. For the two request examples, run curl in another terminal.

| Tool | What it does | Command | Observed output |
| --- | --- | --- | --- |
| Pack | Embed the site in a native executable. | `zircon pack examples/dist -o demo` | `Packed 3 files into demo` |
| Live reload | Refresh HTML or replace CSS when a file changes. | `zircon examples/dist --live --port auto` | `Live reload enabled` |
| Inspector | Show completed requests without query strings or credentials. | `zircon examples/dist --inspect --port 8080` then `curl http://127.0.0.1:8080/style.css` | `GET /style.css  200` |
| Mock API | Serve JSON fixtures under /api. | `zircon examples/dist --mock examples/api --port 8080` then `curl http://127.0.0.1:8080/api/users` | `[{"id":1,"name":"Ada"}]` |
| Network simulation | Apply per-connection latency and bandwidth limits. | `zircon check examples/dist --network 3g` | `latency_ms=300 bytes_per_ms=100` |
| Doctor | Check local links, metadata, image alt attributes and compression. | `zircon doctor examples/dist --report` | `3 files   3 valid links   0 broken` |
| History | Save a snapshot and verify a restore without replacing files. | `zircon snapshot create --root examples/dist --name first && zircon rollback first --root examples/dist --dry-run` | `first 3 entries` then `Verified 3 entries` |
| Agent preview | Validate a build before starting a pipe-owned loopback server. | `zircon agent --check examples/dist` | `{"schema":1,"event":"valid","code":"ok"}` |
| MCP | Give an MCP client tools scoped to a public site. | `zircon mcp examples/dist` after [SDK setup](docs/clients.md) | Stdio waits for a client. Its `doctor` result includes `"broken_links": 0`. |

## For coding agents

```sh
python3 -m venv .venv
.venv/bin/python -m pip install 'mcp>=1.26,<2'
export ZIRCON_MCP_PYTHON="$PWD/.venv/bin/python"
zircon setup codex --root examples/dist --dry-run
```

Remove `--dry-run` to write project configuration. Other clients include
Claude Code, Cursor, OpenCode and VS Code. [Installation and permissions](docs/clients.md)
· [Agent protocol](docs/agents.md) · [MCP tools](docs/mcp.md).

## Why Zircon?

A tiny zircon crystal from [Jack Hills in Western Australia](https://www.nature.com/articles/35051550)
has survived for roughly 4.4 billion years. The rock it formed in is long gone.

The web changes a little faster.

Imagine opening a prototype years from now. The build tool has changed,
the dependencies have moved on and nobody remembers the setup. A site
packed with Zircon carries its files and a small C server. On a compatible
machine, you can open it without rebuilding the project.

**Built to outlast the stack.** Run `zircon --about` to see the crystal in your terminal.

## Scope and verification

Zircon is an experimental local development tool written in C with Python
companions. The default server uses HTTP/1.x on loopback. See the
[operator guide](docs/guide.md) for optional TLS and HTTP/2, site rules,
custom headers, snapshots and limitations. No production security audit.

Run `make strict`, `make test` and `make sanitize` in sequence.
[Tests](test/README.md) · [Architecture](docs/architecture.md) ·
[Threat model](docs/threat-model.md) · [Contributing](CONTRIBUTING.md) ·
[MIT license](LICENSE)
