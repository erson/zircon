"""Find built public output without evaluating project scripts or config."""
import argparse
from contextlib import ExitStack
import json
import os
from pathlib import Path
import re
import select
import signal
import subprocess
import sys
import time

BINARY = Path(__file__).resolve().parents[1] / "zircon"


def detect(project):
    project = project.resolve(strict=True)
    manifest = project / "package.json"
    deps = set()
    if manifest.is_file():
        data = json.loads(manifest.read_text())
        if not isinstance(data, dict):
            raise ValueError(f"Invalid project manifest: {manifest}")
        for key in ("dependencies", "devDependencies"):
            mapping = data.get(key, {})
            if not isinstance(mapping, dict):
                raise ValueError(f"Invalid {key} in {manifest}")
            deps.update(mapping)
    if "next" in deps or any(project.glob("next.config.*")):
        kind, folder, spa = "Next.js static export", "out", False
    elif "astro" in deps or any(project.glob("astro.config.*")):
        kind, folder, spa = "Astro", "dist", False
    elif (project / "pubspec.yaml").is_file():
        kind, folder, spa = "Flutter Web", "build/web", True
    elif any((project / f"hugo.{ext}").is_file() for ext in ("toml", "yaml", "yml", "json")) or (
            (project / "content").is_dir() and any(project.glob("config.*"))):
        kind, folder, spa = "Hugo", "public", False
    elif "react-scripts" in deps:
        kind, folder, spa = "React", "build", True
    elif "vite" in deps or any(project.glob("vite.config.*")) or "vue" in deps:
        kind, folder, spa = "Vue" if "vue" in deps else "Vite", "dist", True
    elif "react" in deps:
        kind, folder, spa = "React", "build" if (project / "build/index.html").is_file() else "dist", True
    else:
        kind, folder, spa = "Static", "dist", False
    root = project / folder
    if not (root / "index.html").is_file():
        raise ValueError(f"{kind}: build the site first. Expected {root / 'index.html'}")
    if root.resolve() != root or (root / "index.html").is_symlink():
        raise ValueError(f"Check {root} and its index.html file. Do not use symbolic links.")
    if (root / ".git").exists() or (root / "package.json").exists():
        raise ValueError(f"Zircon found project files in {root}. Select a public build directory.")
    return kind, root, spa


def register(commands):
    preview = commands.add_parser("preview", help="Open the existing site in a browser")
    preview.add_argument("project", nargs="?", type=Path, default=Path.cwd())
    preview.add_argument("--no-open", action="store_true", help="Don't launch a browser")
    preview.add_argument("--port", default="auto", help="Listen on this port (default: auto)")
    preview.add_argument("--spa", action=argparse.BooleanOptionalAction, default=None,
                         help="Enable or disable the fallback to index.html for SPA routes")
    commands.add_parser("worktrees", help="Start a preview for each Git worktree that has a build")


def stop(child):
    child.stdin.close()
    try:
        child.wait(timeout=8)
    except subprocess.TimeoutExpired:
        child.kill()
        child.wait()
    child.stdout.close()


def run(args):
    if args.cmd == "preview":
        kind, root, spa = detect(args.project)
        flags = ["--port", args.port, "--clean-urls", "--live"]
        if args.spa if args.spa is not None else spa:
            flags.append("--spa")
        if not args.no_open:
            flags.append("--open")
        print(f"{kind} · {root}", flush=True)
        os.execv(BINARY, [str(BINARY), "serve", str(root), *flags])

    raw = subprocess.check_output(["git", "worktree", "list", "--porcelain", "-z"])
    labels = set()
    children = []
    signal.signal(signal.SIGTERM, signal.default_int_handler)
    try:
        with ExitStack() as stack:
            for entry in raw.strip(b"\0").split(b"\0\0"):
                fields = dict(line.partition(" ")[::2] for line in os.fsdecode(entry).split("\0"))
                if "bare" in fields or "prunable" in fields:
                    continue
                branch = fields.get("branch", fields.get("HEAD", "")[:10]).removeprefix("refs/heads/")
                slug = re.sub("[^a-z0-9]+", "-", branch.lower()).strip("-")[:54].rstrip("-") or "site"
                label = slug
                suffix = 1
                while label in labels:
                    suffix += 1
                    label = f"{slug}-{suffix}"
                labels.add(label)
                try:
                    _, root, spa = detect(Path(fields["worktree"]))
                except (OSError, ValueError) as error:
                    print(f"Skipping {label}: {error}", file=sys.stderr)
                    continue
                child = subprocess.Popen([BINARY, "agent", root, "--clean-urls", *(["--spa"] if spa else [])],
                                         cwd=root.parent, stdin=subprocess.PIPE, stdout=subprocess.PIPE)
                stack.callback(stop, child)
                if not select.select([child.stdout], [], [], 6)[0]:
                    raise ValueError(f"{label} did not start in time")
                ready = json.loads(child.stdout.readline())
                if ready.get("event") != "ready" or ready.get("pid") != child.pid or ready.get("schema") != 1:
                    raise ValueError(f"Preview failed for {label}: {ready.get('code')}")
                print(f"{label:<20} http://{label}.localhost:{ready['port']}/  {ready['url']}", flush=True)
                children.append(child)
            if not children:
                raise ValueError("No Git worktree contains a usable build. Build the site first.")
            while all(child.poll() is None for child in children):
                time.sleep(.25)
            raise ValueError("A worktree preview exited unexpectedly")
    except KeyboardInterrupt:
        return 0
