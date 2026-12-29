# Hetzner Linux CI

Keep GitHub Actions disabled on both Zircon repositories. This setup uses
no GitHub workflow, runner, registration token or upload service. A systemd
user timer on the Linux host checks public main at minutes 17 and 47 UTC.
The host fetches the source over HTTPS. Only the trusted local scripts
control Docker. Changes to scripts on GitHub do not update the host.

## Installation

Use the dedicated directory below from an account with rootless Docker,
Git, Bash, flock and a persistent systemd user manager. Copy these files
to that directory. Build the image before starting the service.

```sh
cd ~/.local/share/zircon-ci
bash build-image.sh
mkdir -p ~/.config/systemd/user
install -m 600 erson-zircon-ci.service erson-zircon-ci.timer ~/.config/systemd/user/
systemctl --user daemon-reload
systemctl --user start erson-zircon-ci.service
systemctl --user enable --now erson-zircon-ci.timer
```

## Operation

The service skips a source and image pair after a successful run.
A failed run is retried at the next check. A lock prevents overlapping
runs. To retest the latest main branch, run `bash run.sh --force` in
the installation directory. To test an unpushed commit without saving
packages, run `ci/hetzner/smoke.sh "$host"` in the Zircon checkout.

Each build uses a disposable Linux x64 container with loopback only,
no mounts, no Docker socket, four CPUs, 4 GiB of memory and 512 processes.
The service verifies the Debian package, tarball, checksums and source
revision. Packages stay in `~/.local/share/zircon-ci/packages` for seven
days. Nothing is published. The optional MCP SDK suite, Linux ARM64
and macOS builds are outside this job.

```sh
systemctl --user list-timers erson-zircon-ci.timer
journalctl --user -u erson-zircon-ci.service -n 50
systemctl --user disable --now erson-zircon-ci.timer
```

The last command stops scheduling. It lets a running build finish.
Do not prune shared Docker resources.
