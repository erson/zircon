# Installation and release checklist

1. Use a trusted checkout. Record the revision, compiler and operating system.
2. Run `make clean && make strict && make test && make sanitize`.
3. Add the checkout's `bin` directory to `PATH` for a local installation.
   Keep `zircon-tools` beside `zircon`. Use files from the same version.

To upgrade, build a fresh checkout. Change `PATH` only after the tests pass.
To uninstall, remove the directory from `PATH`.

### Shell completions

Run `make completions` with Python 3.10 or later. This command creates files in `bin/completions`.

- Bash — Source `zircon.bash`.
- Zsh — Add the directory that contains `_zircon` to `fpath` before `compinit`.
- Fish — Copy `zircon.fish` to `~/.config/fish/completions`.

### Debian service

The Debian package includes `conf/zircon.socket` and `conf/zircon.service`.
Zircon supports one inherited TCP listener. The socket address and port must match the server configuration exactly.

1. Review `/etc/zircon/production.conf`.
2. Check that the dynamic service user can reach and read the site directory.
3. Run `sudo systemctl daemon-reload`.
4. Run `sudo systemctl enable --now zircon.socket`. The first connection starts the service.
5. Read the log with `journalctl -u zircon.service -f`.

For compatible changes, run `sudo systemctl reload zircon.service`.
Stop both units before you change the listener. The example restarts the service on failure.
It sets a limit of 8192 descriptors and a ten-second stop timeout.
Adjust these values after load tests.

The [container](../Dockerfile) builds a minimal static executable.
Rebuild the image for each upgrade. See [operations](operations.md).

## Manual draft

The distribution channels below are still in preparation.
Use a clean checkout on an Apple silicon Mac. Install Xcode tools, Python 3.10 or later, Git, curl and GitHub CLI.
Docker must support both Linux architectures.

1. Choose a new semantic version.
2. Update `include/version.h`, `install.sh`, the Nix flake, the extension and the MCP metadata.
3. Move the release notes from Unreleased to a section such as `## [1.2.2]`.
4. Commit the changes. Push the commit to a review branch.
5. Run the release script with the new version.

```sh
./tools/release.sh v1.2.2
```

The script runs tests and builds packages. It checks the extracted packages and installer.
It writes `SHA256SUMS` and `NOTES.md` and prepares the Homebrew formula.
It creates a GitHub **draft** at HEAD. Set `ZIRCON_DRY_RUN=1` to prepare files locally without creating a draft.

If you use another Docker host, run `tools/linux-packages.sh` there at the same commit.
Copy `artifacts/v1.2.2`, including the `.sha256` files, to the Mac before you run the release script.
Set `ZIRCON_BUILD_LINUX=1` to force a rebuild.

Keep the original packages unchanged. Checksums detect accidental changes.
The release includes both files and checksums, so the checksums alone cannot prove the origin of the files.
The script does not sign or notarize the packages.

## Maintainer handoff

Run from the reviewed commit. These are future publication steps, **not
live installation instructions**. Stage offline with `./tools/channels.sh`
(Node and npm required). Set `out="$PWD/artifacts/v1.2.2"`. After the merge, check that `main` contains the draft commit. If squash merging changes the chosen revision,
regenerate from the desired commit and replace the draft before publication.
Enable immutable releases before publishing. Check all eight assets first.

| Channel | Future action with authenticated accounts |
| --- | --- |
| GitHub binaries, Debian files and installer | `gh release edit v1.2.2 --repo erson/zircon --draft=false --latest` |
| First Homebrew tap | `(cd "$out/tap" && git init -b main && git add Formula/zircon.rb && git commit -m "Zircon 1.2.2" && gh repo create erson/homebrew-tap --public --source=. --push)` |
| Docker server | `docker buildx build --platform linux/amd64,linux/arm64 -t ghcr.io/erson/zircon:1.2.2 -t ghcr.io/erson/zircon:latest --push .` then check GHCR visibility |
| npm | `npm publish "$out/erson-zircon-1.2.2.tgz" --access public` with access to @erson |
| Nix | Included when the reviewed flake reaches the default branch. No separate registry. |
| Arch | After checking the name and setting up AUR SSH, run `(cd "$out/aur" && makepkg --printsrcinfo >.SRCINFO && git init -b master && git add PKGBUILD .SRCINFO && git commit -m "Zircon 1.2.2" && git push ssh://aur@aur.archlinux.org/zircon-bin.git master)` on Arch for a new package |
| Python MCP launcher | `uv publish "$out"/zircon_preview_mcp-*.whl` after checking PyPI name ownership |
| MCP Registry | After PyPI indexing and GitHub login via mcp-publisher, `(cd integrations/mcp && mcp-publisher publish)` |
| VS Code | With publisher erson registered, `vsce publish --packagePath "$out/zircon.vsix"` |
| Landing page | For a new gh-pages branch, `git subtree push --prefix docs/site origin gh-pages` and enable Pages manually |

Build the wheel with `python3 -m build --wheel --outdir "$out" integrations/mcp`
and the extension with `(cd integrations/vscode && vsce package --no-dependencies -o "$out/zircon.vsix")`.
Check `integrations/mcp/server.json` with `mcp-publisher`. Check repository
names, publisher rights, registry policy and credentials immediately before
any public action. Check that the published release and tag resolve to the
reviewed commit before distributing downstream.

After publication, review the installer script first. Test the installer with
`curl -fsSL https://github.com/erson/zircon/releases/download/v1.2.2/install.sh | sh`.
It uses `~/.local/bin` and `~/.local/lib/zircon`.
Remove the installer-created symlink and matching version directory to uninstall.
To install a local Debian package, give apt the path `./filename.deb`.
Bare apt installation needs a signed repository configured by the user.
Windows needs a native backend before a winget submission.

To offer apt by package name, copy the assets that passed the checks to a Linux checkout
with apt-utils and GnuPG. Run `tools/apt-repo.sh "$SIGNING_KEY_FINGERPRINT"`
with a dedicated release key. Check the exported fingerprint independently.
Publish the resulting apt directory to a dedicated HTTPS origin, for example
`rsync -av "$out/apt/" "$APT_DEST/"` with the remote path set by the operator.
Distribute the public key separately and configure clients with a signed-by
keyring and the flat suite ./ before running apt update. Never distribute
the test key. Keep old packages available across index updates.

## Release names

Use the mineral’s history as inspiration for release titles. Keep package
versions, tags and CLI version output numeric. The release script reads this table when naming a draft. Entries are
provisional until publication.

| Version | Name |
| --- | --- |
| v1.2.0 | Jack Hills |
| v1.2.1 | Jack Hills |
| v1.2.2 | Jack Hills |
| v1.3.0 | Hadean |
| v1.4.0 | Archean |
| v1.5.0 | Craton |
| v2.0.0 | Pangaea |

The landing page builds the default branch until a stable release is
available through the GitHub API. It then pins the clone to that tag.
