[中文文档](README.cn.md)

# cppev

![CI](https://github.com/yjm6371/cppev/actions/workflows/ci.yml/badge.svg)
[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)

**cppev** is a **C++11** event-driven networking library for **embedded Linux**.
It implements the Reactor pattern (one loop per thread, epoll-based) with a
minimal dependency footprint.

## Features

- **Three layers:** `event` (loop/channel/buffer/timer) → `framework`
  (TCP/UDP/HTTP/serial/DNS/EvApp) → optional `extensions` (HTTP client, JSON/SSE,
  TLS, MQTT)
- **Strict C++11** — compatible with GCC 4.8+ cross-compilation toolchains
- **No exceptions** — errors via return values and callbacks
- **PIMPL + weak_ptr tie** — safe callbacks without use-after-free
- **CMake presets** for host debug/release and ARM/AArch64 cross builds
- **`find_package(cppev)`** — install and consume from downstream projects

## Platform Support

| Platform | Status |
|----------|--------|
| Linux (epoll) | Supported |
| Windows / macOS | Not implemented (CMake macros exist but no backend) |

## Quick Start

Requires CMake 3.21+ (for presets) and a C++11 compiler.

```bash
cmake --preset host-debug
cmake --build --preset host-debug
ctest --test-dir build/host-debug --output-on-failure
```

Manual configure (CMake 3.14+):

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j$(nproc)
```

**Dependencies** (as needed):

| Package | Used by |
|---------|---------|
| libcurl | HTTP client extension |
| OpenSSL | TLS extension |
| libmosquitto | MQTT extension (optional; skipped if not found) |
| GTest | Unit tests |

## Minimal Example

```cpp
#include <ev_app.h>
#include <ev_config.h>

class MyApp : public cppev::framework::EvApp {
protected:
    void onStart() override { LOGI("started"); }
    void onStop() override  { LOGI("stopped"); }
};

int main(int argc, char* argv[]) {
    cppev::framework::EvConfig cfg;
    cfg.parse(argc, argv);
    MyApp app(cfg);
    app.run();
    return 0;
}
```

## Headers

| Use case | Include |
|----------|---------|
| Event loop only | `#include <cppev_event.h>` |
| Application framework | `#include <cppev_framework.h>` |
| HTTP client | `#include <cppev_curl.h>` |
| JSON / LLM helpers | `#include <cppev_json.h>` |
| TLS | `#include <cppev_tls.h>` |
| MQTT | `#include <cppev_mqtt.h>` |

## Documentation

| Document | Description |
|----------|-------------|
| [Usage (EN)](docs/usage.en.md) | Build, EvApp, TCP/HTTP/TLS/MQTT examples |
| [Usage (CN)](docs/usage.cn.md) | 中文使用说明 |
| [Design (EN)](docs/design.en.md) | Architecture and design decisions |
| [Design (CN)](docs/design.cn.md) | 中文设计说明书 |
| [Cross-compilation](docs/cross-compilation.md) | ARM32 / AArch64 toolchains |
| [External Makefile](docs/external-makefile-build.md) | Integrate without CMake |
| [Comparison (EN/CN)](docs/comparison.en.md) | vs. muduo, libevent, Boost.Asio |
| [Contributing](CONTRIBUTING.md) | Build, test, PR guidelines |
| [Security](SECURITY.md) | Vulnerability reporting, TLS notes |
| [Roadmap](ROADMAP.md) | Planned features and non-goals |

## Downstream Projects

- [embedagent](https://github.com/yjm6371/embedagent) — embedded Linux LLM
  agent library built on cppev

## License

MIT — see [LICENSE](LICENSE). Third-party notices in
[THIRD_PARTY_NOTICES](THIRD_PARTY_NOTICES).
