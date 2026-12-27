# Agent previews

Use the local CLI from any process supervisor that supports pipes. The
default build includes this interface. It requires no API key, background
service or Python runtime. Use a directory containing only public content.

```sh
make
bin/zircon agent --describe
bin/zircon agent --check docs/site
bin/zircon agent docs/site
```

The last command stays in the foreground. Run it with a terminal to stop
with Ctrl+C, or use the pipe example below. The kernel selects a free
port unless configuration or an explicit flag sets a fixed port. A fixed
port conflict fails. The address must be 127.0.0.1 or ::1. Browser launch,
QR output, interactive inspection, custom domains and multi-site setups
are rejected, including during config reload. Supply DIR, --root DIR or
a config with a root. No directory is served implicitly.

## JSON Lines, schema 1

Parse stdout one UTF-8 JSON object per line. Keep stderr separate for
diagnostics and optional --json-log access records. Only --help is human
readable. Ignore unknown object fields and reject unsupported schema versions.

Agent access records contain method, path (without query), status, bytes
(body only), mime, encoding, reused and duration_ms. Keep secrets out of
paths. The [optional MCP server](mcp.md) retains the last 100 records.

| Invocation or transition | event | Meaning |
|---|---|---|
| agent --describe | capabilities | Protocol version, defaults, lifecycle and TLS build support |
| agent --check DIR | valid | Options, site root and rules validated without binding a socket |
| agent DIR | ready | Listener and initial handlers started. The process remains alive. |
| Normal shutdown | stopped | Draining completed or its deadline elapsed |
| Failure | error | See code and stderr. The process exits unsuccessfully. |

For example, a ready record can look like this. The PID and port vary.

```json
{"schema":1,"event":"ready","pid":12345,"url":"http://127.0.0.1:49152/","port":49152,"workers":1,"live":false,"health":true,"reload":true,"stdin_pipe":true}
```

The URL ends with a slash. Workers and flags describe startup. Health
defaults on. When enabled, /readyz and /healthz take priority over site
redirects in agent mode. Check the intended asset separately. If reload
is true, invoke `bin/zircon reload PID` using the recorded PID while the
child is alive. Its exit status reports acceptance. The server keeps its
listener and emits no second ready record. Use [the operator guide](guide.md)
for configuration and drain limits.

Success exits 0. Errors exit 1 with code invalid_config for validation
failures or server_failed for initialization or runtime failures. An
unexpected EOF, missing event, timeout or signal termination must also be
treated as a failed run. Validation does not reserve a port.

## Python example

Run from the checkout root. Only the Python standard library is used.
The parent keeps the write end of the pipe open throughout the preview.
The pipe is a lifetime signal. Sending bytes or closing it stops the
preview. With a terminal or /dev/null, use SIGTERM or Ctrl+C instead.

```python
import json
import select
import subprocess
from pathlib import Path
from http.client import HTTPConnection
from urllib.parse import urlsplit

p = subprocess.Popen(["bin/zircon", "agent", "docs/site"],
                     stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
try:
    if not select.select([p.stdout], [], [], 5)[0]:
        raise TimeoutError("No ready event")
    event = json.loads(p.stdout.readline())
    if (event.get("schema"), event.get("event"), event.get("pid")) != (1, "ready", p.pid):
        raise RuntimeError(event)
    url = urlsplit(event["url"])
    c = HTTPConnection(url.hostname, url.port, timeout=3)
    try:
        c.request("GET", "/")
        r = c.getresponse()
        if r.status != 200 or r.read() != Path("docs/site/index.html").read_bytes():
            raise RuntimeError("Preview differs from build")
        print(event["url"])
    finally:
        c.close()
finally:
    p.stdin.close()
    try:
        p.wait(timeout=10)
    except subprocess.TimeoutExpired:
        p.kill()
        p.wait()
        raise
if p.returncode or json.loads(p.stdout.readline())["event"] != "stopped":
    raise RuntimeError("Preview shutdown failed")
```

For offline checks use `bin/zircon doctor docs/site --json`. To benchmark
a private preview use `bin/zircon bench docs/site --duration 2s --json`.
Doctor and Bench each emit one report with their own fields. Neither uses
the preview event stream. See [benchmark methodology](benchmarks.md).
