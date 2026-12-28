# Repeating the local comparison

On an Apple M4 Max, macOS 27.3 arm64, CPython 3.12.13, with Homebrew builds
of Caddy 2.11.9, Static Web Server 2.44.4 and miniserve 0.35.0 on PATH:

```sh
make strict
python3 bench/compare-local.py
```

[Exact server arguments and raw output](evidence/terminal-comparison.txt).
The harness creates a 16 KiB fixture, selects loopback ports and starts one
server at a time. Eight Python threads each make a new HTTP/1.1 connection
for each GET. After 200 warmup requests it checks the status and every byte
of 2,000 responses in each of three trials. The harness reports the median requests per second to the nearest integer.
The test uses no TLS, external network or browser.
The Python client, scheduler and short run length all affect the result.
This is a reproducible workload, not a ranking of server capacity.

## Reference tools

| Tool | Where it fits | Design lesson |
| --- | --- | --- |
| [Caddy](https://github.com/caddyserver/caddy) | Automatic HTTPS and modern HTTP protocols | Give the common case a short subcommand and explain the defaults. |
| [Static Web Server](https://github.com/static-web-server/static-web-server) | Lightweight cross-platform serving | Name artifacts by platform and document build dependencies. |
| [miniserve](https://github.com/svenstaro/miniserve) | File sharing, QR access and uploads | Show a concrete folder and how to reach it. |
| [Portless](https://github.com/vercel-labs/portless) | Stable named local addresses through a proxy | Name worktrees so concurrent previews are distinguishable. Zircon uses temporary ports. |
| [Agent Browser](https://github.com/vercel-labs/agent-browser) | Browser automation for agents | Give scripts structured results and distinguish installation from runtime setup. |
