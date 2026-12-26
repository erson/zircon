# Running Zircon

Run commands from the repository root after `make`. The native server speaks HTTP/1.x.
Its working directory determines relative paths. Restart it after replacing the
web root directory itself because each handler keeps an open directory descriptor.

## Static content

Use `bin/zircon check --config conf/server.conf` before starting. The accepted
limits are 1–65535 for port, 1–86400 seconds for timeout and 256–1048576 bytes
for max_request_size. Only IPv4 literals are accepted. Unknown keys are errors.
The initial configuration uses the existing `www` directory.

Use regular files below the root. Symlink traversal is disabled. Prepare
compressed copies with `gzip -c www/index.html > www/index.html.gz` and
`brotli -c www/index.html > www/index.html.br`. Publish complete copies
alongside the original and refresh them on each change. The server skips older
copies by modification time in seconds. It does not check compressed contents.
Brotli wins ties with gzip. Ranges refer to the selected representation.

A GET can request one byte range. Multipart and If-Range requests get the full
representation. Cache validators include a weak ETag and Last-Modified.
If-Modified-Since matches the exact date returned by the server.
Pipelining and request bodies are unsupported.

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
with Caddy's local CA certificate. With no upstream variable only port 8000 is used.

To drain the first instance, run
`ZIRCON_UPSTREAMS=127.0.0.1:8001 caddy reload --config conf/Caddyfile`.
Wait for active transfers to finish before restarting that instance. Restore
both addresses with the same reload command. Reload applies to Caddy.
The C process reads its own config at startup.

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
resident memory, requests per second, p95 server duration and HTTP errors.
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
- The HEAD-only Homebrew formula tracks main. Once merged, use
  `brew install --HEAD --formula ./Formula/zircon.rb` with a Homebrew setup
  that supports local formulae, or copy it to your own tap.
- GitHub Actions builds and tests on Ubuntu and macOS when enabled. Version
  tags starting with v create a draft release with archives and a Debian package.
