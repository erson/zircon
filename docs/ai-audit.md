# Reviewing AI-assisted changes

Zircon is an experimental C server. This checklist records review targets.
An independent production security audit is still outstanding.

- Trace new CLI options through defaults, config parsing, overrides, `check`
  and both server modes. Check invalid values in `test/test_config.py`.
- In `src/connection.c`, check root-relative file lookup, descriptor ownership,
  error cleanup and keep-alive reset. Test HEAD and GET on the same socket.
- Check that the selected file, MIME type, validators, ranges and cache policy
  agree after routing and compression. Include missing files and symlinks.
- Run `make strict`, `make test` and `make sanitize`. For parser changes, also
  run `make fuzz`. Record the platform and any skipped checks.
- Review platform-specific event and sendfile paths on the target OS before
  making portability claims.

See the [threat model](threat-model.md) and [test guide](../test/README.md).
