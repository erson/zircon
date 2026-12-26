"""Usage: python3 tools/dashboard.py PID access.jsonl"""
import json
import subprocess
import sys
import time

pid, path = sys.argv[1:]
with open(path) as log:
    log.seek(0, 2)
    start = time.monotonic()
    while True:
        time.sleep(1)
        ps = subprocess.run(["ps", "-p", str(int(pid)), "-o", "%cpu=,rss="],
                            capture_output=True, text=True)
        if ps.returncode:
            break
        cpu, rss = ps.stdout.split()
        durations = []
        errors = 0
        for line in log:
            if line.startswith("{"):
                record = json.loads(line)
                durations.append(record["duration_ms"])
                errors += record["status"] >= 400
        now = time.monotonic()
        p95 = sorted(durations)[int(.95 * (len(durations) - 1))] if durations else 0
        print(f"CPU {cpu}%   RSS {int(rss)/1024:.1f} MiB   "
              f"{len(durations)/(now-start):.1f} req/s   p95 {p95:.2f} ms   errors {errors}", flush=True)
        start = now
