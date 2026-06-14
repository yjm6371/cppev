# Changelog

All notable changes to this project are documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [0.1.0] - 2026-06-13

### Added

- **event layer** — `EvEventLoop`, `EvChannel`, `EvBuffer`, `EvTimestamp`,
  `EvTimerId`, `EvSignalHandler`, `EvEventLoopThread`, `EvEventLoopPool`,
  epoll-based poller
- **framework layer** — `EvApp`, `EvConfig`, `EvLogger`, TCP acceptor/connector/
  connection, UDP socket, HTTP server, serial port, DNS resolver, daemon and
  instance lock helpers
- **extensions** — HTTP client (libcurl), JSON/SSE/LLM JSON helpers (vendored
  cJSON), TLS (OpenSSL), MQTT client (libmosquitto, optional)
- CMake install rules and `find_package(cppev)` config package export
- CMake presets for host debug/release and ARM32/AArch64 cross builds
- Cross-compilation toolchains under `cmake/toolchains/`
- 10 unit tests (event layer) and 8 example programs
- Design and usage documentation (English and Chinese)

[0.1.0]: https://github.com/YOUR_ORG/cppev/releases/tag/v0.1.0
