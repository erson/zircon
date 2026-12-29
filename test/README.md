# Testing Zircon

Run from the repository root with a C compiler, Make, Bash, Python 3.10+ and zlib development headers.

| Command | Coverage |
| --- | --- |
| `make strict` | Clean build with warnings treated as errors |
| `make test-unit` | C HTTP, rate limiter and logger tests plus Python CLI checks |
| `make test-integration` | Doctor, native Pack, network timing and single-thread and two-worker HTTP tests |
| `make test` | Unit and integration checks |
| `make test-security` | Single-server HTTP suite including path, symlink and header checks |
| `make sanitize` | Live HTTP checks under ASan and UBSan |
| `make test-all` | Unit, performance and integration suites plus optional Valgrind checks |

`http_live.py` starts its own loopback servers with temporary document roots.
It exercises the default settings, clean URLs, SPA fallback, custom errors,
MIME types, caching, compressed files, ranges, HEAD and connection reuse.
`test_config.py` checks config generation, validation and CLI precedence.

Shell runner logs go to `artifacts/test-logs`. Run `make test-clean` to
remove test binaries and logs. See [fuzzing](../fuzz/README.md) and
[benchmarks](../docs/benchmarks.md) for separate workflows.

- `python3 test/agent.py` checks versioned events, validation, loopback
  restrictions, simultaneous previews, reload and parent pipe shutdown.
- `python3 test/optimize.py` checks dry runs, stale copies, encoder failures
  and HTTP delivery. Install the `brotli` command to exercise both formats.
- `python3 test/features.py` exercises listeners, rules, preflight, hosts,
  mocks, scheduling, reload, cache invalidation, metrics and benchmarking.
- `python3 test/reload.py` covers acknowledged reload, rejected changes,
  selection among multiple instances and refusal of stale process IDs.
- `python3 test/history.py` covers atomic exchange and corruption handling.
- `make test-mcp` exercises all seven tools with the [optional SDK](../docs/mcp.md).
- `python3 test/dashboard.py` captures narrow and wide pseudo-terminal frames.
- `python3 test/browser.py` requires Playwright with Chromium installed.
- `make tls && python3 test/tls.py` needs Python h2 and the openssl command.
- `python3 pano/test_publish.py` checks Pano's independent publishing path.

Use `make clean` before changing compiler or flags. Shell runners rebuild
bin and obj, so run these targets serially. For environment-specific
failures inspect artifacts/test-logs before repeating the run.

Run `python3 test/inspector.py` for interactive inspector commands and
`python3 test/backpressure.py` for stalled downloads in both server modes.
`make test-stress` runs 10, 50 and 100 clients, a 60-second sustained
workload, stalled readers and limiter units on isolated local fixtures.
Run it separately because the unit runner rebuilds the project.

Run `python3 test/qr.py` with qrencode on PATH and Pillow and zxing-cpp
installed. To verify output across machines, pipe the test's --capture
output to a copy running with --stdin on a machine with the Python packages.
The test uses loopback and an inert explicit browser program.
