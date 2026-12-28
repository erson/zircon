# Zircon operator and developer guide

This describes the development tree. Build with `make` on macOS or Linux.
Run `bin/zircon .` in a directory with index.html, or use `bin/zircon www`
from this checkout. Press Ctrl+C to stop. The server prints its bound URL
after listening. Default startup uses one loop on 127.0.0.1:8000. A conflict
fails startup. `--port auto` asks the kernel for an ephemeral port.

## Local development

```sh
bin/zircon docs/site --live --open --port auto --domain guide.localhost
bin/zircon www --keep-alive --inspect --health --metrics
bin/zircon www --latency 250ms --bandwidth 512kbps
bin/zircon www --bind ::1 --port auto
```

- `--domain` advertises a lowercase .localhost name. The browser must
  support localhost subdomains. This does not change DNS or restrict Host.
- `--open` invokes macOS open or desktop Linux xdg-open once. Headless
  Linux prints a diagnostic. Use --browser PROGRAM to launch a specific executable or --open-path /page.html to open a local path. `--qr` uses the optional qrencode program.
  A loopback QR works only on the same device. Only use
  `bin/zircon docs/site --bind 0.0.0.0 --qr` on a trusted network.
  That explicitly exposes every IPv4 interface, including VPNs. Choose a
  specific interface address for narrower sharing. IPv6 sockets are v6-only.
- `--live` watches one root with inotify on Linux or kqueue on macOS.
  Watch setup failures and trees exceeding 96 macOS watches fall back to
  scans every 350 ms. Hidden entries and symbolic links are skipped.
  Two matching metadata scans debounce saves. Regular HTML up to 2 MiB
  receives a same-origin script in memory. These responses bypass variants,
  range handling, validators and custom headers. The client polls
  /__zircon/version every 500 ms, retries after disconnects and reloads on
  restart. CSS-only changes refresh same-origin stylesheet links after load.
  Import graphs, inline CSS and integrity attributes can require a full reload.
  No client script or watcher runs by default.
- `--inspect` writes completed request summaries to stderr. Queries,
  cookies, authorization and arbitrary header values are omitted. IP and
  path remain visible. In a terminal, enter `/text` to filter, `/` to reset,
  `p` to pause or resume, `c` to clear, or `q` to quit. Commands use Enter.
  Use `--json-log` alone for machine collection. Diagnostics also use stderr.
- `--network 3g` and `--network 4g` set both delay and rate. Later switches
  override earlier values. Delay is 0–60000 ms. Rate is decimal kbps in
  multiples of eight through 10000000, with zero disabling the cap. File
  bodies are paced per connection, with an initial 20 ms burst. See
  [network simulation](operations.md#network-simulation).

### Mock files

```sh
mkdir -p api
printf '%s\n' '[{"id":1}]' >api/users.json
printf '%s\n' 'status=201' 'method=POST' 'delay=120ms' 'X-Source: demo' >api/users.conf
bin/zircon docs/site --mock api --spa
# From a second shell
curl -i -H 'Content-Type: application/json' -d '{"name":"Ada"}' http://127.0.0.1:8000/api/users
```

A trusted directory outside the site supplies exact routes. /api/users reads
users.json. Optional sibling .conf files accept one setting per line as above,
up to 1023 bytes. Default GET includes HEAD. A single method setting can select POST,
PUT, PATCH or DELETE. The server consumes a Content-Length body for
these methods under /api/ and ignores its contents. Headers and body
together must fit max_request_size (8192 bytes by default). Requests
exceeding this budget receive 413. Chunked requests and Expect handshakes
are unsupported. Custom response fields use X- names. Use ordinary
JSON response codes such as 200, 201, 400 or 503. The JSON fixture format excludes 204, 205, 206 and 304.
JSON is served verbatim.
The /api/ prefix wins over redirects, files and SPA. Missing fixtures use
the normal 404 path. A missing final segment falls back to a sibling [id].json and its optional [id].conf. The response is static. No substitution or storage of submitted data.

## Configuration

`bin/zircon init` creates zircon.conf exclusively. Load it explicitly with
`bin/zircon check --config zircon.conf` and `bin/zircon --config zircon.conf`.
Paths are relative to the working directory. Global options precede site
sections. Booleans are true/false or 1/0. CLI overrides file settings.
The [sample](../conf/server.conf) covers the ordinary keys. Additional
global settings include domain, latency, bandwidth, mock, health, metrics,
json_log, min-workers, max-workers and default_site.

```ini
port = 8000
keep_alive = true
[site:guide.localhost]
root = docs/site
json_log = true
cors_origin = https://app.example, https://admin.example
cors_methods = GET, HEAD
cors_headers = Content-Type, Range
cors_expose = ETag, Content-Range
cors_credentials = true
[site:app.localhost]
root = www
spa = true
immutable = true
bandwidth = 512kbps
```

Up to 16 DNS names, matched case-insensitively without the port. Unknown
hosts receive 421 unless a global default_site names a configured site.
Each site requires its own root. Site flags spa, clean_urls, immutable and
CORS are independent. Place those options and root only inside site sections in multi-site mode. Global json_log enables every site. Per-site bandwidth
overrides the global rate when nonzero. Live and mock require one ordinary
root. CORS defaults off. Static-file policies accept explicit HTTP(S) origins
and GET or HEAD, including OPTIONS preflight. The defaults after setting
cors_origin are the methods and header lists above with credentials off.

### Root rules

These trusted control files are read when handlers initialize. Reload
after edits. Each root accepts 64 combined entries. An exact path or a final
asterisk matches the requested path before clean URL resolution.

```text
# _headers
/assets/*
  Cache-Control: public, max-age=31536000, immutable
/*
  X-Content-Type-Options: nosniff
  X-Project: guide
```

Matching static file fields accumulate in order. Last Cache-Control wins,
except 416 remains no-store. Custom fields are limited to X- names,
Link, Content-Language and Cache-Control. Built-in protections remain.
Combined custom fields are bounded to 2047 bytes.

```text
# _redirects
/old-page /new-page 301
/docs/* /guide/:splat 302
```

First match wins. Destinations are local absolute paths. Optional :splat goes
at the end. Codes 301, 302, 307 and 308 are supported. A destination query
replaces the original, otherwise the query is retained. Startup probes for
redirect cycles. Avoid overlapping wildcard chains and verify representative
URLs. Redirects precede operational paths, live endpoints and static routing.

### Operations

`--workers N` selects fixed threads (0 uses detected cores up to 64).
`--min-workers 1 --max-workers 4` enables experimental scaling instead.
The supervisor samples open connections once per second, adds one worker
at 32 per worker and retires one below eight per remaining worker. A four
sample cooldown follows each change. Idle clients count toward load.
Reserve descriptors for sockets, open files, cache, watches and reload overlap.

Run `bin/zircon reload` from the directory where the server was launched.
If multiple instances share that directory, select one with
`bin/zircon reload PID`. Both forms return success after the server accepts
the new configuration. A rejection keeps the previous configuration.
With workers the command waits until the retired generation drains.
A ten-second timeout means the outcome is unknown. Check the server log.

Discovery uses private Unix datagram sockets in /tmp/zircon-UID and the
launch directory’s device and inode. The client must share the server's
user and temporary directory namespace. A crashed instance can leave a
stale socket, which discovery skips. If the directory cannot be created,
the server still accepts SIGHUP. Use systemctl reload for a systemd unit
with PrivateTmp. Signals alone do not acknowledge the result.
New roots, rules and TLS contexts must initialize before switching.
Listener, TLS enablement, worker bounds and live root changes require restart.
A draining generation has about five seconds to finish active transfers.
Idle keep-alive connections are closed. Longer downloads may be interrupted.
Repeated signals may coalesce.

`--health` enables /healthz (process) and /readyz (open root still accessible).
`--metrics` enables /metrics for direct loopback clients. Deny external access
at proxies. Counters cover completed responses, body bytes, compression,
status classes, descriptor cache, connections and uptime. The histogram
measures server processing through completion, excluding network receipt
at the client. Scrapes include earlier operational requests. HTTP/2 timing
uses stream completion. Use [dashboard instructions](operations.md#terminal-metrics)
for local CPU and RSS.

### Optional HTTPS

```sh
make tls
bin/zircon-tls docs/site --cert /path/to/chain.pem --key /path/to/key.pem
```

Requires pkg-config, OpenSSL with TLS 1.3 support and nghttp2 development
files. Configure cert and key together. Use an unencrypted key outside
the root with owner-only read access. One certificate chain covers all
sites. ALPN offers h2 and http/1.1. TLS minimum is 1.2. Reload after replacing
both files. TLS mode requires default 8192-byte request limits and excludes
mock and simulation. HTTP/2 supports up to 32 concurrent streams per
connection, bodyless requests, library flow control and GOAWAY on drain.
This is experimental. Keep [Caddy](operations.md#local-https-http2-and-load-balancing)
as the established proxy option. Minimal builds require neither library.

## Offline tools

Keep bin/zircon-tools beside the binary. Python 3.10+ is needed for the tools.
Doctor reports confirmed errors separately from heuristic warnings. Use
`bin/zircon doctor docs/site --json` for automation and add `--strict`
to fail on warnings. Exit 0 means accepted, 1 indicates findings, 2 covers
usage or JSON inspection failure. Dynamic routes and unused assets cannot be
inferred reliably. See [packaging](operations.md#site-inspection-and-packaging).

```sh
bin/zircon snapshot create --root dist --name v1
bin/zircon snapshot create --root dist --name v2
bin/zircon snapshot list --root dist
bin/zircon snapshot info v1 --root dist
bin/zircon snapshot diff v1 v2 --root dist
bin/zircon rollback v1 --root dist --dry-run
bin/zircon rollback v1 --root dist
bin/zircon snapshot prune --root dist --keep 5 --dry-run
```

Stop writers first. Run from outside dist, since directory exchange leaves
existing working directories and open descriptors attached to the previous
tree. Reload or restart servers afterward. Default root is the current
directory. History lives in the private sibling .zircon-dist. Never serve
the parent directory. Content is deduplicated by SHA-256. Checksums detect
accidental corruption, without providing authentication. Links and special
files are rejected. Ordinary access modes and file mtimes are restored.
Owner, ACLs, extended attributes and hard-link identity are outside scope.

Rollback verifies the manifest and objects, copies into a private staging
tree, verifies copies, then uses atomic directory exchange on supported
macOS or Linux filesystems. Unsupported exchange fails without removing
the original. The printed recovery directory holds the old tree after
exchange. Inspect any recovery directories left after interruption.
Prune only removes old manifests and unreferenced objects. It never
removes recovery trees. Budget for a complete extra copy during rollback.
Keep a separate backup for storage loss and concurrent writer failures.

## Build discovery

`zircon preview [PROJECT]` serves an existing build, opens a browser and
watches files. It never runs a build script. Use --no-open, --port,
--spa or --no-spa to override defaults. Vite and Vue use dist, React uses
build or dist, Flutter Web uses build/web, Astro uses dist, Next.js static
exports use out and Hugo uses public. Client-side apps default to SPA routing.
Detection uses conventional project markers, not custom output paths.
For a custom location use `zircon ./path/to/output --live --port auto`.

`zircon worktrees` discovers built Git checkouts. Each child listens on its
own kernel-assigned loopback port. Browser-friendly branch labels are sanitized
and deduplicated. Use the printed numeric URL where .localhost does not resolve.
URLs change between runs. Ctrl+C closes the children.

`zircon doctor dist --report` writes zircon-report/zircon.html and zircon.json.
Specify a different directory after --report to change the destination.
Existing files with these names are replaced. Reports belong outside the site.
Errors fail by default. Use --strict for warnings too, or set --max-warnings
and --max-errors to explicit counts. Missing metadata is a warning. Unreferenced
static files are candidates for review, not safe deletions. JavaScript references
are not evaluated. Checks cover static markup, not runtime accessibility.

## Sharing a build

For a teammate on the same OS and architecture, use
`zircon pack examples/dist -o sample --name Postcard --app-version 1.0`.
Run `./sample --about` for the label and `./sample --verify` to check
decompression, zlib checksums and file lengths. This detects corruption.
Verify the origin separately before executing anything.

Use `--target macos-arm64` on Apple silicon. For Linux x64 from an ARM
host, run `tools/pack-image.sh` in the matching source checkout once with
Docker and amd64 emulation. Then use
`zircon pack examples/dist --target linux-x64 -o postcard-linux`.
The local image contains the linker and runtime. Linking uses no network.
The result requires a compatible glibc Linux system.

For short-lived testing on a trusted private network, install Caddy with
basic_auth support and qrencode. Run `zircon share examples/dist --seconds 300`.
On hosts with several private IPv4 addresses choose one with --bind.
Use only a LAN interface without forwarding, proxies or tunnels. The QR
contains the URL. Compare the temporary certificate fingerprint on a trusted
channel before entering the separate generated credentials. If the client
cannot verify the fingerprint, stop. No certificate is installed for you.
Ctrl+C revokes access. Expiry stops the proxy. Killing the supervisor
forcibly can leave a Caddy process behind. Use only public files.
This mode uses Caddy for TLS and authentication and Zircon on loopback.

## Request traces

From a project with a built site run `zircon record`, browse the printed URL,
then press Ctrl+C. Run `zircon replay session.json` from the same project.
Use `--root examples/dist` on both commands for the included example.
Record keeps up to 10,000 successful GET/HEAD requests to literal static files
or the home page, in completion order. It stores method, file number and a
digest of the filename list. Anyone with that list can infer visited files.
Treat traces as private. Replay requires the same filenames and checks for
HTTP 200 against a new loopback server. It omits headers, bodies, original
paths, query strings and timing. Existing traces are never overwritten.
