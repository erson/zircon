<img src="docs/site/zircon.svg" width="64" alt="">

# Zircon

A small, experimental HTTP/1.1 static file server written in C. The default
build needs a C compiler, Make and POSIX threads. It uses kqueue on macOS and
epoll on Linux. Python 3.10+ runs tests, offline tools and the optional dashboard.

**For development and review.** The default build uses HTTP/1.x.
An optional experimental build provides HTTPS and HTTP/2.
Keep it on loopback while experimenting. This AI-assisted project has not
undergone an independent production security review.

[Quick start](#try-it-locally) · [Deployment](docs/operations.md) ·
[Benchmarks](docs/benchmarks.md) · [Roadmap](ROADMAP.md)

## Development workflow

```sh
make
bin/zircon docs/site --port auto --live --open
```

Use `bin/zircon .` inside a public build directory. Never serve a private
checkout. Try [the operator guide](docs/guide.md) for mock JSON, inspector,
local domains, QR codes, snapshots, host routing, CORS, rules, limits,
metrics and HTTPS. See [installation](docs/release.md),
[architecture](docs/architecture.md) and [verification](IMPLEMENTATION.md).

## Coding agents and CI

```sh
bin/zircon agent --describe
bin/zircon agent --check docs/site
bin/zircon agent docs/site
```

Agent mode starts a loopback preview and reports the actual URL and PID
as JSON Lines. Close the pipe feeding the child’s stdin to stop the child. See the
[automation contract and example](docs/agents.md) and [repository instructions](AGENTS.md).

For MCP clients, [set up the optional stdio server](docs/mcp.md) with
`bin/zircon mcp docs/site`. It provides serve, inspect, stop, doctor,
snapshot, rollback and bench. Restores default to verification only.

## Feature status

### Implemented today

- Static file serving from a configured web root
- Optional clean URLs, SPA fallback and immutable JS/CSS caching
- Custom 403, 404 and 500 HTML pages with plain text fallback
- HTTP/1.x request handling for `GET` and `HEAD`
- Optional HTTP keep-alive
- kqueue/epoll event backends where supported by the platform layer
- Platform sendfile support with a userspace fallback
- Single byte ranges (206 and 416), suffix and open-ended ranges
- Precompressed Brotli and gzip files with quality-based negotiation
- ETag and Last-Modified validation, including exact If-Modified-Since matches
- Optional JSON access logs and a [terminal dashboard](docs/operations.md)
- Optional Linux io_uring polling via liburing (`make uring`)
- MIME type selection by extension, with limited magic-byte fallback
- IP-based rate limiting
- Basic defensive response headers such as CSP, `X-Frame-Options`, and
  `X-Content-Type-Options`
- Request size limits and connection timeouts
- Config file support

### Outside the native server

- HTTP/3
- Reverse proxying
- CGI or dynamic application execution
- Request body upload handling
- Authentication or authorization
- Full RFC 9112 compliance
- Production-grade sandboxing

## Try it locally

```bash
make
./bin/zircon check --config conf/server.conf
./bin/zircon serve --root www --keep-alive
# In another terminal
curl -i http://127.0.0.1:8000/
```

Other useful commands:

```bash
./bin/zircon --help
./bin/zircon --platform-info
make test
```

## Site tools

```sh
bin/zircon doctor ./dist
bin/zircon pack ./dist -o ./my-site
./my-site --port 8080
bin/zircon ./dist --network 3g
```

Keep the built `bin/zircon-tools` directory next to `zircon`. Doctor and Pack
use Python 3.10+. Pack also requires a native C compiler and zlib development
files (Debian package `zlib1g-dev`). The resulting executable runs offline
on a compatible OS and CPU with the system C and zlib libraries. It needs no
Python or separate web root. The minimal Docker image serves files only.

Doctor checks static HTML and CSS links and reports hidden paths, symlinks, large images
and missing or inconsistent compression. Pack embeds a trusted static directory, refuses
existing outputs and expands to a private temporary directory at startup.
See [tool limits](docs/operations.md#site-inspection-and-packaging).

Try [Pano](pano/README.md) for a drag-and-drop page editor that publishes
read-only snapshots through Zircon.

## Usage

Run `bin/zircon --help` for the built server switches and
`bin/zircon bench --help` for workload selection. The
[CLI and configuration reference](docs/guide.md) includes examples.

Run `bin/zircon reload` in the server's launch directory to apply compatible
configuration changes. The command waits for confirmation. Use
`bin/zircon reload PID` to select one of several instances.

## Configuration file

Use `bin/zircon init` to create `zircon.conf`, then pass it explicitly with
`--config zircon.conf`. CLI values override file values. Unknown keys, invalid
IP addresses, invalid numbers and inaccessible roots fail startup.
Paths are relative to the working directory. Symlinks below the root are refused.

Example `conf/server.conf`:

```ini
# Network
port = 8000
bind = 127.0.0.1

# Paths
root = www

# Limits
timeout = 30
max_request_size = 8192

# Features
keep_alive = false
spa = false
clean_urls = false
immutable = false
network = off
```

For a frontend build, try `bin/zircon serve --root dist --clean-urls --spa`.
Add `--immutable` only if filenames change with the content.
See [routing and cache rules](docs/operations.md#routing-and-caching).

## Project structure

```text
zircon/
├── src/                 # Server, HTTP, rate limiting, logging, platform code
├── include/             # Public/internal headers
├── test/                # C, Python and shell tests
├── docs/                # Security, audit, benchmark, and hardening notes
├── fuzz/                # Request parser fuzz target
├── www/                 # Default web root
├── conf/                # Example configuration
└── Makefile
```

## Building

### Requirements

- GCC or Clang
- POSIX-like OS; Linux and macOS are the primary portability targets
- pthread library

### Build commands

```bash
make              # Release build
make DEBUG=1      # Debug build with symbols
make clean        # Clean build artifacts
make test         # Run the current test suite
```

## Testing

```bash
make strict       # Clean build with warnings as errors
make test         # Unit, CLI, single-server and two-worker HTTP tests
make sanitize     # Live HTTP test under ASan and UBSan
make fuzz         # Clang with libFuzzer, see fuzz/README.md
```

See the [test guide](test/README.md) for optional performance and memory checks.
To serve the [offline guide](docs/site/index.html), run
`bin/zircon serve --root docs/site` and open http://127.0.0.1:8000/.

## Architecture overview

The default server path is a single-threaded event loop:

1. Accept connections with a non-blocking socket.
2. Register client file descriptors with kqueue/epoll through the platform layer.
3. Read an HTTP request, parse it, validate the requested path, and serve a file.
4. Use platform sendfile support where available.
5. Reset state for keep-alive connections or close the connection.

An experimental worker-thread mode exists behind `--workers`.

## Security posture

Zircon should be read as experimental C networking code, not as a hardened
security boundary. Current defensive behavior includes method restrictions,
request size limits, rate limiting, basic path checks, file extension filtering,
and defensive response headers. These are useful hardening steps, but they are
not a substitute for a complete security review, sandboxing, TLS termination, or
production operational controls.

See:

- Security policy *(planned in a follow-up hardening step)*
- [Threat model](docs/threat-model.md)
- [AI-assisted audit notes](docs/ai-audit.md)
- [Benchmark methodology](docs/benchmarks.md)
- [Fuzzing workspace](fuzz/)

## Performance

No headline performance claim is made here. Benchmark results should be reported
with the exact command, hardware/OS, compiler, git commit, server command, and
raw benchmark output. The comparison script lives under `bench/`
and documented in `docs/benchmarks.md`.

## Limitations

- The default binary excludes TLS and HTTP/2. HTTP/3 is unavailable.
- No reverse proxy or dynamic application support
- Path handling and HTTP parsing need additional tests and fuzzing
- Sandbox support is not production-grade and is not currently documented as a
  security guarantee

## Contributing

Please see [CONTRIBUTING.md](CONTRIBUTING.md). In short: keep claims precise,
add tests for parser/path/security-sensitive changes, and run `make` and
`make test` before submitting changes.

## License

MIT License. See [LICENSE](LICENSE).

## Acknowledgments

Developed as an experiment in AI-assisted systems programming.
