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
