<img src="docs/site/zircon.svg" width="64" alt="">

# Zircon

**Preview, check, optimize and package static sites from your terminal.**

Share a static site with a teammate as one executable. A coding agent can
start a local preview, check links and stop its own server.

```console
$ zircon pack examples/dist -o postcard
Packed 3 files into postcard
$ ./postcard --port 8080
Zircon   http://127.0.0.1:8080
```

[Get started](#try-it) · [Agent setup](docs/clients.md) · [Guide](docs/guide.md) ·
[Benchmark](docs/comparison.md) · [Changelog](CHANGELOG.md) ·
[Get help](SUPPORT.md) · [Contribute](CONTRIBUTING.md)

## Try it

For `optimize` and Doctor's watch mode, comparisons and size budgets,
[build from source](#build-from-source). See [unreleased changes](CHANGELOG.md#unreleased)
for features that are still on the development branch.

On Apple silicon or glibc Linux (ARM64 or x86-64), the command below runs
the [installer](https://github.com/erson/zircon/releases/latest/download/install.sh)
from the [latest published release](https://github.com/erson/zircon/releases/latest).
The site tools need Python 3.10 or later.

```sh
curl -fsSL https://github.com/erson/zircon/releases/latest/download/install.sh | sh
export PATH="$HOME/.local/bin:$PATH"
zircon --version
```

### Build from source

From an existing checkout, start with `make`.

Build Zircon from source on macOS or Linux. You need Git, Make and a C compiler.
The site tools also need Python 3.10 or later. Pack needs the zlib headers.

- **Debian** — As root, run `apt-get install git make build-essential python3 python3-venv curl zlib1g-dev ca-certificates`.
- **macOS** — Install the Xcode Command Line Tools. Install Python 3.10 or later.

The example checks the sample site and creates an executable named `postcard`.
Pack stops if that file already exists.

```sh
git clone https://github.com/erson/zircon.git
cd zircon
make
export PATH="$PWD/bin:$PATH"
zircon doctor examples/dist
zircon pack examples/dist -o postcard
./postcard --port 8080
```

1. Open [the postcard](http://127.0.0.1:8080) in your browser.
2. Press Ctrl+C in the terminal to stop the server.
3. Run `./postcard --verify` to check the files in the executable.

You can move `postcard` to another directory. The executable contains the site
and the server. It extracts the files into a temporary directory each time it starts.
It runs without Python on a compatible operating system and processor.
Anyone with the executable can extract the files. Keep secrets out of the site.

The change to `PATH` applies only to this shell. Keep `bin/zircon-tools` beside
`bin/zircon` for the site commands. The C server runs without the tools.
See [installation and release notes](docs/release.md)
and [Pack for other platforms](docs/guide.md#sharing-a-build).

## Bring your own build

1. Run your framework’s build command.
2. Run `zircon preview` in the project directory.
3. Edit a file in the build directory to see the browser refresh.

Zircon finds the build directory and opens the site in your browser.
Use `--no-open` to keep the browser closed. For a custom directory, run
`zircon ./dist --port auto --live`. Serve only files that you intend to share.

To compare branches, run `zircon worktrees`. Zircon prints a URL for each Git
worktree with a build. Press Ctrl+C to stop all previews from that command.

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
| Network simulation | Show the delay and bandwidth limits for each connection. | `zircon check examples/dist --network 3g` | `latency_ms=300 bytes_per_ms=100` |
| Doctor | Check local links, metadata, image alt attributes and compression. | `zircon doctor examples/dist --report` | `3 files   3 valid links   0 broken` |
| [Optimize](docs/guide.md#precompress-a-build) | Estimate transfer savings from gzip and optional Brotli. | `zircon optimize docs/site --dry-run` | Original and compressed byte counts. |
| [Watch builds](docs/guide.md#watch-a-build-directory) | Repeat checks when site files change. | `zircon doctor examples/dist --watch` | A report after each change. Press Ctrl+C to stop. |
| [Compare builds](docs/guide.md#compare-two-builds) | Compare the site with the Doctor report saved above. | `zircon doctor examples/dist --compare zircon-report/zircon.json` | `Changes since previous report` |
| [Size budgets](docs/guide.md#size-budgets-for-ci) | Check the total site size in CI. | `zircon doctor examples/dist --max-bytes 2KiB` | `OK — total: 1208 bytes (limit 2048)` |
| History | Save a snapshot. Check it without replacing files. | `zircon snapshot create --root examples/dist --name first && zircon rollback first --root examples/dist --dry-run` | `first 3 entries` then `Verified 3 entries` |
| Agent preview | Check the site directory, options and rules without starting a server. | `zircon agent --check examples/dist` | `{"schema":1,"event":"valid","code":"ok"}` |
| MCP | Give an MCP client access to one public site. | `zircon mcp examples/dist` after [SDK setup](docs/clients.md) | Zircon waits for a client on standard input. The `doctor` result includes `"broken_links": 0`. |

## For coding agents

```sh
python3 -m venv .venv
.venv/bin/python -m pip install 'mcp>=1.26,<2'
export ZIRCON_MCP_PYTHON="$PWD/.venv/bin/python"
zircon setup codex --root examples/dist --dry-run
```

The example shows the proposed files. Omit `--dry-run` to write them. Other clients include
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

## Join the community

[Ask a question](https://github.com/erson/zircon/discussions/categories/q-a),
[show what you built](https://github.com/erson/zircon/discussions/categories/show-and-tell)
or [propose an idea](https://github.com/erson/zircon/discussions/categories/ideas).
You can help by testing a build or improving an example without writing C.
See [first contributions](CONTRIBUTING.md#first-contributions) and the
[community guidelines](CODE_OF_CONDUCT.md).

[Report a bug](https://github.com/erson/zircon/issues/new/choose) or
[report a security issue privately](SECURITY.md).

## Scope and verification

[![Security checks: Claude Mythos 5.2](docs/security-badge.svg)](docs/threat-model.md#security-checks)

Zircon is an experimental local development tool written in C with Python
companions. The default server uses HTTP/1.x on loopback. See the
[operator guide](docs/guide.md) for optional TLS and HTTP/2, site rules,
custom headers, snapshots and limitations. No production security audit.

Run `make strict`, `make test` and `make sanitize` in sequence.
[Tests](test/README.md) · [Architecture](docs/architecture.md) ·
[Threat model](docs/threat-model.md) · [Contributing](CONTRIBUTING.md) ·
[MIT license](LICENSE)
