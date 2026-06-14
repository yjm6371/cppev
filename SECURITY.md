# Security Policy

## Supported Versions

| Version | Supported |
|---------|-----------|
| 0.1.x   | Yes       |

Security fixes are applied to the latest `0.1.x` release on the default branch.

## Reporting a Vulnerability

**Please do not open public GitHub issues for security vulnerabilities.**

Report privately to the maintainers (replace with your contact when publishing):

- Email: `YOUR_EMAIL@example.com`
- Or GitHub private security advisory (if enabled on the repository)

Include:

- Affected version and component (TLS, HTTP client, MQTT, etc.)
- Steps to reproduce
- Impact assessment (remote code execution, data leak, denial of service)

We aim to acknowledge reports within **7 days** and provide a fix or mitigation
plan within **30 days** for confirmed issues.

## Known Security Considerations

### TLS certificate validation

`EvTlsContext` supports `skipTimeCheck` for embedded devices with unreliable
RTC clocks. When enabled, certificate **expiry is not checked**; chain and
signature validation still apply. Do not use `skipTimeCheck` on internet-facing
services unless you understand the trade-off.

### HTTP client (libcurl)

`EvHttpClient` follows libcurl TLS settings. Ensure CA bundles are up to date on
deployed devices. Do not disable certificate verification in production.

### No authentication in EvHttpServer

`EvHttpServer` is a minimal embedded HTTP parser. It does **not** provide
authentication, rate limiting, or request size hardening suitable for direct
internet exposure. Place it behind a reverse proxy or VPN when needed.

### Denial of service

Applications must enforce their own limits on connection count, request body
size, and timer frequency. cppev does not implement global resource caps.

### Dependency updates

Third-party components:

- **cJSON** (vendored) — see [THIRD_PARTY_NOTICES](THIRD_PARTY_NOTICES)
- **libcurl / OpenSSL / libmosquitto** — keep system or sysroot packages patched

## Secure Development Practices

- Run release builds with `-DNDEBUG`; use `assert()` only for programmer errors.
- Avoid logging secrets (API keys, passwords) via `EvLogger`.
- Cross-compile with a maintained sysroot (Buildroot/Yocto) that receives
  security updates.
