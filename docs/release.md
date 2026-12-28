# Installation and release checklist

Build from a trusted checkout. Record the revision, compiler and OS,
then use `make clean && make strict && make test && make sanitize`.
Run `make completions` with Python 3.10+ to generate Bash, Zsh and Fish files
in bin/completions. Source zircon.bash, place _zircon in your Zsh fpath
before compinit, or copy zircon.fish to ~/.config/fish/completions.
For a local installation add the checkout's bin directory to PATH. Remove
that entry to uninstall. Upgrade by building a fresh checkout and switching
PATH after tests. Keep zircon-tools beside zircon. Avoid mixing archive
and executable versions.

- Debian packages include conf/zircon.socket and conf/zircon.service. Review
  /etc/zircon/production.conf, ensure the dynamic service user can traverse
  and read the root, then use `sudo systemctl daemon-reload` and
  `sudo systemctl enable --now zircon.socket`. The first connection starts
  the service. Follow logs with `journalctl -u zircon.service -f`.
  Match the socket address and port exactly. Only one inherited TCP
  listener is supported. Use `sudo systemctl reload zircon.service` for
  compatible changes. Stop both units before changing the listener.
  Restart on failure, an 8192 descriptor limit and a ten-second stop
  timeout are example settings. Adjust after load testing.
- The [container](../Dockerfile) builds a minimal static executable.
  Rebuild the image on upgrades. See [operations](operations.md).

## Manual draft

No channel below has been announced. Use a clean Apple silicon checkout,
Xcode tools, Python 3.10+, Git, curl, GitHub CLI and Docker capable of running
both Linux architectures. Update include/version.h, install.sh, the flake,
extension and MCP metadata and the Unreleased changelog together. Commit
and push to a review branch. Use a fresh semantic version for each release.

```sh
./tools/release.sh v1.2.0
```

This runs tests, builds, checks the extracted packages and installer, writes
SHA256SUMS and NOTES.md, stages the stable formula and creates a GitHub
**draft** at HEAD. Use ZIRCON_DRY_RUN=1 for local preparation only.
On another Docker host run tools/linux-packages.sh at the same commit and
copy artifacts/v1.2.0 including .sha256 files back before running the script.
Use ZIRCON_BUILD_LINUX=1 to force rebuilds. Keep the original package bytes.
Checksums detect accidental changes. They are distributed with the files,
so they don't independently authenticate them. No notarization or signing.

## Maintainer handoff

Run from the reviewed commit. These are future publication steps, **not
live installation instructions**. Stage offline with `./tools/channels.sh`
(Node and npm required). Set `out="$PWD/artifacts/v1.2.0"`. Verify the draft
SHA is in main after merge. If squash merging changes the chosen revision,
regenerate from the desired commit and replace the draft before publication.
Enable immutable releases before publishing. Check all eight assets first.

| Channel | Future action with authenticated accounts |
| --- | --- |
| GitHub binaries, Debian files and installer | `gh release edit v1.2.0 --repo erson/zircon --draft=false --latest` |
| First Homebrew tap | `(cd "$out/tap" && git init -b main && git add Formula/zircon.rb && git commit -m "Zircon 1.2.0" && gh repo create erson/homebrew-tap --public --source=. --push)` |
| Docker server | `docker buildx build --platform linux/amd64,linux/arm64 -t ghcr.io/erson/zircon:1.2.0 -t ghcr.io/erson/zircon:latest --push .` then check GHCR visibility |
| npm | `npm publish "$out/erson-zircon-1.2.0.tgz" --access public` with access to @erson |
| Nix | Included when the reviewed flake reaches the default branch. No separate registry. |
| Arch | After checking the name and setting up AUR SSH, run `(cd "$out/aur" && makepkg --printsrcinfo >.SRCINFO && git init -b master && git add PKGBUILD .SRCINFO && git commit -m "Zircon 1.2.0" && git push ssh://aur@aur.archlinux.org/zircon-bin.git master)` on Arch for a new package |
| Python MCP launcher | `uv publish "$out"/zircon_preview_mcp-*.whl` after checking PyPI name ownership |
| MCP Registry | After PyPI indexing and GitHub login via mcp-publisher, `(cd integrations/mcp && mcp-publisher publish)` |
| VS Code | With publisher erson registered, `vsce publish --packagePath "$out/zircon.vsix"` |
| Landing page | For a new gh-pages branch, `git subtree push --prefix docs/site origin gh-pages` and enable Pages manually |

Build the wheel with `python3 -m build --wheel --outdir "$out" integrations/mcp`
and the extension with `(cd integrations/vscode && vsce package --no-dependencies -o "$out/zircon.vsix")`.
Validate integrations/mcp/server.json with mcp-publisher. Check repository
names, publisher rights, registry policy and credentials immediately before
any public action. Check that the published release and tag resolve to the
reviewed commit before distributing downstream.

After publication verify the installer with
`curl -fsSL https://github.com/erson/zircon/releases/download/v1.2.0/install.sh | sh`.
It uses ~/.local/bin and ~/.local/lib/zircon. Review the script first.
Remove the installer-created symlink and matching version directory to uninstall.
Debian files can be installed with apt using a local ./filename.deb path.
Bare apt installation needs a signed repository configured by the user.
Windows needs a native backend before a winget submission.

To offer apt by package name, copy the verified assets to a Linux checkout
with apt-utils and GnuPG. Run `tools/apt-repo.sh "$SIGNING_KEY_FINGERPRINT"`
with a dedicated release key. Verify the exported fingerprint independently.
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
| v1.3.0 | Hadean |
| v1.4.0 | Archean |
| v1.5.0 | Craton |
| v2.0.0 | Pangaea |

The landing page builds the default branch until a stable release is
available through the GitHub API. It then pins the clone to that tag.
