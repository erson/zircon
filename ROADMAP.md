# Zircon roadmap

## Current development build

Zircon serves static files over HTTP/1.x. See the [README](README.md) for
supported options and the [operations guide](docs/operations.md) for deployment.

- Single event loop or worker threads, kqueue on macOS and epoll on Linux.
  The optional liburing build uses experimental readiness polling.
- GET and HEAD, keep-alive, single ranges, cache validation, precompressed
  Brotli and gzip variants, and descriptor-relative file access.
- Clean URLs, SPA fallback, custom error pages and optional immutable JS/CSS caching.
- CLI configuration checks, JSON access logs and a Python terminal dashboard.
- Offline site inspection, native site packaging and optional 3g/4g simulation.
- [Pano](pano/README.md), a local editor with read-only Zircon snapshots.

## Development milestones

The [engineering checklist](IMPLEMENTATION.md) tracks implemented work,
evidence and limitations. Live reload, native TLS and HTTP/2, worker
scaling, site policies and offline history are experimental. Next priorities
are sustained backpressure tests, broader HTTP interoperability, crash
recovery exercises and release validation on additional architectures.
The default build stays on HTTP/1.x. HTTP/3 and Windows remain research.

## Non-Goals (Explicitly Out of Scope)

- WebSocket support (use a reverse proxy for real-time)
- Dynamic scripting (PHP, Lua, etc.)
- Plugin system
- Configuration GUI
- Cloud-specific integrations

---

## Version History

| Version | Date | Highlights |
|---------|------|------------|
| **v1.2.2** | Source tree | Request timeouts, per-client connection limits and metrics protection |
| **v1.2.1** | 2026-12-29 | Server cleanup and platform information regression tests |
| **v1.2.0** | 2026-12-29 | Agent previews, Doctor reports, Pack and local sharing |
| **v1.1.0** | 2025-03-30 | MIME detection, ETag, improved tests |
| **v1.0.0** | Initial | Basic HTTP server, rate limiting, path traversal prevention |
