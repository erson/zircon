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

The last command runs in the foreground. Press Ctrl+C to stop it in a terminal.
For a process with pipes, see the Python example below.

- Specify the site directory with `DIR`, `--root DIR` or a configuration file.
  Zircon requires an explicit directory.
- Use `127.0.0.1` or `::1`. The kernel selects a free port unless a flag or configuration file specifies one.
  If another process uses the specified port, the preview fails.
- Agent mode rejects automatic browser startup, QR output, interactive inspection,
  custom domains and multiple sites. The same restrictions apply when you reload the configuration.

## JSON Lines, schema 1

Parse stdout one UTF-8 JSON object per line. Keep stderr separate for
diagnostics and optional --json-log access records. Only --help is human
readable. Ignore unknown fields. Reject schema versions that your client does not support.

Agent access records contain method, path (without query), status, bytes
(body only), mime, encoding, reused and duration_ms. Keep secrets out of
paths. The [optional MCP server](mcp.md) retains the last 100 records.

| Invocation or transition | event | Meaning |
|---|---|---|
| agent --describe | capabilities | Protocol version, defaults, lifecycle and TLS build support |
| agent --check DIR | valid | Zircon checked the options, site directory and rules without opening a socket. |
| agent DIR | ready | The listener and initial handlers are ready. The process continues to run. |
| Normal shutdown | stopped | The server finished active requests or reached the time limit. |
| Failure | error | Read `code` and stderr. The process exits with an error. |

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

Zircon returns 0 on success. On failure, it returns 1 and reports an error code.

- `invalid_config` means the configuration failed a check.
- `server_failed` means the server failed during startup or operation.

Treat an unexpected EOF, missing event, timeout or termination by signal as a failure.
The `--check` command does not reserve a port.

## Python example

Run this example from the repository root. It uses only the Python standard library.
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
