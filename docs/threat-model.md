# Zircon threat model

Zircon serves public files from a trusted directory over HTTP/1.x. Do not trust the request target, headers, connection timing or encoding preferences.
The operator controls the server options and everything under the document root.

## Boundaries

- Keep secrets, configuration, logs and private builds outside the root. Zircon blocks hidden path components. Ordinary files with allowed
  extensions remain public, including JSON and source data.
- File lookup walks from an open root descriptor and rejects symlinks below
  it. This also applies to error pages, clean URLs and compressed variants.
  Zircon trusts the root directory itself. Do not allow untrusted users to write there.
- SPA fallback can turn missing extensionless URLs into successful responses.
  Keep authenticated APIs separate. The server provides no access control.
- The immutable cache option trusts the filename. Change the URL when changing
  the content. Publish compressed variants together with their source.
- Request size limits, idle timeouts and IP limits provide partial resource
  controls. Loopback clients are exempt from rate limiting. A local proxy
  must enforce its own client limits.

## Verification and limits

The [live tests](../test/http_live.py) cover path rejection, symlink refusal,
error pages, headers, representation selection and keep-alive reuse.
They do not establish resilience under resource exhaustion or prove HTTP
parser compliance. Optional TLS and HTTP/2 remain experimental. There is no process sandbox. See the
[operations guide](operations.md) for loopback and proxy examples.

Treat root rules, mock fixtures, keys, history, build tools and PATH as
trusted operator input. Localhost domains do not enforce Host allowlists.
Keep control endpoints away from untrusted reverse-proxy traffic. CORS
does not authenticate clients. Loopback browsing can still involve other
local users. Live development, inspector and dashboard output may disclose
paths. Secret values must never be placed in URL paths. Snapshot hashes
detect accidental changes only. Protect the parent directory separately.

The reload socket is private to the service account. Other processes with
the same UID can request reloads. Do not share the account with untrusted
users. A requested PID selects a local control endpoint. The CLI does
not send OS signals to arbitrary processes. Mock write methods consume
bounded request bodies without saving them or evaluating submitted data.

The [MCP bridge](mcp.md) trusts its launcher, interpreter, site and parent
directory. It exposes tools over stdio and starts previews on loopback.
Treat paths, findings and snapshots as untrusted input. Clients can create
history and consume local resources. Leave --allow-rollback off unless you authorize the client to replace the public site.

## Security checks

Security checks are done with Claude Mythos 5.2. The model reads the server,
tools and packaging files, sends hostile requests to a local server and
reports findings by severity. A check is not an independent audit and gives
no guarantee.

The check of 2026-12-29 found no critical or high severity problem. Release
1.2.2 contains these corrections:

- A request must arrive completely within the connection timeout. Before, a
  client that sent one byte at a time could hold a connection without limit.
- One remote client can hold 64 connections for each worker. An IPv6 /64
  network counts as one client. Loopback clients are exempt. Set
  max_client_connections for clients behind one address, such as a proxy
  that is not on loopback. The value 0 removes the limit.
- The rate limiter counts an IPv6 /64 network as one client. A full client
  table replaces its oldest entry. Before, it refused all new clients.
- Zircon refuses /metrics when a request has a common proxy field such as
  X-Forwarded-For, Forwarded or Via. A proxy that adds no such field still
  looks like a loopback client, so deny /metrics at the proxy. The sample
  production configuration disables metrics and the sample Caddyfile does
  not forward /metrics.
- The MCP `inspect` tool shows a path only for a 200, 206 or 304 response.
- Makefile builds use stack protection, source fortification,
  position-independent code and, on Linux, read-only relocations. The
  container image and packed sites do not use all of these options.

These items stay open:

- Release files have checksums but no signature. A checksum does not show
  who made a file.
- Zircon does not limit a client that reads a response slowly. The
  connection limit applies to each worker separately. A reload can let a
  client hold twice the limit for some seconds.
- The optional HTTP/2 build applies the request deadline to the first
  stream and to each started stream. It does not apply it to a partial
  frame between streams.
- Single-site mode accepts each Host value. Refer to the boundaries above.
- The Linux link options and the container image were not built during this
  check.
