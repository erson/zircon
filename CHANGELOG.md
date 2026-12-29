# Changelog

All notable changes to the Zircon project will be documented in this file.

## [Unreleased]

### Added
- Precompress site files with `zircon optimize dist`. Measure gzip and
  optional Brotli savings with `--dry-run` and refresh stale copies.
- Run `zircon doctor dist --watch` to check a site after each build.
  Use `--json` for a stream of reports or `--report` to update saved files.
- Compare two builds with `zircon doctor dist --compare previous.json`.
  Review size and link changes along with new and resolved findings.
- Set Doctor size limits for original files, total site size and estimated
  compressed size. View results in the terminal, HTML and JSON.

## [1.2.2]

### Security
- Close a connection when its request does not arrive completely within the timeout.
- Limit one remote client to 64 connections for each worker. Count an IPv6 /64 network as one client. Change the limit with `max_client_connections`.
- Keep the rate limiter open to new clients when its table is full.
- Refuse /metrics for requests with common proxy fields. Disable metrics in the sample production configuration.
- Hide the paths of failed requests from the MCP `inspect` tool.
- Build with stack protection, source fortification and position-independent code from the Makefile.
- Add a security checks badge and record the results in the threat model.

## [1.2.1]

### Maintenance
- Remove unused platform checks and internal server helpers. The command line stays the same.
- Add a regression test for `zircon --platform-info`.
- Document how to install prebuilt packages from GitHub Releases.

## [1.2.0]

### Release highlights
- Preview framework builds and run multiple built Git worktrees together.
- Save HTML and JSON Doctor reports and set warning and error limits for CI.
- Generate project MCP settings, agent skills and VS Code tasks.
- Verify packed files, add app metadata and link for Linux x64 with Docker.
- Record static request sequences without URLs and replay against local files.
- Share a temporary password-protected LAN preview with Caddy and qrencode.
- Introduce manual release packages, a checksum installer and a local comparison harness.

### Added
- Loopback-only agent previews with JSON Lines, validation and parent pipe shutdown.
- Optional stdio MCP tools for previews, request inspection, site checks, snapshots, guarded restores and benchmarks.
- Acknowledged local reload by launch directory or explicit PID.
- Bounded mock requests for POST, PUT, PATCH and DELETE.
- CSS, srcset, binary signature and gzip checks in Doctor, and packed root rules.
- Development previews with live CSS, optional browser launch, QR output, inspection, mock fixtures and port auto.
- IPv6, inherited sockets, host routing, CORS, root rules, operational endpoints and generation reload.
- Optional OpenSSL/nghttp2 build, experimental adaptive workers and per-connection shaping.
- Content-addressed snapshots, rollback, verified loopback benchmarks and JSON Doctor reports.
- Bounded Pack streaming, cache revalidation, shell completions and systemd examples.
- Pano editor, local snapshot publishing, Doctor, standalone Pack and network simulation.
- MIT license, benchmark instructions and fuzzing notes.
- Optional clean URLs, SPA routes, fingerprinted JS/CSS caching and custom error pages.
- Live tests for routing precedence, response headers, error bodies and configuration.

### Removed
- Superseded shell smoke tests, a suite targeting removed C modules and duplicate test guides.
- Process-wide cleanup from the test runner. Each HTTP fixture stops its own server.

### Changed
- Repositioned project documentation around experimental, AI-assisted HTTP/1.1 static serving.
- Clarified implemented and not implemented features.
- Updated contribution guidance to require precise claims and tests for security-sensitive changes.

### Fixed
- Reclaim expired addresses when the IP limit table fills.
- Apply TCP_NODELAY to persistent clients in single-loop mode.
- Compare subsecond timestamps before serving compressed variants.
- Updated integration test expectations so HTTP-only responses do not require HSTS by default.

## [1.1.0] - 2025-03-30

### Added
- MIME type detection for proper Content-Type headers
- ETag generation for improved caching
- Cache-Control headers (86400s for ETag resources, 3600s for others)
- Automatic rate limiter unblocking after a timeout period
- Comprehensive test protocol in test-improved.sh
- TEST.md documentation for testing procedures
- Enhanced documentation with improved code comments

### Changed
- Improved HTTP header formatting
- Better handling of HEAD requests
- Enhanced directory index handling
- Optimized path processing logic
- Rate limiter now bypasses localhost (127.0.0.1) for testing
- Updated README with latest features and improvements
- Project renamed from "Misewe" to "Zircon"

### Fixed
- Fixed HTTP header formatting issues
- Corrected path handling for directory indexes
- Improved error handling for file paths
- Fixed potential memory leaks in ETag handling

## [1.0.0] - Initial Release

### Added
- Basic HTTP server functionality
- File serving capability
- Rate limiting based on client IP
- Simple security features
- Path traversal prevention
- File type restrictions
