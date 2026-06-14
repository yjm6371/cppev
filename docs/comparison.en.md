# cppev vs. Other Networking Libraries

This page helps you decide whether cppev fits your project. cppev targets
**embedded Linux** with **C++11**, **minimal dependencies**, and a **single-threaded
Reactor** model.

## Quick Comparison

| | cppev | muduo | libevent | Boost.Asio |
|---|-------|-------|----------|------------|
| Language | C++11 | C++11 | C (+ C++ wrappers) | C++11/14/17+ |
| Primary platform | Linux epoll | Linux epoll | cross-platform | cross-platform |
| Thread model | one loop per thread | one loop per thread | event_base | executor / io_context |
| Exceptions | no | no (library) | C callbacks | yes (C++ style) |
| HTTP server | minimal embedded | yes | via libevent/http | separate (Beast) |
| TLS / MQTT | optional extensions | via external | via bufferevent_openssl | via OpenSSL / custom |
| Typical binary focus | static lib, small firmware | server apps | general purpose | general purpose |
| muduo lineage | inspired, not a fork | original | independent | independent |

## When cppev Is a Good Fit

- Industrial gateway, edge node, or appliance running **embedded Linux**
- Toolchain locked to **GCC 4.8+ / C++11**
- You want **EvApp + TCP/HTTP/serial** in one cohesive library without Boost
- You need **async HTTP client + JSON/SSE** for cloud API calls (e.g. with
  [embedagent](https://github.com/YOUR_ORG/embedagent))
- You prefer **no exceptions** and explicit error callbacks

## When to Choose Something Else

| Need | Consider |
|------|----------|
| Desktop/server on Windows or macOS | muduo (Linux), Boost.Asio, or libevent |
| Full HTTP/2, WebSocket, reverse proxy | nginx, proxygen, or dedicated stacks |
| Maximum ecosystem / Stack Overflow answers | Boost.Asio |
| Smallest C footprint, no C++ | libevent, libuv |
| High-level LLM agent framework | embedagent (built on cppev) or Python/TS SDKs |

## Design Lineage: muduo

cppev's Reactor layout (EvEventLoop, EvChannel, Buffer, TcpConnection,
one-loop-per-thread) follows patterns popularized by
[muduo](https://github.com/chenshuo/muduo). **No muduo source code is included.**

Differences from muduo in cppev:

- Modular **static libraries** (`event` / `framework` / `extensions`) for
  smaller firmware images
- Optional **curl / MQTT / LLM JSON** extensions for IoT + cloud workflows
- **EvApp** lifecycle, serial port, and embedded-oriented TLS options
  (`skipTimeCheck` for bad RTC)
- Stricter **embedded documentation** (cross-compile, external Makefile)

## vs. libevent

libevent is mature, C-first, and widely packaged. cppev offers a **C++11 object
model** (RAII channels, `std::function` callbacks) aligned with application code
in embedagent and similar projects. libevent is better if you need portable
Windows/macOS support from a single dependency.

## vs. Boost.Asio

Asio is feature-rich and standard-track (`std::execution` ecosystem). It pulls a
large header surface and often newer C++ standards in examples. cppev stays
**C++11-only** and **static-link friendly** for ARM firmware builds without
Boost.

## Related Projects in This Workspace

| Project | Role |
|---------|------|
| [embedagent](https://github.com/YOUR_ORG/embedagent) | LLM agent layer on top of cppev |
| [agent.cpp](https://github.com/mozilla-ai/agent.cpp) | Local llama.cpp agents (different niche) |

## Feedback

If you evaluated cppev against another library, open an issue — we can extend
this comparison table.
