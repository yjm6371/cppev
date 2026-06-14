# cppev Roadmap

This document lists planned work, explicit non-goals, and known gaps as of
**v0.1.0**. Priorities may change based on community feedback.

## v0.1.x — Current (Stable Baseline)

Shipped in the initial release:

- Event loop (epoll), Channel, Buffer, timers, signal handling
- Framework: TCP/UDP/HTTP/serial, EvApp, DNS, daemon helpers
- Extensions: curl HTTP client, JSON/SSE/LLM JSON, TLS, MQTT (optional)
- CMake presets, cross-compilation toolchains, `find_package(cppev)`
- 10 event/extensions unit tests, 8 examples

## v0.2.x — Planned (High Priority)

| Item | Rationale |
|------|-----------|
| Framework layer unit tests | TCP/HTTP parsing, DNS mock tests; today only event layer is covered |
| HTTP client integration tests | Local mock server for retry, timeout, SSE streaming |
| Fix ASan leak reports in JSON tests | Enable sanitizers in CI without false failures |
| Minimal connection/buffer benchmarks | Document baseline memory and latency for embedded sizing |
| Doxygen or header-level API index | Lower onboarding cost for new contributors |

## v0.3.x — Planned (Medium Priority)

| Item | Rationale |
|------|-----------|
| MQTT 5 support | Currently MQTT 3.1.1 via libmosquitto |
| HTTP server: optional chunked encoding | Useful for firmware upload endpoints |
| Documented extension feature matrix | Which `CPPEV_BUILD_*` / find_package targets exist per install |
| pkg-config `.pc` files | Easier non-CMake integration |

## Explicit Non-Goals

These are **out of scope** unless requirements change significantly:

| Topic | Reason |
|-------|--------|
| Windows / macOS backends | Project targets embedded Linux + epoll only |
| WebSocket server/client | Complexity vs. embedded use cases |
| Full HTTP/1.1 reverse proxy | Use nginx or similar at the edge |
| C++14/17 migration | Must remain GCC 4.8+ / C++11 compatible |
| Built-in thread pool | Prefer explicit `EvEventLoopPool`; one loop per thread |

## Relationship to Other Projects

See [docs/comparison.en.md](docs/comparison.en.md) for a detailed comparison
with muduo, libevent, Boost.Asio, and similar libraries.

## How to Influence the Roadmap

- Open a GitHub issue tagged `enhancement` with your use case (hardware, scale,
  protocol requirements).
- PRs for roadmap items are welcome — discuss large changes in an issue first.
