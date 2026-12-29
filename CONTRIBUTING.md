# Contributing to Zircon

Thanks for helping with Zircon. This project is an experimental, AI-assisted C
systems-programming project, so contributions should prioritize correctness,
reproducibility, and precise claims over feature breadth.

## First contributions

Read the [community guidelines](CODE_OF_CONDUCT.md). Pick a small task
below or check [issues for new contributors](https://github.com/erson/zircon/labels/good%20first%20issue).
For larger changes, [discuss your approach](https://github.com/erson/zircon/discussions/categories/ideas)
before you start.

| Task | Where to start | What to include |
| --- | --- | --- |
| Test a release on another machine | [Quick start](README.md#try-it) | OS, CPU, version and the first command that needs clarification |
| Improve a framework example | [Guide](docs/guide.md) | Build command, output directory and a verified preview command |
| Add a Doctor regression test | [Site tests](test/test_site.py) | A tiny local fixture and the expected finding |
| Verify compression on Linux or macOS | [Optimize tests](test/optimize.py) | Results with and without the optional Brotli command |

Fork the repository, create a branch and open a pull request against
`main`. Describe what changed and how you tested it. For documentation,
check the links and run any example you changed.

## Before submitting code changes

[Build from source](README.md#build-from-source). Run these checks in order
because they share build directories:

```bash
make strict
make test
make sanitize
```

If you touch HTTP parsing, path handling, file serving, defensive headers,
rate limiting, or connection state transitions, include tests or document a
clear manual verification path.

## Contribution guidelines

- Keep changes small and reviewable.
- Preserve existing behavior unless you are fixing a documented bug.
- Keep documentation claims precise and modest.
- Do not describe Zircon as production-ready or as a replacement for nginx,
  Caddy, or another maintained production server.
- Avoid unsupported security claims. For example, do not mention SQL injection
  unless SQL-related functionality actually exists.
- Add or update tests for parser, path, and security-sensitive changes.
- Avoid adding heavy dependencies unless the tradeoff is documented.
- Keep Linux and macOS portability in mind where practical.

## Code style

- Use 4-space indentation.
- Keep C code compatible with the project Makefile and existing compiler modes.
- Keep functions focused and name ownership/lifetime expectations clearly.
- Prefer bounded string and buffer handling.
- Comment non-obvious behavior and security-sensitive decisions.

## Reporting issues

Use the [issue forms](https://github.com/erson/zircon/issues/new/choose)
for non-sensitive reports. For a bug, include the following details.

- commit hash
- OS and compiler
- command used
- proof-of-concept request or input, if relevant
- expected behavior
- actual behavior

[Report vulnerabilities privately](SECURITY.md). For setup questions, see
[Support](SUPPORT.md).

See the [test matrix](test/README.md), [architecture](docs/architecture.md) and [release checklist](docs/release.md).
