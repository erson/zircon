# Running Zircon

Run commands from the repository root after `make`. The default binary speaks HTTP/1.x. See the [operator guide](guide.md) for the optional TLS build.
Its working directory determines relative paths. Reload or restart it after replacing the
web root directory itself because each handler keeps an open directory descriptor.

## Static content

Use `bin/zircon check --config conf/server.conf` before starting. The accepted
limits are 1–65535 for port, 1–86400 seconds for timeout and 256–1048576 bytes
for max_request_size. max_client_connections accepts 0–10000 connections for each worker
and remote client. The default is 64 and 0 removes the limit. Zircon accepts IPv4 and IPv6 literals. Port auto uses a kernel-selected port. Unknown keys are errors.
The initial configuration uses the existing `www` directory.

Use regular files below the root. Zircon does not follow symbolic links. Prepare
compressed copies with `gzip -c www/index.html > www/index.html.gz` and
`brotli -c www/index.html > www/index.html.br`. Publish complete copies
alongside the original and refresh them on each change. The server skips older
copies by modification time including nanoseconds. It does not check compressed contents.
Brotli wins ties with gzip. Ranges refer to the selected representation.

A GET can request one byte range. Multipart and If-Range requests get the full
representation. Cache validators include a weak `ETag` and `Last-Modified`.
`If-Modified-Since` matches the exact date returned by the server.
The static server does not support pipelining or request bodies.

## Routing and caching

All three switches default to off. Set them in the config with `true` or `false`,
or enable them on the command line. Use `check` to inspect the effective values.

| CLI | Config | Behavior |
| --- | --- | --- |
| `--clean-urls` | `clean_urls` | Try `/about.html` for `/about`. A trailing slash does not select a directory index. |
| `--spa` | `spa` | Serve the root `index.html` for routes whose last component has no dot, including trailing slashes. |
| `--immutable` | `immutable` | Send `public, max-age=31536000, immutable` for fingerprinted JS and CSS. |

With both routing options enabled, an existing HTML page wins. If it is missing,
Zircon tries the SPA entry point. The URL stays unchanged. The root always maps
to `index.html`. Missing files such as `/app.js` return 404. Disallowed extensions
return 403. With --mock the /api/ prefix takes priority over SPA.

A fingerprint consists of a dot or dash followed by at least eight hexadecimal
digits immediately before `.js` or `.css`, as in `app.12ab34cd.js`. Zircon checks
only the name. Reusing a URL can leave clients with old content for a year.
Other successful responses use `no-cache` so clients can revalidate.

Place regular files named `403.html`, `404.html` or `500.html` in the root to
customize errors. Zircon preserves the status, sends `no-store` and omits the
body for HEAD. Missing or unreadable pages fall back to plain text. Use
root-relative links in these pages and in SPA entry points.

## Local HTTPS, HTTP/2 and load balancing

Run each server in its own terminal, then start Caddy 2 in a third terminal.

```sh
bin/zircon serve --port 8000 --keep-alive
bin/zircon serve --port 8001 --keep-alive
ZIRCON_UPSTREAMS="127.0.0.1:8000 127.0.0.1:8001" caddy run --config conf/Caddyfile
```

The default site is https://localhost:8443 with TLS 1.3 and HTTP/2 or HTTP/1.1.
Caddy manages a local certificate. The sample disables automatic trust-store
installation. Use `curl --cacert /path/to/local/root.crt --http2 https://localhost:8443/`
with Caddy's local CA certificate. Without an upstream variable, Caddy uses only port 8000.

To drain the first instance, run
`ZIRCON_UPSTREAMS=127.0.0.1:8001 caddy reload --config conf/Caddyfile`.
Wait for active transfers to finish before restarting that instance. Restore
both addresses with the same reload command. Reload applies to Caddy.
Use `bin/zircon reload PID` to reload the C server separately.

Zircon sees the proxy as the client and exempts 127.0.0.1 from rate limiting.
Apply client policies at the proxy before considering external access. The
sample binds to loopback. Caddy emits access logs that can include request URIs.

## Terminal metrics

```sh
bin/zircon serve --json-log >server.log 2>access.jsonl &
pid=$!
python3 tools/dashboard.py "$pid" access.jsonl
# After leaving the dashboard
kill "$pid"
```

The dashboard reads new JSON records for completed responses and reports CPU,
resident memory, requests per second, p99 server duration and HTTP errors.
Duration covers the first read through the last socket write. Diagnostics
can also appear on stderr. Place logs outside the web root.

## Build options and packages

- Linux defaults to epoll. Install liburing development headers and run
  `make uring` for a separate experimental readiness polling build. Use the
  default binary where the kernel or container disallows io_uring.
- Build a non-root static image with `docker build -t zircon .` and run it
  with `docker run --rm -p 127.0.0.1:8000:8000 zircon`.
- On Debian or Ubuntu run `tools/deb.sh 0.1.0` with your chosen version.
  The package includes sample files under `/usr/share/zircon/www`.
- Follow the [manual release steps](release.md) for packaging and checksums.

## Site inspection and packaging

Doctor inspects HTML href, src, poster and simple srcset references, plus
literal url() and @import references in CSS files. It skips data-URL
srcsets, external URLs and fragment-only links. JavaScript routes, inline
styles, escaped CSS values and SPA fallbacks need manual checks. On sites
without .js files it flags selected assets with no static reference for
review. Never remove files solely because of that warning. Common binary
signatures can reveal MIME mismatches. This is a heuristic. Missing index.html, invalid paths
and broken links return a nonzero exit status. Images over 1 MiB and missing
fresh gzip or Brotli copies for text assets at least 1 KiB produce warnings.
The size estimate uses gzip on those uncompressed text assets.
Doctor and Pack compare decompressed gzip content against the original.
Brotli freshness checks use timestamps only. Pack checks `_headers` and
`_redirects` with the server before embedding those control files.

Pack only a trusted build directory. Keep its contents stable while Pack runs.
Include `index.html`. Exclude secrets. Anyone can extract the files from the executable.

Before you run Pack, exclude these items from the build directory.

- Hidden files and symbolic links
- Outdated compressed copies
- Paths with spaces, query delimiters or fragment delimiters
- Files with unsupported extensions

The executable uses its embedded site directory. It rejects `--config` and overrides of the site directory.
Allow enough temporary space for the entire site. Extraction uses a fixed-size buffer.
The executable removes the private directory on normal exit.
A crash or SIGKILL can leave the directory under `/tmp/zircon-site-*`.
Build a separate executable for each [target platform](guide.md#sharing-a-build).

## Network simulation

Set `network = 3g` or pass `--network 3g` to delay headers by 300 ms and
pace file bodies at approximately 100,000 bytes/s per connection. The 4g
profile uses 60 ms and 1,000,000 bytes/s. The default is off. Each transfer
starts with a 20 ms chunk and subsequent chunks wait for event-loop ticks.
Small responses may fit in one chunk. This local approximation omits packet
loss, upload shaping, shared bandwidth and transport handshakes.
