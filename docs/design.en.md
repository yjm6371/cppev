# cppev Design Document

## 1. Overview

cppev is a **C++11** event-driven networking library for Linux, designed to provide high-performance, low-dependency asynchronous I/O infrastructure for embedded Linux devices. Its core design philosophy is inspired by muduo, emphasising "one loop per thread" and the Reactor pattern.

---

## 2. Architecture

```
┌─────────────────────────────────────────────────────────────────┐
│  Applications (examples / embedagent / user code)               │
│  - derive EvApp, compose EvTcpAcceptor / EvHttpServer / ...     │
└───────────────────────┬─────────────────────────────────────────┘
                        │
┌───────────────────────▼─────────────────────────────────────────┐
│  framework  (cppev_framework)                                   │
│  EvApp  EvConfig  EvLogger  EvSockAddr  EvDnsResolver           │
│  EvTcpAcceptor  EvTcpConnector  EvTcpConnection                 │
│  EvUdpSocket  EvSerialPort  EvHttpServer                        │
│  EvInstanceLock  EvDaemon                                       │
└───────────────────────┬─────────────────────────────────────────┘
                        │
┌───────────────────────▼─────────────────────────────────────────┐
│  event  (cppev_event)                                           │
│  EvEventLoop  EvChannel  EvBuffer                               │
│  EvTimestamp  EvTimerId  EvSignalHandler                        │
│  EvEventLoopThread  EvEventLoopPool                             │
│  EvEpollPoller  EvTimerQueue                                    │
└───────────────────────┬─────────────────────────────────────────┘
                        │
┌───────────────────────▼─────────────────────────────────────────┐
│  extensions  (cppev_ext_curl / cppev_ext_json / cppev_ext_tls  │
│               cppev_ext_mqtt)                                   │
│  EvHttpClient  EvSseParser  EvLlmJson  EvJsonDocument           │
│  EvTlsContext  EvTlsConnection  EvTlsAcceptor  EvTlsConnector  │
│  EvMqttClient                                                   │
└─────────────────────────────────────────────────────────────────┘
```

### 2.1 Module Summary

| Module | Static Library | Responsibility |
|--------|----------------|----------------|
| `event` | `cppev_event` | Event loop core: epoll wrapper, Channel, Buffer, Timer |
| `framework` | `cppev_framework` | Application framework: TCP/UDP/HTTP/serial, config, logging |
| `extensions/curl` | `cppev_ext_curl` | Async HTTP client based on libcurl |
| `extensions/json` | `cppev_ext_json` | JSON DOM, SSE parser, OpenAI LLM JSON helpers |
| `extensions/tls` | `cppev_ext_tls` | TLS wrapper based on OpenSSL (acceptor/connector/connection) |
| `extensions/mqtt` | `cppev_ext_mqtt` | Async MQTT client based on libmosquitto |

---

## 3. Core Design: Reactor Pattern

cppev implements the classic **Reactor** pattern:

```
                     ┌──────────────────┐
  fd ready event ──► │  EvEpollPoller   │  epoll_wait()
                     └────────┬─────────┘
                              │ returns active EvChannel list
                     ┌────────▼─────────┐
                     │  EvEventLoop     │  dispatches events
                     └────────┬─────────┘
                              │ handleEvent()
                     ┌────────▼─────────┐
                     │  EvChannel       │  fires callbacks
                     └──────────────────┘
                        ↓          ↓
                  readCb_()    writeCb_()
```

### 3.1 EvChannel — I/O Event Handle

Every file descriptor (socket, serial port, eventfd) is managed by an `EvChannel`:
- Holds the fd and registers/deregisters interest events (`EPOLLIN`/`EPOLLOUT`) with the poller
- On readiness notification, dispatches the corresponding `readCb_`/`writeCb_`/`closeCb_`/`errorCb_`
- `tie(shared_ptr)` mechanism: holds a weak reference to the owning object during callback dispatch to prevent destruction mid-callback

### 3.2 EvBuffer — Ring Buffer

```
+------------------+------------------+-------------------+
| prependable area |  readable bytes  |   writable bytes  |
+------------------+------------------+-------------------+
0              readerIndex        writerIndex          capacity
```

- 8-byte prepend area for cheaply prepending frame-length fields
- `readFd()` uses `readv(2)` to read into multiple iovec in a single syscall
- Network byte-order integer helpers: `appendInt32`/`readInt32`, etc.

---

## 4. Thread Model

### 4.1 One Loop Per Thread

`EvEventLoop` captures the owning thread ID at construction time. All operations that touch the poller or any `EvChannel` are enforced via `assertInLoopThread()`.

```
Main thread                  Worker thread 1           Worker thread 2
  │                               │                         │
  EvEventLoop (main)         EvEventLoop (worker1)    EvEventLoop (worker2)
  EvTcpAcceptor                   │                         │
  nextLoop() ──────────────► connection A             connection B
                              (owned by this loop)
```

### 4.2 Cross-thread Dispatch

Two safe methods to post work to a loop thread:

| Method | Behaviour |
|--------|-----------|
| `runInLoop(cb)` | Executes immediately if called from the loop thread; otherwise equivalent to `queueInLoop` |
| `queueInLoop(cb)` | Appends to the pending task queue; executed at the end of the next loop iteration; wakes the loop via eventfd |

### 4.3 Thread Pool

`EvEventLoopPool` owns N `EvEventLoopThread` instances. Connections are distributed across worker threads via `getNextLoop()` (round-robin) or `getLoopForHash()` (hash-pinned). `EvApp::setThreadNum(n)` is the entry point.

### 4.4 EvEventLoopThread

Solves the constraint that "a loop must run on the thread that constructed it": constructs `EvEventLoop` inside the worker thread and hands the pointer back to the caller via a condvar handshake, guaranteeing that construction and `loop()` always execute on the same thread.

---

## 5. Timer System

```
EvEventLoop::runAfter / runAt / runEvery
        │
        ▼
  EvTimerQueue  (std::map<EvTimestamp, Timer*>)
        │
        ▼
  timerfd_create(2)  → EvChannel → handleRead()
        │
        ▼
  fires expired Timer callbacks
```

- Uses Linux `timerfd` rather than `ITIMER`; does not interfere with `SIGALRM`
- `EvTimerId` is a weak-reference token; `cancelTimer()` marks cancellation with no use-after-free risk

---

## 6. Signal Handling

`EvSignalHandler` uses the classic **pipe trick**:
1. The handler installed by `signal()` writes one byte to the pipe write-end (async-signal-safe)
2. The pipe read-end is monitored by an `EvChannel`, dispatching callbacks safely on the loop thread
3. Multiple callbacks may be registered for the same signal; they fire in registration order

---

## 7. Framework Layer — Core Classes

### 7.1 EvTcpConnection Lifecycle

```
construct  →  setCallbacks  →  start()
                                  │
                            enableReading
                                  │
                         ┌────────┴────────┐
                    handleRead()      handleWrite()
                         │
                  MessageCallback(conn, buf, ts)
                         │
                    handleClose() → CloseCallback
```

Ownership is managed via `shared_ptr<EvTcpConnection>`; `EvChannel::tie()` holds a weak reference to prevent destruction during event dispatch.

### 7.2 EvTcpConnector State Machine

```
kDisconnected
    │ connect()
    ▼
kResolving  ─── DNS success ───►  kConnecting
    │                                  │ EPOLLOUT fires
    │ DNS failure                  SO_ERROR==0 → kConnected → connectedCb_(fd)
    ▼                                  │ SO_ERROR!=0 → kFailed
kFailed ◄─── timeout ─────────────────┘
    │
    └── hasPolicy? → scheduleRetry → kDisconnected
                   : failedCb_()
```

Supports exponential back-off reconnect policy (`EvReconnectPolicy`) and connect timeout (`setConnectTimeout`).

### 7.3 EvHttpServer

- Lightweight HTTP/1.1 server with no external dependencies
- Route matching: exact path or prefix wildcard (`/api/*`); first registered match wins
- `EvHttpConnection` internal class encapsulates the per-connection parser state machine
- Does not support chunked transfer or WebSocket; intended for embedded configuration pages and REST APIs

### 7.4 EvConfig

- Three formats: `--key=value`, `--flag`, `--config=PATH`
- Config file (`key=value` lines) has lower precedence than CLI arguments
- Supports daemon mode, pid file, logging backend, and other framework-level settings
- Extend with application-specific options by overriding `parseOption()`

### 7.5 EvLogger

- Four severity macros: `LOGD/LOGI/LOGW/LOGE` (printf-style)
- Backends: stdout / stderr / syslog / UDP / rotating file
- In-memory ring buffer: `dumpRingBuffer(fd)` can be called from a crash signal handler to emit recent log entries
- Thread-safe: `write()` holds a mutex for the duration of each call

---

## 8. Extensions Layer

### 8.1 EvHttpClient (libcurl multi-socket)

Integration principle:
```
libcurl multi-socket API
  ┌─ CURLMOPT_SOCKETFUNCTION ──► EvChannel (per curl socket fd)
  │    watch/unwatch fd           enableReading / enableWriting
  │
  └─ CURLMOPT_TIMERFUNCTION  ──► EvEventLoop::runAfter()
       arm/cancel curl timer      curl_multi_socket_action(TIMEOUT)
```

All HTTP I/O shares the same epoll instance as the rest of the application; no additional threads are needed. Supports concurrent-request limiting (`maxInFlight`), retry policies (`EvHttpRetryPolicy`), and streaming transfers (SSE/download).

### 8.2 EvSseParser

Incremental line parser designed for OpenAI-compatible SSE streams:
- `data: <json>` lines trigger `dataCb_`
- `data: [DONE]` triggers `doneCb_`
- Handles incomplete lines split across chunks via an internal line buffer

### 8.3 EvLlmJson

OpenAI Chat Completions JSON toolkit:
- `buildChatRequestJson` — builds the request body (including `tools`/`tool_choice` fields)
- `parseChatResponse` — parses a non-streaming response
- `parseStreamDelta` — parses a single SSE delta
- `EvLlmStreamAccumulator` — reassembles streaming `tool_call` delta fragments into complete `EvLlmToolCall` objects

### 8.4 TLS Layer

```
EvTlsContext  (SSL_CTX RAII)
      ├── server(cert, key, [ca])  →  EvTlsAcceptor
      └── client([verify, ca])    →  EvTlsConnector
                                          │ connected fd
                                    EvTlsConnection  (OpenSSL BIO + EvChannel)
```

`skipTimeCheck=true` is provided specifically for embedded devices with unreliable RTCs: it skips certificate `notBefore`/`notAfter` validation while keeping chain and signature verification active.

### 8.5 EvMqttClient (libmosquitto non-threaded)

```
mosquitto_connect_async()
      │
      ▼
EvChannel(mosquitto_socket())
  ├── readable → mosquitto_loop_read()
  ├── writable → mosquitto_loop_write()
  └── timer(1s) → mosquitto_loop_misc()  (keepalive / PINGREQ)
```

Auto-reconnect uses `EvEventLoop::runAfter()` with exponential back-off. After a reconnect the socket fd may change; `updateChannel()` rebuilds the `EvChannel` on the new fd.

---

## 9. Key Design Decisions

### 9.1 PIMPL

Core classes (`EvEventLoop`, `EvBuffer`, `EvEventLoopPool`, etc.) use the PIMPL idiom to hide implementation details (std::vector, poller, timer queue) in `.cpp` files, minimising header dependencies and keeping the ABI stable.

### 9.2 No Exceptions

The library does not use exceptions anywhere. Errors are communicated via return codes (`bool`, `nullptr`, `ssize_t`) or callback arguments.

### 9.3 weak_ptr to Prevent Use-After-Free in Callbacks

`EvTcpConnection` inherits from `enable_shared_from_this`; `EvChannel::tie()` stores a weak reference; before dispatching events `lock()` checks whether the object is still alive, making it safe to destroy a connection from within its own callback.

### 9.4 Strict C++11 Compatibility

No C++14 or later features are used (no `make_unique`, no structured bindings, etc.), ensuring the library compiles with GCC 4.8+ embedded toolchains.

---

## 10. Directory Structure

```
cppev/
├── event/
│   ├── include/       — public headers (ev_event_loop.h, etc.)
│   └── src/           — implementation and internal headers (ev_poller.h, ev_timer_queue.h)
├── framework/
│   ├── include/       — public headers
│   └── src/
├── extensions/
│   ├── include/       — public headers
│   ├── src/
│   └── third_party/cjson/
├── examples/          — examples (header + main.cpp pairs)
├── tests/             — GTest unit tests
└── CMakeLists.txt
```
