"""Usage: python3 tools/dashboard.py PID access.jsonl"""
import json
import math
import os
import select
import shutil
import subprocess
import sys
import time

pid, path = sys.argv[1:]
pid = str(int(pid))
tty = sys.stdout.isatty() and os.getenv('TERM') != 'dumb'
interactive = tty and sys.stdin.isatty()
paused = False
last = ''
with open(path) as log:
    log.seek(0, 2)
    start = time.monotonic()
    try:
        while True:
            if interactive and select.select([sys.stdin], [], [], 1)[0]:
                key = sys.stdin.readline().strip()
                if key == 'q':
                    break
                if key == 'p':
                    paused = not paused
                if key == 'c':
                    last = ''
                    print('\033[2K\r', end='', flush=True)
            elif not interactive:
                time.sleep(1)
            ps = subprocess.run(['ps','-p',pid,'-o','%cpu=,rss='], capture_output=True, text=True)
            if ps.returncode:
                break
            cpu, rss = ps.stdout.split()
            durations = []
            errors = 0
            while True:
                offset = log.tell()
                line = log.readline()
                if not line.endswith('\n'):
                    log.seek(offset)
                    break
                if not line.startswith('{'):
                    continue
                try:
                    record = json.loads(line)
                    durations.append(float(record['duration_ms']))
                    errors += int(record['status']) >= 400
                except (ValueError, TypeError, KeyError):
                    continue
            now = time.monotonic()
            p99 = sorted(durations)[math.ceil(.99*len(durations))-1] if durations else 0
            display = (f'Zircon   {len(durations)/(now-start):7.1f} req/s   p99 {p99:6.2f} ms   '
                       f'{errors:3} errors   CPU {cpu}%   RSS {int(rss)/1024:.1f} MiB')
            start = now
            if tty:
                width = max(1, shutil.get_terminal_size().columns-1)
                frame = ('Zircon   paused' if paused else display)[:width]
                if frame != last:
                    print('\r'+frame+'\033[K', end='', flush=True)
                    last = frame
            else:
                print(display, flush=True)
    except KeyboardInterrupt:
        pass
    finally:
        if tty:
            print()
