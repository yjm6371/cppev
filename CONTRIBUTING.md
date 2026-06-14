# Contributing to cppev

Thank you for your interest in cppev. This document explains how to build,
test, and submit changes.

## Before You Start

- Read [docs/design.en.md](docs/design.en.md) (or [design.cn.md](docs/design.cn.md))
  for architecture and invariants.
- **C++11 only.** Do not use C++14/17/20 features (`std::make_unique`,
  structured bindings, `std::optional`, etc.).
- **No exceptions** in library code. Propagate errors via return values or
  callbacks.
- Follow naming in [.cursor/rules/cpp-coding-standards.mdc](.cursor/rules/cpp-coding-standards.mdc)
  (or match existing code style if the rule file is absent).

## Development Setup

```bash
git clone https://github.com/yjm6371/cppev.git
cd cppev

# Recommended (CMake 3.21+, Ninja)
cmake --preset host-debug -DCPPEV_ENABLE_SANITIZERS=OFF
cmake --build --preset host-debug
ctest --test-dir build/host-debug --output-on-failure

# Without Ninja
cmake -B build -G "Unix Makefiles" -DCMAKE_BUILD_TYPE=Debug \
      -DCPPEV_BUILD_TESTS=ON -DCPPEV_ENABLE_SANITIZERS=OFF
cmake --build build -j$(nproc)
ctest --test-dir build --output-on-failure
```

Optional dependencies: `libcurl-dev`, `libssl-dev`, `libmosquitto-dev` (MQTT
extension is skipped automatically if libmosquitto is missing).

## Pull Request Checklist

- [ ] Builds cleanly on Linux with `-Wall -Wextra -Wpedantic`
- [ ] All existing unit tests pass (`ctest`)
- [ ] New behaviour has unit tests when practical (event/extensions layers)
- [ ] Public API changes are documented in `docs/usage.*.md` or `docs/design.*.md`
- [ ] No unrelated formatting or drive-by refactors
- [ ] Comments explain *why*, not *what* (English only in source files)

## Code Layout

| Directory | Purpose |
|-----------|---------|
| `event/` | Core Reactor loop (EvEventLoop, Channel, Buffer, Timer) |
| `framework/` | TCP/UDP/HTTP/serial, EvApp, EvConfig |
| `extensions/` | Optional curl, json, tls, mqtt |
| `examples/` | Standalone demo programs |
| `tests/` | GTest unit tests (event + extensions today) |

One class per file; header name matches class (`EvEventLoop` → `ev_event_loop.h`).

## Commit Messages

Use imperative, concise subjects (≤ 72 characters):

```
add EvUdpSocket broadcast helper
fix timer cancel during epoll wakeup
docs: clarify cross-compilation sysroot usage
```

## Reporting Issues

Include:

- Compiler and distro version (`g++ --version`, `/etc/os-release`)
- CMake configure line and build type
- Minimal reproduction steps or failing test name

Security-sensitive reports: see [SECURITY.md](SECURITY.md).

## License

By contributing, you agree that your contributions are licensed under the
project's [MIT License](LICENSE).
