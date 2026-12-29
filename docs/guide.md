# Zircon operator and developer guide

Run `make` in the repository on macOS or Linux. Run `bin/zircon www` to serve the sample site.
To serve another directory, replace `www` with its path. Choose a directory that contains only public files.
If you use `.`, Zircon serves the current directory. Never serve the repository root.
The server prints its URL when it starts. Press Ctrl+C to stop it.

By default, Zircon uses one event loop and listens on `127.0.0.1:8000`.
If another process uses that port, the server cannot start.
Use `--port auto` to let the kernel select a free port.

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
  Linux prints a diagnostic. Use --browser PROGRAM to select a browser. Use --open-path /page.html to open a local path. `--qr` uses the optional qrencode program.
  A loopback QR works only on the same device. Only use
  `bin/zircon docs/site --bind 0.0.0.0 --qr` on a trusted network.
  That explicitly exposes every IPv4 interface, including VPNs. Choose a
  specific interface address for narrower sharing. IPv6 sockets are v6-only.
- `--live` watches one root with inotify on Linux or kqueue on macOS.
  Watch setup failures and trees exceeding 96 macOS watches fall back to
  scans every 350 ms. Zircon skips hidden entries and symbolic links.
  Two matching metadata scans debounce saves. Regular HTML up to 2 MiB
  receives a same-origin script in memory. These responses bypass variants,
  range handling, validators and custom headers. The client polls
  /__zircon/version every 500 ms, retries after disconnects and reloads on
  restart. CSS-only changes refresh same-origin stylesheet links after load.
  Import graphs, inline CSS and integrity attributes can require a full reload.
  No client script or watcher runs by default.
- `--inspect` writes completed request summaries to stderr. Zircon omits queries, cookies, authorization data and arbitrary header values.
  The IP address and path remain visible. In a terminal, enter `/text` to filter, `/` to reset,
  `p` to pause or resume, `c` to clear, or `q` to quit. Press Enter after each command.
  Use `--json-log` alone for machine collection. Diagnostics also use stderr.
- `--network 3g` and `--network 4g` set both delay and rate. Later switches
  override earlier values. Delay is 0–60000 ms. Rate is decimal kbps in
  multiples of eight through 10000000, with zero disabling the cap. Zircon limits the transfer rate for each connection after an initial 20 ms burst. See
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
exceeding this budget receive 413. Zircon does not support chunked requests or Expect handshakes. Custom response fields use X- names. Use ordinary
JSON response codes such as 200, 201, 400 or 503. The JSON fixture format excludes 204, 205, 206 and 304.
Zircon sends the JSON without changes.
The /api/ prefix wins over redirects, files and SPA. Missing fixtures use
the normal 404 path. A missing final segment falls back to a sibling [id].json and its optional [id].conf. The response is static. Zircon does not substitute or store the submitted data.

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

Each handler reads these trusted control files at startup. Reload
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
except 416 remains no-store. Zircon accepts custom fields with X- names,
Link, Content-Language and Cache-Control. Built-in protections remain.
All custom fields together must fit in 2047 bytes.

```text
# _redirects
/old-page /new-page 301
/docs/* /guide/:splat 302
```

First match wins. Destinations are local absolute paths. Optional :splat goes
at the end. Zircon supports codes 301, 302, 307 and 308. If the destination includes a query, it replaces the original query.
Otherwise, Zircon keeps the original query. Zircon checks for redirect cycles at startup.
Avoid overlapping wildcard chains. Check representative URLs. Redirects precede operational paths, live endpoints and static routing.

### Operations

`--workers N` selects fixed threads (0 uses detected cores up to 64).
`--min-workers 1 --max-workers 4` enables experimental scaling instead.
The supervisor samples open connections once per second, adds one worker
at 32 per worker and retires one below eight per remaining worker. A four
sample cooldown follows each change. Idle clients count toward load.
Reserve descriptors for sockets, open files, cache, watches and reload overlap.

Run `bin/zircon reload` from the directory where you started the server.
If multiple instances share that directory, select one with
`bin/zircon reload PID`. Both forms return success after the server accepts
the new configuration. A rejection keeps the previous configuration.
With workers the command waits until the retired generation drains.
A ten-second timeout means the outcome is unknown. Check the server log.

Discovery uses private Unix datagram sockets in /tmp/zircon-UID and the
startup directory’s device and inode. The client must share the server's
user and temporary directory namespace. A crashed instance can leave a
stale socket, which discovery skips. If the directory cannot be created,
the server still accepts SIGHUP. Use systemctl reload for a systemd unit
with PrivateTmp. Signals alone do not acknowledge the result.
New roots, rules and TLS contexts must initialize before switching.
Listener, TLS enablement, worker bounds and live root changes require restart.
A draining generation has about five seconds to finish active transfers.
Zircon closes idle keep-alive connections. It may interrupt longer downloads.
Repeated signals may coalesce.

`--health` enables /healthz (process) and /readyz (open root still accessible).
`--metrics` enables /metrics for direct loopback clients. Zircon refuses the
request when it has a common proxy field such as X-Forwarded-For, Forwarded or Via.
Deny external access at proxies. Counters cover completed responses, body bytes, compression,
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

Keep `bin/zircon-tools` beside the executable. The tools require Python 3.10 or later.
Doctor lists errors and possible problems separately. Use `bin/zircon doctor docs/site --json` for automation.
Add `--strict` to fail on any warning.

| Exit code | Meaning |
| --- | --- |
| 0 | The site meets the thresholds. |
| 1 | The findings exceed a threshold. |
| 2 | The command arguments are invalid or the JSON inspection failed. |

Doctor cannot reliably identify dynamic routes or unused files.
See [packaging](operations.md#site-inspection-and-packaging).

**The rollback command without `--dry-run` replaces the site.**
Stop all programs that write to the site before you restore it.
Run these examples from outside `dist`.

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

By default, Zircon uses the current directory as the site root.
For `dist`, Zircon stores history in the private directory `.zircon-dist` beside the site.
Never serve the parent directory. Zircon uses SHA-256 to store identical content only once.
Checksums detect accidental corruption. They do not prove who created the snapshot.

Zircon rejects links and special files. It restores ordinary access modes and file modification times.
It does not restore owners, ACLs, extended attributes or hard-link identity.

Allow space for a complete extra copy. Rollback follows these steps.

1. Zircon checks the manifest and stored objects.
2. It copies the files into a private staging directory.
3. It checks the copies.
4. It exchanges the directories atomically on supported macOS and Linux file systems.
   If the file system lacks this operation, rollback fails and leaves the original directory in place.

Zircon prints the recovery directory that contains the old files.
Existing working directories and open descriptors still refer to those files.
Reload or restart the servers after the exchange.
If rollback stops unexpectedly, inspect the recovery directories.

Prune deletes only old manifests and unreferenced objects. It keeps all recovery directories.
Keep a separate backup in case storage fails or another program writes to the site during rollback.

## Build discovery

`zircon preview [PROJECT]` serves an existing build, opens a browser and
watches files. It never runs a build script. Use --no-open, --port,
--spa or --no-spa to override defaults. Zircon uses the following default directories.

| Project | Build directory |
| --- | --- |
| Vite, Vue, Astro | `dist` |
| React | `build` or `dist` |
| Flutter Web | `build/web` |
| Next.js static export | `out` |
| Hugo | `public` |

Zircon uses SPA routing by default for client-side apps. It checks standard project files to find the build.
For a custom directory, use `zircon ./path/to/output --live --port auto`.

Run `zircon worktrees` to compare builds from Git worktrees.
Zircon gives each preview a unique hostname based on the branch name.
The kernel selects a separate loopback port for each preview.
If your system cannot resolve `.localhost`, use the numeric URL that Zircon prints.
URLs can change between runs. Press Ctrl+C to stop the previews.

### Doctor reports

Run `zircon doctor dist --report` to write `zircon.html` and `zircon.json` in `zircon-report`.
Zircon replaces existing reports with these names.
To change the destination, specify a directory after `--report`. Keep reports outside the site.

By default, errors cause the check to fail. Missing metadata produces a warning.
Use `--strict` to fail on warnings too. Use `--max-warnings` and `--max-errors` to set limits.
Inspect each file before you delete it. Doctor does not evaluate JavaScript references.
It checks static markup and cannot assess accessibility at runtime.

### Watch a build directory

Start Doctor after the first build creates your output directory.

```sh
zircon doctor dist --watch --report reports/current --max-file-bytes 512KiB
```

Doctor checks the site immediately. It then polls file metadata every
half second and checks the site again after two matching samples of a
changed directory. If your build removes the directory, Doctor waits
for it to return. A build that changes files continuously can delay the
next check.

Each completed check replaces the HTML and JSON reports. Refresh the
HTML page to see the latest results. To compare each build with the same
saved report, add `--compare reports/before/zircon.json`. Keep reports
outside the watched site.

Use `--watch --json` to stream one JSON object per check on stdout.
Doctor keeps watching after a failed check. Press Ctrl+C to stop.
The exit status is 0 if the last completed check passed or 1 if it failed.

### Compare two builds

Save a Doctor report before you change the site. Run Doctor again after
you rebuild the same directory.

```sh
zircon doctor dist --report reports/before
# Rebuild dist here.
zircon doctor dist --compare reports/before/zircon.json --report reports/after
```

Keep both report directories outside the site. Use separate directories
so you can inspect the original results. You can also use the JSON printed
by an earlier `--json` run as the comparison file.

Doctor subtracts the previous values from the current values. For example,
`Bytes: -2048` means the site shrank by 2 KiB. The comparison covers
original and estimated compressed bytes, files, valid links and broken
links. It lists new and resolved errors and warnings even when the counts
stay the same. Doctor matches the full message, including paths and line
numbers. Moving a link to another line can produce a resolved finding
and a new one.

With `--json`, read `comparison.delta`, `comparison.new` and
`comparison.resolved`. Each of the last two contains `errors` and
`warnings` arrays. The current report can serve as the next comparison
file. Earlier comparisons and size limits do not carry over.

Comparing reports does not change the exit status for current findings.
Existing errors still count. To fail a build on size, set a limit below.

### Size budgets for CI

Use any combination of these limits to fail a build that grows too large.

```sh
zircon doctor dist --max-bytes 5MiB --max-compressed-bytes 2MiB \
  --max-file-bytes 512KiB --report --json
```

Use a nonnegative whole number of bytes or add a suffix such as `KiB`,
`MiB` or `GiB`. One KiB is 1,024 bytes. A size equal to the limit passes.
If any size exceeds its limit, Doctor writes the reports and exits with
status 1, even when the warning and error counts are within their limits.

| Option | What Doctor measures |
| --- | --- |
| `--max-bytes` | Total size of the original site files |
| `--max-compressed-bytes` | Estimated size of the whole site after compression |
| `--max-file-bytes` | Size of each original file |

Doctor excludes `_headers`, `_redirects` and paired `.gz` and `.br` copies
from the original sizes. The compression estimate uses fresh variants or
a local gzip estimate for eligible text files of at least 1 KiB. It counts
other files at their original size. A single page may load only part of the site.

With a limit set, JSON includes a `budgets` array. Each entry gives the
metric, measured bytes, limit in bytes and an `exceeded` flag. For the file
limit, Doctor lists every oversized path or the largest file when all fit.

## Precompress a build

Run Optimize on a finished public build. Stop any process that writes to
the directory while Optimize runs. Use a dry run first to measure savings
without writing files to the site.

```sh
zircon optimize dist --dry-run
zircon optimize dist
zircon doctor dist
```

Optimize keeps each original and adds smaller compressed copies beside it.
For example, it can create `app.js.gz` and `app.js.br`. Zircon selects a
fresh copy when the client accepts that encoding. The server needs no
compressor at request time.

| Option | Behavior |
| --- | --- |
| `--format auto` | Use Python's gzip support and the `brotli` command if installed. This is the default. |
| `--format gzip` | Create only gzip copies. |
| `--format br` or `--format both` | Require the `brotli` command on PATH. Fail before writing if it is missing. |
| `--min-size 4KiB` | Process files of at least 4 KiB. The default is 1 KiB. |
| `--json` | Print counts and transfer estimates as JSON. |

Eligible extensions are `.html`, `.htm`, `.css`, `.js`, `.mjs`, `.json`,
`.webmanifest`, `.svg`, `.xml`, `.txt` and `.wasm`. Optimize rejects hidden
entries and symbolic links. It treats nonempty copies with modification
times at least as recent as the original as current. It does not verify
their contents. If your build preserves timestamps, use a clean output
directory. Optimize replaces stale copies one at a time after successful
compression. If compression would not reduce the size, it leaves any old
copy untouched.

The report counts eligible originals once. For each one, `transfer_bytes`
uses the smallest size among the original and the selected formats.
`saved_bytes` estimates the best possible transfer reduction. Actual
transfers depend on the client's encoding preferences. Extra copies use
additional disk space.

## Sharing a build

For a teammate on the same OS and architecture, use
`zircon pack examples/dist -o sample --name Postcard --app-version 1.0`.
Run `./sample --about` for the label and `./sample --verify` to check
decompression, zlib checksums and file lengths. This detects corruption.
Check the source of the executable before you run it.

Use `--target macos-arm64` on Apple silicon. For Linux x64 from an ARM
host, run `tools/pack-image.sh` in the matching source checkout once with
Docker and amd64 emulation. Then use
`zircon pack examples/dist --target linux-x64 -o postcard-linux`.
The local image contains the linker and runtime. Linking uses no network.
The result requires a compatible glibc Linux system.

### Temporary access on a private network

Use only public files on a trusted LAN. Do not use an interface with forwarding, proxies or tunnels.
Caddy provides TLS and authentication. Zircon listens on loopback.

1. Install Caddy with `basic_auth` support. Install `qrencode`.
2. Run `zircon share examples/dist --seconds 300`.
   If the host has several private IPv4 addresses, specify one with `--bind`.
3. Open the URL on the other device. The QR code contains only the URL.
4. Compare the certificate fingerprint on that device with the fingerprint from Zircon over a trusted channel.
   **Stop if you cannot check the fingerprint or if the values differ.**
5. Enter the credentials that Zircon generated.

Zircon does not install a certificate on your device.
Press Ctrl+C to revoke access early. The proxy stops when the time limit expires.
If you force the supervisor to stop, Caddy may continue to run.

## Request traces

1. Run `zircon record` in a project that contains a build.
2. Open the URL that Zircon prints. Browse the site.
3. Press Ctrl+C to save the trace.
4. Run `zircon replay session.json` in the same project.

To use the sample site, add `--root examples/dist` to both commands.
Zircon never overwrites an existing trace.

Record keeps up to 10,000 successful GET and HEAD requests for static files or the home page.
It records requests in the order they finish. It stores the method, file number and a digest of the filename list.
It omits headers, bodies, original paths, query strings and timing.

Keep traces private. Anyone with the same filename list can infer which files you visited.
Replay requires the same filenames. It starts a new loopback server and checks each response for HTTP 200.
