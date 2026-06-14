[English](README.md)

# cppev

![CI](https://github.com/yjm6371/cppev/actions/workflows/ci.yml/badge.svg)
[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)

**cppev** 是一个面向**嵌入式 Linux** 的 **C++11** 事件驱动网络库，采用
Reactor 模式（one loop per thread，基于 epoll），依赖极少。

## 特性

- **三层架构：** `event`（事件循环/Channel/Buffer/定时器）→ `framework`
  （TCP/UDP/HTTP/串口/DNS/EvApp）→ 可选 `extensions`（HTTP 客户端、JSON/SSE、TLS、MQTT）
- **严格 C++11** — 支持 GCC 4.8+ 交叉编译工具链
- **无异常** — 错误通过返回值和回调传递
- **PIMPL + weak_ptr tie** — 回调期间防止 use-after-free
- **CMake preset** — 主机 Debug/Release 及 ARM/AArch64 交叉编译
- **`find_package(cppev)`** — 支持安装后供下游项目引用

## 平台支持

| 平台 | 状态 |
|------|------|
| Linux（epoll） | 支持 |
| Windows / macOS | 未实现（CMake 宏存在但无后端） |

## 快速开始

需要 CMake 3.21+（preset）和 C++11 编译器。

```bash
cmake --preset host-debug
cmake --build --preset host-debug
ctest --test-dir build/host-debug --output-on-failure
```

手动配置（CMake 3.14+）：

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j$(nproc)
```

**依赖**（按需）：

| 包 | 用途 |
|----|------|
| libcurl | HTTP 客户端扩展 |
| OpenSSL | TLS 扩展 |
| libmosquitto | MQTT 扩展（可选，未找到时自动跳过） |
| GTest | 单元测试 |

## 最小示例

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

## 头文件

| 场景 | 包含 |
|------|------|
| 仅事件循环 | `#include <cppev_event.h>` |
| 应用框架 | `#include <cppev_framework.h>` |
| HTTP 客户端 | `#include <cppev_curl.h>` |
| JSON / LLM 工具 | `#include <cppev_json.h>` |
| TLS | `#include <cppev_tls.h>` |
| MQTT | `#include <cppev_mqtt.h>` |

## 文档

| 文档 | 说明 |
|------|------|
| [使用说明（中文）](docs/usage.cn.md) | 构建、EvApp、TCP/HTTP/TLS/MQTT 示例 |
| [Usage (EN)](docs/usage.en.md) | English usage guide |
| [设计说明书（中文）](docs/design.cn.md) | 架构与设计决策 |
| [Design (EN)](docs/design.en.md) | English design document |
| [交叉编译](docs/cross-compilation.md) | ARM32 / AArch64 工具链 |
| [外部 Makefile 集成](docs/external-makefile-build.md) | 非 CMake 项目接入 |
| [库对比（中/英）](docs/comparison.cn.md) | 与 muduo、libevent、Boost.Asio 对比 |
| [贡献指南](CONTRIBUTING.md) | 构建、测试、PR 规范 |
| [安全策略](SECURITY.md) | 漏洞报告、TLS 说明 |
| [路线图](ROADMAP.md) | 计划功能与非目标 |

## 下游项目

- [embedagent](https://github.com/yjm6371/embedagent) — 基于 cppev 的嵌入式
  Linux LLM Agent 库

## 许可证

MIT — 见 [LICENSE](LICENSE)。第三方组件见
[THIRD_PARTY_NOTICES](THIRD_PARTY_NOTICES)。
