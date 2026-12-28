# Architecture and decision notes

1. main.c reads file options before overrides. listener.c owns address
   conversion and kernel port selection. Zircon accepts a systemd socket only if the process ID, socket type, address and port match.
   control.c binds a private per-process Unix socket for acknowledged
   reload. The main loop receives the message and coordinates the same
   generation change as SIGHUP. Only local control clients use this path.
2. server_async.c runs one event loop. In worker mode each thread owns
   an event loop, a duplicate of the bound socket and a connection handler.
   A fully prepared pool takes over accepts before the previous pool drains.
   Worker counters are atomic. A mutex protects the rate limiter that all workers share.
3. connection.c owns client lifetimes. Each client has a bounded input
   buffer allocated with the connection. Ordinary static headers reuse
   that storage after parsing. Each file has its own offset. The handler closes files on reset or teardown. A handler owns directory descriptors and
   16 cache slots. The handler caches only files directly under the root. Each hit uses
   no-follow metadata checks, matches root, name, device, inode and change
   timestamp, then duplicates the descriptor. Nested paths walk openat
   components. Memory mapping mutable site files would risk SIGBUS after
   truncation. See [measurements](benchmarks.md).
4. rules.c loads control files. cors.c checks explicit origin lists.
   live.c publishes debounced revision counters. TLS uses OpenSSL and
   nghttp2 in an optional build. Each stream owns its request and file
   until completion or cancellation. The adapter reuses static response
   selection and translates headers without forwarding Connection.
5. Python runs offline commands and local benchmark clients. Pack links
   the same server archive and expands embedded data through zlib.
   Extracting allows all ordinary routing and file logic to stay shared.

## References and tradeoffs

- [HTTP semantics](https://www.rfc-editor.org/rfc/rfc9110),
  [caching](https://www.rfc-editor.org/rfc/rfc9111),
  [HTTP/1.1](https://www.rfc-editor.org/rfc/rfc9112) and
  [HTTP/2](https://datatracker.ietf.org/doc/html/rfc9113) guide the
  supported subset. The [nghttp2 tutorial](https://nghttp2.org/documentation/tutorial-server.html)
  informs ALPN and stream ownership.
- [nginx reload](https://nginx.org/en/docs/control.html),
  [Apache event MPM](https://httpd.apache.org/docs/2.4/mod/event.html),
  [lighttpd](https://github.com/lighttpd/lighttpd1.4/blob/master/src/mod_staticfile.c),
  [H2O](https://h2o.examp1e.net/configure/file_directives.html) and
  [Caddy](https://caddyserver.com/docs/caddyfile/directives/file_server)
  informed the generation handoff, descriptor lifetime and precompressed
  file choices. Zircon retains one shared static response path.
- [Vite](https://vite.dev/config/server-options) and
  [BrowserSync](https://browsersync.io/docs/options) informed explicit port
  selection and stylesheet replacement. [http-server](https://github.com/http-party/http-server),
  [serve](https://github.com/vercel/serve), [miniserve](https://github.com/svenstaro/miniserve),
  [static-web-server](https://github.com/static-web-server/static-web-server)
  and [Python](https://docs.python.org/3/library/http.server.html) provided
  CLI comparisons. Loopback remains the default.
- [wrk](https://github.com/wg/wrk), [hey](https://github.com/rakyll/hey)
  and [Vegeta](https://github.com/tsenart/vegeta) informed the benchmark
  design. Zircon uses a closed-loop correctness workload. It cannot
  estimate queuing at a fixed offered rate.
