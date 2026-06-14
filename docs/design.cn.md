# cppev 设计说明书

## 1. 项目定位

cppev 是一个基于 **C++11** 的 Linux 事件驱动网络库，目标是为嵌入式 Linux 设备提供高性能、低依赖的异步 I/O 基础设施。核心设计思想来自 muduo，强调"one loop per thread"和 Reactor 模式。

---

## 2. 整体架构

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

### 2.1 模块说明

| 模块 | 静态库 | 职责 |
|------|--------|------|
| `event` | `cppev_event` | 事件循环核心：epoll 封装、Channel、Buffer、Timer |
| `framework` | `cppev_framework` | 应用框架：TCP/UDP/HTTP/串口、配置、日志 |
| `extensions/curl` | `cppev_ext_curl` | 基于 libcurl 的异步 HTTP 客户端 |
| `extensions/json` | `cppev_ext_json` | JSON DOM、SSE 解析器、OpenAI LLM JSON 助手 |
| `extensions/tls` | `cppev_ext_tls` | 基于 OpenSSL 的 TLS 封装（acceptor/connector/connection） |
| `extensions/mqtt` | `cppev_ext_mqtt` | 基于 libmosquitto 的异步 MQTT 客户端 |

---

## 3. 核心设计：Reactor 模式

cppev 实现了经典的 **Reactor** 模式：

```
                     ┌──────────────────┐
  fd 就绪事件  ──►   │  EvEpollPoller   │  epoll_wait()
                     └────────┬─────────┘
                              │ 返回活跃 EvChannel 列表
                     ┌────────▼─────────┐
                     │  EvEventLoop     │  分发事件
                     └────────┬─────────┘
                              │ handleEvent()
                     ┌────────▼─────────┐
                     │  EvChannel       │  回调分发
                     └──────────────────┘
                        ↓          ↓
                  readCb_()    writeCb_()
```

### 3.1 EvChannel — I/O 事件句柄

每个文件描述符（socket、serial、eventfd）都由一个 `EvChannel` 管理：
- 持有 fd，向 poller 注册/注销感兴趣事件（`EPOLLIN`/`EPOLLOUT`）
- 收到就绪通知后，调用对应的 `readCb_`/`writeCb_`/`closeCb_`/`errorCb_`
- `tie(shared_ptr)` 机制：在回调期间持有对象的弱引用，防止回调过程中对象被析构

### 3.2 EvBuffer — 非连续缓冲区

```
+------------------+------------------+-------------------+
| prependable area |  readable bytes  |   writable bytes  |
+------------------+------------------+-------------------+
0              readerIndex        writerIndex          capacity
```

- 8 字节 prepend 区用于廉价地前置帧长度字段
- `readFd()` 使用 `readv(2)` 一次调用读入多个 iovec，避免多次系统调用
- 网络字节序整数读写：`appendInt32`/`readInt32` 等

---

## 4. 线程模型

### 4.1 One Loop Per Thread

`EvEventLoop` 在构造时记录所在线程 ID，所有涉及 poller 和 Channel 的操作都通过 `assertInLoopThread()` 强制要求在该线程执行。

```
主线程                     工作线程 1                工作线程 2
  │                            │                         │
  EvEventLoop (main)      EvEventLoop (worker1)    EvEventLoop (worker2)
  EvTcpAcceptor                │                         │
  nextLoop() ──────────►  connection A             connection B
                          (专属此 loop 线程)
```

### 4.2 跨线程投递

两种方式安全地向 loop 线程投递工作：

| 方法 | 行为 |
|------|------|
| `runInLoop(cb)` | 若在 loop 线程则立即执行；否则等价于 `queueInLoop` |
| `queueInLoop(cb)` | 追加到待执行队列，下一次 loop 迭代末尾执行，通过 eventfd 唤醒 |

### 4.3 线程池

`EvEventLoopPool` 持有 N 个 `EvEventLoopThread`，通过 `getNextLoop()`（轮询）或 `getLoopForHash()`（哈希固定）将连接分配到工作线程。`EvApp::setThreadNum(n)` 是启用线程池的入口。

### 4.4 EvEventLoopThread

解决"loop 必须在构造它的线程上运行"这一约束：在内部线程中构造 `EvEventLoop`，通过条件变量将指针回传给调用方，确保构造和 `loop()` 始终在同一线程。

---

## 5. 定时器系统

```
EvEventLoop::runAfter / runAt / runEvery
        │
        ▼
  EvTimerQueue  (基于 std::map<EvTimestamp, Timer*>)
        │
        ▼
  timerfd_create(2)  → EvChannel → handleRead()
        │
        ▼
  触发到期 Timer 的 callback
```

- 使用 Linux `timerfd` 而非 `ITIMER`，不会干扰 `SIGALRM`
- `EvTimerId` 是弱引用令牌，`cancelTimer()` 标记取消，无 use-after-free 风险

---

## 6. 信号处理

`EvSignalHandler` 使用经典的 **pipe trick**：
1. `signal()` 安装的处理函数只写一个字节到 pipe 写端（async-signal-safe）
2. pipe 读端由 `EvChannel` 监听，在 loop 线程安全地分发回调
3. 同一信号可注册多个回调，按注册顺序依次调用

---

## 7. framework 层核心类

### 7.1 EvTcpConnection 生命周期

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

所有权通过 `shared_ptr<EvTcpConnection>` 管理；`EvChannel::tie()` 持有弱引用防止 mid-dispatch 析构。

### 7.2 EvTcpConnector 状态机

```
kDisconnected
    │ connect()
    ▼
kResolving  ─── DNS 成功 ───►  kConnecting
    │                               │ EPOLLOUT
    │ DNS 失败                   SO_ERROR==0 → kConnected → connectedCb_(fd)
    ▼                               │ SO_ERROR!=0 → kFailed
kFailed ◄─── 超时 ─────────────────┘
    │
    └── hasPolicy? → scheduleRetry → kDisconnected
                   : failedCb_()
```

支持指数退避重连策略（`EvReconnectPolicy`）和连接超时（`setConnectTimeout`）。

### 7.3 EvHttpServer

- 轻量级 HTTP/1.1 服务器，无外部依赖
- 路由匹配：精确路径 或 前缀通配符（`/api/*`），按注册顺序首匹配
- `EvHttpConnection` 内部类封装每条持久连接的 parser 状态机
- 不支持 chunked transfer、WebSocket，定位为嵌入式配置页/REST API

### 7.4 EvConfig

- `--key=value` / `--flag` / `--config=PATH` 三种格式
- 配置文件（`key=value` 行）优先级低于命令行参数
- 支持 daemon、pid file、日志后端等框架级配置
- 通过继承 `parseOption()` 扩展应用级参数

### 7.5 EvLogger

- 四个级别宏：`LOGD/LOGI/LOGW/LOGE`（printf 风格）
- 后端：stdout / stderr / syslog / UDP / rotating file
- 内存环形缓冲区：崩溃时可在 signal handler 中通过 `dumpRingBuffer(fd)` 输出最近日志
- 线程安全：`write()` 全程加锁，多线程场景无竞争

---

## 8. extensions 层

### 8.1 EvHttpClient（libcurl multi-socket）

核心集成原理：
```
libcurl multi-socket API
  ┌─ CURLMOPT_SOCKETFUNCTION ──► EvChannel (per curl socket fd)
  │    watch/unwatch fd           enableReading / enableWriting
  │
  └─ CURLMOPT_TIMERFUNCTION  ──► EvEventLoop::runAfter()
       arm/cancel curl timer      curl_multi_socket_action(TIMEOUT)
```

所有 HTTP I/O 与主业务共用同一 epoll 实例，无需额外线程。支持并发限制队列（`maxInFlight`）、重试策略（`EvHttpRetryPolicy`）、流式传输（SSE/download）。

### 8.2 EvSseParser

增量式行解析器，专为 OpenAI 兼容的 SSE 格式设计：
- 识别 `data: <json>` 行触发 `dataCb_`
- 识别 `data: [DONE]` 触发 `doneCb_`
- 支持跨 chunk 的不完整行缓冲

### 8.3 EvLlmJson

OpenAI Chat Completions JSON 工具集：
- `buildChatRequestJson` — 构建请求体（含 tools/tool_choice 字段）
- `parseChatResponse` — 解析非流式响应
- `parseStreamDelta` — 解析单个 SSE delta
- `EvLlmStreamAccumulator` — 将流式 tool_call delta 片段组装为完整 `EvLlmToolCall`

### 8.4 TLS 层

```
EvTlsContext  (SSL_CTX RAII)
      ├── server(cert, key, [ca])  →  EvTlsAcceptor
      └── client([verify, ca])    →  EvTlsConnector
                                          │ connected fd
                                    EvTlsConnection  (OpenSSL BIO + EvChannel)
```

`skipTimeCheck=true` 专门应对嵌入式设备 RTC 不准的场景（跳过证书时间检查，保留链路和签名验证）。

### 8.5 EvMqttClient（libmosquitto non-threaded）

```
mosquitto_connect_async()
      │
      ▼
EvChannel(mosquitto_socket())
  ├── readable → mosquitto_loop_read()
  ├── writable → mosquitto_loop_write()
  └── timer(1s) → mosquitto_loop_misc()  (keepalive / PINGREQ)
```

自动重连使用 `EvEventLoop::runAfter()` 实现指数退避，重连后 socket fd 可能变化，通过 `updateChannel()` 重建 EvChannel。

---

## 9. 关键设计决策

### 9.1 PIMPL

`EvEventLoop`、`EvBuffer`、`EvEventLoopPool` 等核心类采用 PIMPL，将实现细节（std::vector、poller、timer queue）隐藏在 `.cpp`，减少头文件依赖，保持 ABI 稳定。

### 9.2 无异常

全库不使用异常，错误通过返回 `bool`、`nullptr`、`ssize_t` 或回调参数传递。

### 9.3 weak_ptr 防止回调期间 use-after-free

`EvTcpConnection` 继承 `enable_shared_from_this`；`EvChannel::tie()` 持有弱引用；回调分发前通过 `lock()` 检查对象是否仍然存活，使得"在回调中析构连接"成为安全操作。

### 9.4 C++11 严格兼容

不使用 C++14 及以上特性（无 `make_unique`、无结构化绑定等），确保在 GCC 4.8+ 嵌入式工具链上可编译。

---

## 10. 目录结构

```
cppev/
├── event/
│   ├── include/       ─ 公共头文件（ev_event_loop.h 等）
│   └── src/           ─ 实现及内部头（ev_poller.h, ev_timer_queue.h）
├── framework/
│   ├── include/       ─ 公共头文件
│   └── src/
├── extensions/
│   ├── include/       ─ 公共头文件
│   ├── src/
│   └── third_party/cjson/
├── examples/          ─ 示例（纯头文件 + main.cpp）
├── tests/             ─ GTest 单元测试
└── CMakeLists.txt
```
