# Local static file comparison

Build with `make clean && make`, then run
`./bench/compare.sh > comparison.txt 2>&1` from a clean checkout. Install
ApacheBench, curl, nginx and Caddy first. Ports 18761–18763 must be free.

Each server serves the same 16 KiB file over loopback without TLS. The script
checks a response byte for byte, then uses 2,000 requests, eight concurrent
clients and keep-alive. Failed or non-2xx responses invalidate the run.
Zircon runs in single-thread mode, nginx uses one worker and Caddy uses its
default scheduler. Logging and cache behavior differ between these servers.

Keep the raw report, CPU model, OS, compiler and commit together. Repeat runs
and vary concurrency and file sizes before drawing performance conclusions.
This short smoke comparison cannot measure sustained capacity.
