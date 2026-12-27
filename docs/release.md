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

- Homebrew has a source-only HEAD formula in Formula/zircon.rb. Use a
  trusted tap after changes land. Upgrade with `brew upgrade --fetch-HEAD
  zircon` and remove with `brew uninstall zircon`.
- Debian needs dpkg-dev, Python, Make and a compiler. Run
  `tools/deb.sh 0.1.0`, inspect `dpkg-deb -I bin/zircon.deb`, and install or
  upgrade using `sudo apt install ./bin/zircon.deb`. Use
  `sudo apt remove zircon` to remove it after stopping and disabling the
  socket and service. Keep site content separate from packaged samples.
- The package includes conf/zircon.socket and conf/zircon.service. Review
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
- The workflow builds Linux x86_64 and ARM64, Intel and Apple Silicon
  macOS archives. A version tag triggers a draft release. Only tag after
  authorization. Verify runner availability, clean-tree tests and
  package smoke checks on each target. Check downloads with
  `sha256sum -c SHA256SUMS` from a directory containing all artifacts.
  The optional TLS binary needs platform library dependencies and is
  built from source separately. No signed artifacts or reproducible
  archive bytes are guaranteed. Pin compiler, linker, SDK, zlib and
  source tree when comparing builds.
