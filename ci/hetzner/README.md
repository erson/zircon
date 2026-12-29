# Zircon Linux checks on Hetzner

This directory is a template for the **private** `erson/zircon-ci`
repository. Its workflow stays inactive inside the public Zircon repository.
GitHub manages the queue, logs and artifacts. A rootless Docker container
executes Linux x86-64 jobs on the SSH host.

## Test the image without GitHub

From the public Zircon checkout, set `host` to the SSH destination.
Use an account with rootless Docker. The build sends only the Dockerfile.
The smoke check sends a Git archive of the local HEAD and the check script.

```sh
ssh "$host" 'docker build -t zircon-ci:2.339.1 -' < ci/hetzner/Dockerfile
ci/hetzner/smoke.sh "$host"
ci/hetzner/test-isolation.sh "$host"
```

The temporary container has loopback only. It runs the strict build, tests,
sanitizers and Linux package checks. It discards the packages on exit.

The isolation check starts an unregistered container on its own bridge,
tests duplicate-start refusal and removes only the IDs it just created.
Run it before registering the permanent runner.

## Private workflow

Copy the contents of this directory including `.github` to the root of the
private repository. Keep the default branch named `main`. Restrict write
access to trusted maintainers. Enable Actions there and allow the pinned
GitHub checkout and artifact actions. From the operator's machine with
GitHub CLI authenticated as a repository admin, run
`ci/hetzner/register.sh "$host"` once. The script verifies repository
visibility, starts the runner and pipes a registration token over SSH.
No GitHub CLI credentials are copied to the server.

Run **Zircon Linux** manually in Actions to test the connection. Scheduled
checks sample the public main branch twice an hour. A successful source
and workflow revision pair is skipped on subsequent scheduled runs.
Intermediate commits between polls can be skipped. Manual runs always
retest the current main branch. Unpushed commits are excluded.

The workflow stores Linux x64 tarballs, Debian packages and checksums as
private artifacts for seven days. It cannot publish releases. macOS
packaging requires Apple hardware. Linux ARM64 needs a separate builder.
The optional MCP SDK suite is outside this image.

## Project isolation

Register this runner at repository scope only. Its only routing label is
`erson-zircon-ci-hetzner-x64`. Jobs requesting the generic `self-hosted`
label cannot select it. The workflow accepts only private
`erson/zircon-ci` main runs. Do not share caches, volumes or credentials
with other projects.

The container and its dedicated bridge are both named `erson-zircon-ci`.
Setup refuses to reuse either. No ports are published. The bridge allows
outbound traffic, including reachable network services. Anyone with control
of the same Docker daemon can inspect or modify the runner. Use separate
OS accounts and rootless daemons or separate VMs for mutually untrusted
projects. Never use host-wide Docker cleanup commands for this runner.

## Runner operations

The runner has four CPUs, 4 GiB memory and a 512-process limit. It has
outbound network access. It has no host mounts, published ports or Docker
socket. It persists its registration and workspace in the container's
writable layer. The runner software updates itself. For an image upgrade,
review the upstream runner release and checksum, update the image version
in these files, and rebuild. Wait for active jobs to finish before replacing
the runner. Remove its registration in the private repository settings,
then verify the container and network both carry the label
`ci.repository=erson/zircon-ci`. Remove only those two verified resources
by ID, first the container and then the network. Register the replacement.

Keep this runner private. Anyone who can modify the private workflow or
the public main branch can run code on it. Do not run fork code, PR heads
or arbitrary refs on this persistent runner. Keep signing credentials and
deployment secrets separate. Review the [GitHub runner security guidance](https://docs.github.com/en/actions/reference/security/secure-use).
