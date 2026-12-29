# Reporting a vulnerability

[Open a private security report](https://github.com/erson/zircon/security/advisories/new)
if you suspect Zircon can expose files outside a site, leak private data,
crash on a request or perform an unintended operation. Use the same channel
for the installer, command-line tools and MCP integration.

Keep sensitive reports out of public issues, discussions and pull requests.
Include what you can safely share.

- Zircon version or commit, operating system and relevant options
- A minimal local example that uses dummy data
- Expected behavior, observed behavior and likely impact

Remove credentials, private files and identifying logs. Only test systems
you own or have permission to test. Keep follow-up details in the private
report so the maintainer can coordinate a fix and disclosure with you.

Zircon is experimental. See the [threat model](docs/threat-model.md) for
the intended trust boundaries and the [operations guide](docs/operations.md)
for configuration guidance.
