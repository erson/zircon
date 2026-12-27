# Zircon engineering checklist

Status for the development tree over 3953e0c, including the original local
changes to Pano, Doctor, Pack and test organization. Baselines were compiled
from that working tree before edits. A clean checkout of that commit alone
does not reproduce the baseline.

PASS means the named checks ran successfully. PARTIAL identifies an
implementation boundary or remaining evidence gap. This is a development
build. No publication, production rollout or release qualification took place.

## Milestones

- [x] Foundation — inspected existing routes, configuration, platform backends,
  Git history, build and tests. Retained the shared GET/HEAD path, ranges,
  validators, SPA, clean URLs, immutable caching, custom errors, compressed
  assets, rate limiting, JSON logs and Pano's CLI contract.
- [x] Development — live client, terminal inspector, native opening, automatic
  port, domain and QR output. See the [developer guide](docs/guide.md).
- [x] Utilities — Doctor checks, fixture routing and paced file delivery.
- [x] Standalone distribution — streaming Pack and recoverable site history.
- [x] Server — host isolation, IPv6, reload, telemetry and inherited listener.
- [x] Performance experiments — checked response bytes, measured descriptor
  operations, reused request storage and tested adaptive worker growth.
- [ ] Distribution — rules, CORS, package scripts and CI prepared. Run the
  [release checklist](docs/release.md) across all architecture targets.
- [ ] Protocols — native TLS and HTTP/2 interoperate in local tests. Extend
  slow-reader, reset, GOAWAY and cross-client coverage before wider rollout.
- [ ] Qualification — three independent reviews and local regression passes
  completed. Hardware, deployment and endurance gaps remain below.

## Completion matrix

| Area | Status | Evidence and limits |
|---|---|---|
| HTTP/1.x, kqueue, epoll, workers, Pano | PASS | Live suites in both server modes. Pano publication on macOS. Single ranges, no uploads or pipelining guarantee. |
| Live and CSS | PASS | Chromium retained input, focus, scroll, JS and sampled colors through atomic CSS replacement. Failed stylesheet, HTML edit, rename, delete and restart exercised. Linux inotify checked with HTTP polling. Single root, 2 MiB HTML limit, no import graph. |
| Port, launch and domain | PASS | Kernel-selected port, fixed-port conflict, URL and single helper invocation checked. Domain is an advertised .localhost name. |
| QR and network discovery | PARTIAL | Decoded real Debian terminal output with ZXing and checked URL including path. Interface listing includes VPNs without automatic ranking. Phone scan and LAN sharing NOT TESTED. |
| Inspector and dashboard | PASS | Pseudo-terminal tests cover redaction, search, pause, clear, exit, resize and redraws. Dashboard is a compact status line. Inspector shows selected headers only. |
| Doctor | PARTIAL | JSON, strict mode, links with locations, metadata, sizes, duplicates, private files and compression estimates. Signature checks and static references are heuristic. JS asset reachability remains unknown. |
| Mock and network | PARTIAL | GET/HEAD, bounded POST, PUT, PATCH, DELETE, final [id] fixture, status, headers and delay. No runtime substitutions. File rates are per connection including site overrides, without aggregate shaping. |
| Pack | PASS | Built and moved a 21-file binary, removed source, ran with empty PATH and verified every body including 4 MiB ZIP. Normal shutdown removed extraction. Uses private disk space and platform libraries. SIGKILL can leave files. |
| Snapshot and rollback | PASS | Mode and content restoration, dry run, duplicate rejection, corrupt objects and manifests, retention safety and abrupt exit immediately before and after exchange. Requires quiescent writers and filesystem exchange support. Power loss NOT TESTED. |
| Hosts, headers, redirects, CORS | PASS | 16-site bound, host switching on one socket, unknown host 421, CORS preflight, header budget, redirect loops and query handling. See guide for grammar. |
| IPv6 and activation | PARTIAL | IPv4 and IPv6 loopback passed independently. V6-only sockets, one inherited TCP listener. Staged unit verification and systemd-socket-activate passed. No installed service restart test. |
| Reload and workers | PARTIAL | Local reload by launch directory or PID acknowledges success and rejects ambiguity. SIGHUP remains available. Tested root switch during transfer and adaptive growth. Listener changes require restart. Drain deadline can interrupt long transfers. Scaling counts connections including idle clients. |
| Metrics and health | PASS | Loopback metrics, status counts, latency histogram, compression, cache, uptime, liveness and root readiness. Busy workers count handlers with open connections, not CPU utilization. |
| Performance | PARTIAL | Bounded 16-slot cache per handler for top-level files. Header storage reuses consumed input. No general arena, mutable mmap cache or embedded virtual filesystem. See measurements below. |
| Distribution | PARTIAL | Debian archive extracted and checked. Bash, Zsh, Fish syntax and formula Ruby syntax checked. Docker passed an isolated runtime check. Homebrew formula install/test ran in a temporary prefix. Intel and ARM64 cross builds ran under emulation. Hosted Actions and a full tap installation NOT TESTED. |
| TLS and HTTP/2 | PARTIAL | OpenSSL and nghttp2 optional builds on both hosts. Verified certificate replacement, HTTP/1.1 reuse, ALPN, concurrent H2 streams, ranges and flow control. Single certificate, no mocks or shaping under TLS. |
| Independent review | PARTIAL | Three read-only reviews completed. Separate routing verification remains pending. No production security audit. |

## Test record

- macOS Apple Silicon, Apple Clang, kqueue. Clean, default, strict, test,
  test-all (11 groups), ASan/UBSan, TSan, dashboard, inspector, Playwright,
  Pano and optional TLS passed. Valgrind unavailable on this host.
- Hetzner Debian x86_64, GCC 14.2, Clang 19, epoll. Both strict compilers,
  test, test-all (14 groups including three Valgrind tests), ASan/UBSan,
  worker TSan, experimental io_uring HTTP suite, optional TLS and package
  smoke checks passed. Third-party liburing headers emitted pedantic warnings.
  Temporary dependencies stayed inside the test directory.
- [macOS status](docs/evidence/macos-status.txt), [Debian status](docs/evidence/linux-status.txt),
  [dashboard frames](docs/evidence/dashboard.txt) and [test commands](test/README.md).
  Sanitizers covered selected suites. Valgrind covered HTTP, logger and rate
  limiter units. None of these establishes leak freedom for every server mode.
- The 60,000-byte packed CSS fixture took 0.908 s on macOS and 0.890 s
  on Linux under 3g. The 4g runs took 0.104 and 0.102 s. Both unrestricted
  runs rounded to 0.001 s. These are application pacing checks.

## Performance evidence before the local control and mock additions

Median requests/s and sample variance in (requests/s)² across three trials.
All measured responses matched their expected bytes and status. Runs used
eight loopback clients. Read the [method](docs/benchmarks.md) before comparing.

| Run | Earlier median | Final median | Earlier variance | Final variance |
|---|---:|---:|---:|---:|
| [macOS 16 KiB close](docs/evidence/macos-verified.jsonl) | 7288.6 | 8290.9 | 68505.2 | 133179.9 |
| [Linux 16 KiB close](docs/evidence/linux-verified.jsonl) | 1555.2 | 1569.6 | 174.2 | 272.6 |
| [macOS 256 B reuse](docs/evidence/macos-reuse.jsonl) | 14906.2 | 14662.3 | 5146267.8 | 8381231.4 |
| [Linux 256 B reuse](docs/evidence/linux-reuse.jsonl) | 187.0 | 2217.3 | 0.1 | 423.3 |

The close rows compare the initial tree to the final server. Reuse compares
the immediately preceding build to the common TCP_NODELAY path. The Linux
result is consistent with removing a delayed ACK stall. macOS reuse was
noisy. These short Python-driven runs do not measure maximum throughput.
In a [separate Debian comparison](docs/evidence/linux-comparison.txt),
Zircon, nginx and Caddy medians were 1527.0, 1732.3 and 1472.2 requests/s
with variances 1378.0, 5945.3 and 779.6 respectively.

For 1,000 sequential persistent GETs of www/index.html under strace -f -c,
[initial](docs/evidence/linux-profile.txt) and [final](docs/evidence/linux-final-profile.txt)
openat calls fell from 1,013 to 19. Metadata checks and descriptor duplication
remain. Total traced calls rose from 10,158 to 10,163. Sampled RSS grew from
1,960 to 2,176 KiB. Tracing includes startup, loader probes and shutdown.
The cache reduces path opens, without reducing total syscall count.

## Review and cleanup

- Protocol review led to shutting down TLS before closing descriptors,
  coalescing reloads during drain, a drain deadline, matching Host and
  :authority handling and rejection of oversized aggregate header rules.
- Tool review led to generated libc dependencies, byte-checked comparisons,
  Doctor JSON errors, filename checks, mode-aware diffs, rollback directory
  guidance and packaged-tool smoke checks.
- Developer workflow review led to subsecond freshness checks, accurate
  mock Allow, archive content fixes, fixed-to-auto reload rejection,
  retained QR paths and rejection of packed root overrides.
- Removed duplicate accepted-socket setup and discarded an eager-write
  experiment. Replaced the fixed-port stress runner and shared temporary
  cleanup with isolated checks. Preserved existing local changes and deletions.

## Additional checks

The [macOS](docs/evidence/macos-stress.jsonl) and
[Linux](docs/evidence/linux-stress.jsonl) stress logs include 10, 50 and
100 client runs and a 60-second, 32-client workload. The sustained runs
verified 615,880 and 145,186 responses respectively, with zero errors.
These runs and the comparison table precede the final change to the
non-loopback IP table. All benchmark clients use exempt loopback addresses.
The separate offline limiter experiment in the benchmark guide measures
that change. Capacity tests cover both expired and active entries.

When syncing source onto a previously built tree, preserved timestamps
can leave older copies under bin/zircon-tools. A Debian rerun caught a
missing rss_bytes field this way. A clean strict rebuild and repeat passed.
The Makefile now checks the staged tool contents independently of timestamps. Use clean build directories for packaging.

## Final rerun after the limiter change

Both strict builds, unit and integration suites, selected sanitizer checks,
browser and terminal checks, packaged site checks and Linux Valgrind suites
passed again. The release archives were extracted on their target systems.
Both ran check and Doctor, built the offline guide into a standalone app
and served the original page with empty PATH. Building the app requires
zlib headers, supplied from the temporary Debian dependency directory.
The local 1.2~dev amd64 package extracted successfully and its server matched
the tested executable. All three SHA-256 checks passed.

Two more batches of three alternating pairs gave these pooled 16 KiB
connection-close medians and sample variances. The first batch overlapped
packaging work. Results changed direction between batches. Both batches
are retained and none establishes a general speedup.

| Host | Initial tree | Final tree | Initial variance | Final variance |
|---|---:|---:|---:|---:|
| [macOS](docs/evidence/macos-final.jsonl) and [repeat](docs/evidence/macos-repeat.jsonl) | 6280.8 | 6575.9 | 2233383.6 | 6112751.3 |
| [Linux](docs/evidence/linux-final.jsonl) and [repeat](docs/evidence/linux-repeat.jsonl) | 1597.7 | 1656.4 | 54355.3 | 3651.3 |

The [last separate Linux comparison](docs/evidence/linux-final-comparison.txt)
measured 1585.6, 1641.8 and 1453.3 requests/s for Zircon, nginx and Caddy,
with sample variances 9806.7, 1289.1 and 5203.8 respectively.


## Follow-up verification

- [x] Acknowledged reload now uses a local Unix socket and rejects ambiguous
  instances. A failed reload leaves the previous site accessible. Worker
  acknowledgement waits for retired threads, so an in-progress accept cannot
  serve an old root to a new connection after the command succeeds.
- [x] Additional read-only review identified an accept race, blocking FIFO
  config reads, missing gzip members and invalid mock statuses. Config
  reads now require regular files. The suites cover a FIFO, zero-byte gzip
  with an empty original, valid compressed empty content, and rejected
  statuses 204, 205, 206 and 304.
- [x] POST, PUT, PATCH and DELETE mock requests with split bodies, response
  headers, reuse, limits and unsupported expectations passed. Static serving
  still rejects nonempty request bodies. Pack preserves validated rule files.
- [x] [macOS](docs/evidence/macos-continuation.txt) and
  [Debian](docs/evidence/linux-continuation.txt) strict builds and integration
  tests passed. Valgrind also ran the real reload suite with leak checks.
  The Debian package was extracted and compared to the tested binary.
- [x] Cross-compiled macOS x86_64 with Clang and Linux aarch64 with GCC 14.
  Ran test/http_live.py in both server modes and test/reload.py under
  Rosetta and QEMU user mode 10.0.13. This does not verify native performance
  or cross-target Pack linking. The native macOS and Linux hosts ran Pack.
- [x] Built the scratch image on rootless Docker. With external networking
  disabled, requested reload via docker exec and compared the HTTP response
  byte-for-byte through a helper sharing the container network namespace.
  The image ran with UID and GID 65534. The staged Homebrew check loaded
  the local Ruby class with brew ruby and a temporary prefix. The source
  fetch and system links were deliberately left untouched.
- [ ] Native secondary hardware, hosted CI, physical phone scanning,
  installed service lifecycle and multi-day production workloads remain open.
