<img src="docs/site/zircon.svg" width="64" alt="">

# Zircon

A small, experimental HTTP/1.1 static file server written in C. The default
build needs a C compiler, Make and POSIX threads. It uses kqueue on macOS and
epoll on Linux. Python 3 is used for tests and the optional terminal dashboard.

**For development and review.** The C server has no native TLS or HTTP/2.
Keep it on loopback while experimenting. This AI-assisted project has not
undergone an independent production security review.

[Quick start](#try-it-locally) · [Deployment](docs/operations.md) ·
[Benchmarks](docs/benchmarks.md) · [Roadmap](ROADMAP.md)

## Implemented / not implemented

### Implemented today

- Static file serving from a configured web root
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

- TLS / HTTPS termination
- HTTP/2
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

## Usage

```text
Usage: ./bin/zircon [serve|check] [OPTIONS]
  init               Create zircon.conf without overwriting it
  check              Validate configuration and web root
  serve              Listen for HTTP requests (default)
  --json-log         Report completed requests to stderr
Options:
  --config FILE      Load config from FILE
  --platform-info    Show platform capabilities
  --workers N        Run with N worker threads (0=auto, default=single-threaded)
  --port PORT        Listen on PORT (default: 8000)
  --bind ADDR        Bind to ADDR (default: 127.0.0.1)
  --root DIR         Serve files from DIR (default: www)
  --timeout SEC      Connection timeout in seconds (default: 30)
  --keep-alive       Enable HTTP Keep-Alive
  --help             Show this help
```

## Configuration file

Use `bin/zircon init` to create `zircon.conf`, then pass it explicitly with
`--config zircon.conf`. CLI values override file values. Unknown keys, invalid
IPv4 addresses, invalid numbers and inaccessible roots fail startup.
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
```

## Project structure

```text
zircon/
├── src/                 # Server, HTTP, rate limiting, logging, platform code
├── include/             # Public/internal headers
├── test/                # C and shell-based tests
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

`make test-all` retains the legacy shell runner with extra environment requirements.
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

- No built-in TLS support
- No HTTP/2 or HTTP/3 support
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
