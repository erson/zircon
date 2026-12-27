# Benchmarking

```sh
make
bin/zircon bench docs/site --duration 5s --connections 8 --path / --path /guide.css --save baseline.json
bin/zircon bench docs/site --duration 5s --connections 8 --path / --path /guide.css --compare baseline.json --json
```

Only a private local server is started. Repeat --path for images, scripts,
downloads and mixed workloads. Use --close for fresh connections,
--conditional for ETag revalidation and --gzip for pre-existing valid gzip
copies. Body hashes and status are checked on each request. The client also
checks compression and connection policy. Only successes contribute to
throughput and latency. Failures invalidate the run. An incompatible
baseline is rejected. Saved output is exclusive. Duration is the request
start window, including thread startup, with in-flight requests finishing
before reporting. Percentiles use nearest rank. Child CPU seconds include startup, warm-up and shutdown. RSS is sampled
from the server with ps after the last response and before shutdown.
A missing sample is reported as null. Latencies include client
work. Memory for latency samples grows with completed requests. This
closed-loop Python client may saturate before the server.

## Repeating the comparison

Use `python3 bench/verified.py /path/to/baseline bin/zircon` for three
alternating pairs. Run `./bench/compare.sh` with nginx, Caddy, curl and
Python installed and loopback ports 18761–18763 free. Each run uses a
16 KiB fixture, 8 clients, 200 warm-up requests and 2,000 measured GETs,
connection close, no TLS. Every response must match byte for byte.
Zircon uses one loop, nginx one worker and Caddy its default scheduler.
See [evidence](evidence/) and [engineering status](../IMPLEMENTATION.md).
Do not infer sustained capacity from these short runs.

The earlier ApacheBench files are diagnostics only. ApacheBench checked
length and response class after one verified probe. Its HTTP/1.0 requests
did not reuse Zircon connections even with -k. The file named measure
contains the baseline and an immediate-write experiment. That change was
removed after the Linux median fell from 47,439 to 47,111 requests/s
relative to the preceding revision. mac-cache.txt compares the earlier
uncached revision with descriptor caching and buffer reuse. Linux-cache
results compare the initial tree and a later cache build. Discard the
first 1,000-request warm-up in each group. No speedup claim follows
from these measurements.

For the isolated delivery experiment compile
`cc -O2 -Iinclude bench/delivery.c src/platform/sendfile.c -o bin/delivery`
and run `bin/delivery`. The 4 KiB immutable fixture uses a local socket
pair. After warm-up the median open/stat/close and stat/dup/close costs
were 6,638 and 1,144 ns on macOS, 829 and 481 ns on Linux. The latter
approximates hit cost and excludes cache lookup. Mapping plus write took
613 ns on macOS and 711 ns on Linux versus sendfile at 1,091 and 672 ns.
A mutable mapping can fault after truncation. Retain sendfile and avoid
signal recovery or a second cache. See *-delivery.txt for all samples.

Use `python3 bench/verified.py --reuse /path/to/pre-nodelay bin/zircon`
for the small-response experiment. Each trial warms up with 40 requests
then checks 160 responses on eight persistent connections to a 256-byte
fixture. The earlier build used TCP_NODELAY only in the worker pool.

## Rate limiter

Compile the offline insertion check with
`cc -O2 -Iinclude bench/limiter.c src/rate_limiter.c src/logger.c -lpthread -o bin/limiter`.
Run `bin/limiter` for four trials. Each inserts 2,000 distinct IPv6 text
addresses in a fixed permutation without network traffic. Excluding the
warm-up, median macOS CPU time dropped from 47.240 ms to 0.936 ms when
binary insertion replaced repeated sorting. See
[before](evidence/limiter-before.txt) and [after](evidence/limiter-after.txt).
This measures the insertion path alone. The limiter still serializes
updates and uses a bounded array. At capacity, expired windows are
reclaimed at most once per second.
