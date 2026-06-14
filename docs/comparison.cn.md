# cppev 与其他网络库对比

本文帮助判断 cppev 是否适合你的项目。cppev 面向 **嵌入式 Linux**、**C++11**、
**依赖极少**、**单线程 Reactor** 模型。

## 快速对比

| | cppev | muduo | libevent | Boost.Asio |
|---|-------|-------|----------|------------|
| 语言 | C++11 | C++11 | C（+ C++ 封装） | C++11/14/17+ |
| 主要平台 | Linux epoll | Linux epoll | 跨平台 | 跨平台 |
| 线程模型 | one loop per thread | one loop per thread | event_base | executor / io_context |
| 异常 | 不使用 | 库内不使用 | C 回调 | C++ 异常风格 |
| HTTP 服务端 | 精简嵌入式 | 有 | libevent/http | 需 Beast 等 |
| TLS / MQTT | 可选扩展 | 需外部库 | OpenSSL 等 | OpenSSL / 自研 |
| 典型场景 | 静态库、小型固件 | 服务端应用 | 通用 | 通用 |
| 与 muduo 关系 | 受启发，非 fork | 原版 | 独立 | 独立 |

## 适合选用 cppev 的场景

- 工控网关、边缘节点等 **嵌入式 Linux** 设备
- 工具链限制在 **GCC 4.8+ / C++11**
- 需要 **EvApp + TCP/HTTP/串口** 一体化，不想引入 Boost
- 需要 **异步 HTTP 客户端 + JSON/SSE** 调用云端 API（如配合
  [embedagent](https://github.com/YOUR_ORG/embedagent)）
- 偏好 **无异常**、显式错误回调

## 建议选用其他方案的场景

| 需求 | 可考虑 |
|------|--------|
| Windows/macOS 桌面或服务端 | muduo（Linux）、Boost.Asio、libevent |
| 完整 HTTP/2、WebSocket、反向代理 | nginx、proxygen 等 |
| 生态与资料最多 | Boost.Asio |
| 最小 C  footprint、不用 C++ | libevent、libuv |
| 高层 LLM Agent 框架 | embedagent（基于 cppev）或 Python/TS SDK |

## 设计渊源：muduo

cppev 的 Reactor 结构（EvEventLoop、EvChannel、Buffer、TcpConnection、
one-loop-per-thread）借鉴了
[muduo](https://github.com/chenshuo/muduo) 的成熟模式。**未包含 muduo 源码。**

相对 muduo，cppev 的差异：

- **分层静态库**（`event` / `framework` / `extensions`），便于裁剪固件体积
- 可选 **curl / MQTT / LLM JSON** 扩展，面向 IoT + 云端
- **EvApp** 生命周期、串口、面向嵌入式的 TLS 选项（RTC 不准时的
  `skipTimeCheck`）
- 更完整的 **交叉编译与 Makefile 集成** 文档

## 与 libevent 对比

libevent 成熟、C 优先、发行版包广泛。cppev 提供与 embedagent 等应用一致的
**C++11 对象模型**（RAII Channel、`std::function` 回调）。若需 Windows/macOS
单依赖跨平台，libevent 更合适。

## 与 Boost.Asio 对比

Asio 功能丰富。cppev 坚持 **仅 C++11**、**静态链接友好**，适合无 Boost 的
ARM 固件构建。

## 本仓库相关项目

| 项目 | 角色 |
|------|------|
| [embedagent](https://github.com/YOUR_ORG/embedagent) | 基于 cppev 的 LLM Agent 层 |
| [agent.cpp](https://github.com/mozilla-ai/agent.cpp) | 本地 llama.cpp Agent（不同定位） |

## 反馈

若你在选型中对比了其他库，欢迎提 Issue 补充本表。
