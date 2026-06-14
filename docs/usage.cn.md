# cppev 使用说明书

## 1. 快速开始

### 1.1 构建

```bash
# 推荐：使用 preset（需 CMake 3.21+）
cmake --preset host-debug    # Debug + ASan + 测试
cmake --build --preset host-debug

# 或手动指定
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j4
```

依赖（按需）：`libcurl-dev`、`libssl-dev`、`libmosquitto-dev`、`libgtest-dev`

### 1.2 头文件组织

| 场景 | 包含方式 |
|------|----------|
| 只用事件循环 | `#include <cppev_event.h>` |
| 应用框架（TCP/HTTP/串口） | `#include <cppev_framework.h>` |
| HTTP 客户端 | `#include <cppev_curl.h>` |
| JSON / LLM 工具 | `#include <cppev_json.h>` |
| TLS | `#include <cppev_tls.h>` |
| MQTT | `#include <cppev_mqtt.h>` |

---

## 2. 应用骨架：EvApp

所有应用都从 `EvApp` 派生，重写 `onStart()`/`onStop()`。

```cpp
#include <ev_app.h>
#include <ev_config.h>

class MyConfig : public cppev::framework::EvConfig {
protected:
    bool parseOption(const std::string& key,
                     const std::string& value) override {
        if (key == "port") { port_ = std::stoi(value); return true; }
        return EvConfig::parseOption(key, value);
    }
public:
    int port_ {9000};
};

class MyApp : public cppev::framework::EvApp {
public:
    explicit MyApp(const MyConfig& cfg) : EvApp(cfg), cfg_(cfg) {}
protected:
    void onStart() override {
        LOGI("MyApp: started on port %d", cfg_.port_);
        // 在这里创建 acceptor、connector、timer 等
    }
    void onStop() override {
        LOGI("MyApp: stopped");
    }
    void handleSignal(int signum) override {
        if (signum == SIGUSR1) { printStats(); }
        else                   { EvApp::handleSignal(signum); }
    }
private:
    MyConfig cfg_;
};

int main(int argc, char* argv[]) {
    MyConfig cfg;
    cfg.parse(argc, argv);   // 解析 --port=N 等
    MyApp app(cfg);
    app.run();               // 阻塞直到 SIGINT/SIGTERM
    return 0;
}
```

---

## 3. TCP 服务器

### 3.1 最小示例

```cpp
#include <ev_app.h>
#include <ev_tcp_acceptor.h>
#include <ev_tcp_connection.h>
#include <ev_sock_addr.h>

using namespace cppev::framework;

class EchoApp : public EvApp {
protected:
    void onStart() override {
        acc_.reset(new EvTcpAcceptor(
            loop(), EvSockAddr::ipv4("0.0.0.0", 9000)));
        acc_->setNewConnectionCallback(
            [this](int fd, const EvSockAddr& peer) {
                onNewConn(fd, peer);
            });
        acc_->listen();
        LOGI("EchoApp: listening on :9000");
    }
    void onStop() override { acc_.reset(); }

private:
    using ConnPtr = std::shared_ptr<EvTcpConnection>;

    void onNewConn(int fd, const EvSockAddr& /*peer*/) {
        auto conn = std::shared_ptr<EvTcpConnection>(
            new EvTcpConnection(loop(), fd));
        conn->setMessageCallback(
            [](ConnPtr c, EvBuffer& buf, EvTimestamp) {
                c->send(buf.peek(), buf.readableBytes());
                buf.retrieveAll();
            });
        conn->setCloseCallback(
            [this](ConnPtr c) { conns_.erase(c->name()); });
        conn->start();
        conns_[conn->name()] = conn;
    }

    std::unique_ptr<EvTcpAcceptor>          acc_;
    std::map<std::string, ConnPtr>          conns_;
};
```

### 3.2 多线程服务器

```cpp
void onStart() override {
    setThreadNum(4);  // 4 个 I/O 工作线程，在 run() 之前已初始化
    acc_.reset(new EvTcpAcceptor(
        loop(), EvSockAddr::ipv4("0.0.0.0", 9000)));
    acc_->setNewConnectionCallback([this](int fd, const EvSockAddr& peer) {
        // 将连接分配到下一个工作 loop（轮询）
        EvEventLoop* workerLoop = nextLoop();
        auto conn = std::shared_ptr<EvTcpConnection>(
            new EvTcpConnection(workerLoop, fd));
        // ... 设置回调 ...
        workerLoop->runInLoop([conn]() { conn->start(); });
    });
    acc_->listen();
}
```

---

## 4. TCP 客户端

```cpp
#include <ev_tcp_connector.h>

EvTcpConnector conn(loop(), EvSockAddr::fromHostOrIp("api.example.com", 443));

// 可选：指数退避重连策略
EvReconnectPolicy policy;
policy.initialDelaySec = 1.0;
policy.maxDelaySec     = 30.0;
policy.exponential     = true;
policy.maxRetries      = -1;   // 无限重试
conn.setReconnectPolicy(policy);

conn.setConnectedCallback([&](int fd) {
    auto tcp = std::shared_ptr<EvTcpConnection>(
        new EvTcpConnection(loop(), fd));
    tcp->setMessageCallback(...);
    tcp->setCloseCallback([&](auto) { conn.reconnect(); });
    tcp->start();
});
conn.setFailedCallback([](){ LOGE("connect failed"); });
conn.connect();
```

---

## 5. HTTP 服务器

```cpp
#include <ev_http_server.h>

EvHttpServer srv(loop(), EvSockAddr::ipv4("0.0.0.0", 8080));

srv.get("/api/status", [](const EvHttpRequest& req, EvHttpResponse& resp) {
    resp.json("{\"ok\":true,\"uptime\":3600}");
});

srv.post("/api/echo", [](const EvHttpRequest& req, EvHttpResponse& resp) {
    resp.body(req.body(), "text/plain");
});

srv.get("/api/*", [](const EvHttpRequest& req, EvHttpResponse& resp) {
    // 通配前缀路由
    resp.status(404).json("{\"error\":\"not found\"}");
});

srv.start();
```

---

## 6. HTTP 客户端

### 6.1 普通 GET/POST

```cpp
#include <cppev_curl.h>

// client 构造时需要 EvEventLoop*
EvHttpClient client(loop());

client.get("https://api.example.com/v1/data",
    [](const std::string& url, int code,
       const std::string& body, const std::string& err) {
        if (!err.empty()) { LOGE("GET failed: %s", err.c_str()); return; }
        LOGI("HTTP %d: %s", code, body.c_str());
    });
```

### 6.2 流式 SSE（LLM 对话）

```cpp
#include <cppev_curl.h>
#include <cppev_json.h>

EvHttpClient client(loop());
EvSseParser  parser;

parser.setDataCallback([](const std::string& payload) {
    EvLlmStreamDelta delta;
    if (parseStreamDelta(payload, &delta)) {
        std::fputs(delta.content.c_str(), stdout);
        std::fflush(stdout);
    }
});
parser.setDoneCallback([]() { std::puts("\n[stream done]"); });

EvHttpRequest req;
req.method = "POST";
req.url    = "https://api.openai.com/v1/chat/completions";
req.headers["Authorization"] = "Bearer " + apiKey;
req.headers["Content-Type"]  = "application/json";
req.body   = buildChatRequestJsonStr(...);

client.requestStream(req,
    [&parser](const char* data, size_t size) {
        return parser.feed(data, size);   // false 中止传输
    },
    [](const std::string&, int code, const std::string&,
       const std::string& err) {
        if (!err.empty()) LOGE("stream error: %s", err.c_str());
    });
```

### 6.3 全功能请求（超时 + 重试）

```cpp
EvHttpRequest req;
req.method              = "POST";
req.url                 = "https://api.example.com/upload";
req.connectTimeoutSec   = 5;
req.totalTimeoutSec     = 30;
req.retry.maxRetries    = 3;
req.retry.retryOn5xx    = true;
req.retry.initialDelaySec = 1.0;

client.request(req, doneCb);
```

---

## 7. 定时器

```cpp
// 延时执行一次
EvTimerId id = app.runAfter(3.0, []() { LOGI("3 seconds later"); });

// 周期执行
EvTimerId statId = app.runEvery(1.0, [this]() { printStats(); });

// 取消
app.cancelTimer(statId);

// 在 EvEventLoop 上直接调用（不依赖 EvApp）
loop->runAt(EvTimestamp::fromNowSeconds(10.0), cb);
```

---

## 8. 日志

```cpp
// 使用宏（推荐，支持 printf 格式）
LOGI("server started on port %d", port);
LOGW("connection limit reached: %zu", conns_.size());
LOGE("accept failed: %s", strerror(errno));
LOGD("raw frame: %s", hexDump(data).c_str());  // debug 级别

// 切换日志后端（启动时调用一次，在工作线程启动前）
EvLogger::instance().useStderr();
EvLogger::instance().useFile("/var/log/myapp.log", 10*1024*1024, 5);
EvLogger::instance().useSyslog("myapp");
EvLogger::instance().useUdp("192.168.1.100", 5140);

// 或通过命令行参数自动配置
// ./myapp --log-sink=file --log-file=/var/log/myapp.log
// ./myapp --log-sink=stderr --log-level=debug
```

---

## 9. UDP

```cpp
#include <ev_udp_socket.h>

// 服务器（绑定端口接收）
EvUdpSocket server(loop(), EvSockAddr::ipv4("0.0.0.0", 9001, SOCK_DGRAM));
server.setRecvCallback([&server](const char* data, size_t len,
                                  const EvSockAddr& peer) {
    server.sendTo(data, len, peer);  // echo back
});
server.start();

// 客户端（仅发送）
EvUdpSocket client(loop(), EvSockAddr::ephemeral(AF_INET, SOCK_DGRAM));
client.sendTo("hello", 5, EvSockAddr::ipv4("127.0.0.1", 9001, SOCK_DGRAM));
```

---

## 10. 串口（Serial Port）

```cpp
#include <ev_serial_port.h>

EvSerialConfig cfg;
cfg.baudRate = 115200;
cfg.dataBits = 8;
cfg.parity   = 'N';
cfg.stopBits = 1;
// cfg.rs485Mode = true;  // RS-485 半双工

auto port = EvSerialPort::open(loop(), "/dev/ttyUSB0", cfg);
if (!port) { LOGE("failed to open serial port"); return; }

port->setMessageCallback([](EvSerialPort::SerialPtr p,
                             EvBuffer& buf, EvTimestamp) {
    // 处理接收到的数据
    std::string data = buf.retrieveAllAsString();
    LOGI("recv %zu bytes: %s", data.size(), data.c_str());
    p->send("ACK\n");
});
port->setCloseCallback([](EvSerialPort::SerialPtr) {
    LOGW("serial port closed");
});
port->start();

// 从任意线程发送
port->send("hello\n");
```

---

## 11. TLS

```cpp
#include <cppev_tls.h>

// TLS 服务器
EvTlsContext ctx = EvTlsContext::server("server.crt", "server.key");
EvTlsAcceptor acc(loop(), EvSockAddr::ipv4("0.0.0.0", 8443), ctx);
acc.setNewConnectionCallback([](std::shared_ptr<EvTlsConnection> conn) {
    conn->setMessageCallback(...);
    conn->start();
});
acc.listen();

// TLS 客户端（嵌入式设备，RTC 不可靠）
EvTlsContext cli = EvTlsContext::client(
    true, "/etc/ssl/certs", "", "", /*skipTimeCheck=*/true);
EvTlsConnector connector(loop(), EvSockAddr::host("api.example.com", 443), cli);
connector.setConnectedCallback([](std::shared_ptr<EvTlsConnection> conn) {
    conn->send("GET / HTTP/1.1\r\nHost: api.example.com\r\n\r\n");
    conn->start();
});
connector.connect();
```

---

## 12. MQTT

```cpp
#include <cppev_mqtt.h>

EvMqttConfig cfg;
cfg.host      = "broker.example.com";
cfg.port      = 1883;
cfg.username  = "user";
cfg.password  = "pass";
cfg.keepalive = 60;
cfg.autoReconnect = true;

EvMqttClient mqtt(loop(), "my-client-id", cfg);

mqtt.setConnectCallback([&mqtt](bool /*sessionPresent*/) {
    mqtt.subscribe("sensors/#", 1);
    mqtt.publish("device/status", "online", 1, true);
});
mqtt.setMessageCallback([](const std::string& topic,
                            const std::string& payload,
                            int qos, bool retain) {
    LOGI("MQTT [%s] %s (qos=%d)", topic.c_str(), payload.c_str(), qos);
});
mqtt.setDisconnectCallback([](int rc) {
    LOGW("MQTT disconnected: %d", rc);
});
mqtt.connect();

// 从任意线程发布
mqtt.publish("device/data", "{\"temp\":42}", 0);
```

---

## 13. JSON 工具

```cpp
#include <cppev_json.h>

// 解析 JSON
cppev::ext::EvJsonDocument doc;
if (EvJsonDocument::parse(body, &doc)) {
    std::string name;
    int         count = 0;
    doc.getString("name", &name);
    doc.getInt("count", &count);
}

// 构建 JSON
cppev::ext::EvJsonBuilder builder;
builder.beginObject();
builder.addString("model", "deepseek-v3");
builder.addBool("stream", true);
builder.beginArray("messages");
builder.beginObject();
builder.addString("role", "user");
builder.addString("content", "Hello");
builder.endObject();
builder.endArray();
builder.endObject();
std::string json;
builder.finish(&json);
```

---

## 14. 异步后台任务

```cpp
// 无返回值
app.runAsync(
    []() { doBlockingDiskIO(); },    // 在后台线程执行
    [this]() { updateUiAfterIO(); } // 结果回到 loop 线程
);

// 带返回值（模板版本）
app.runAsync<std::string>(
    []() { return readFileBlocking("/etc/config"); },
    [this](const std::string& content) { applyConfig(content); }
);
```

---

## 15. 命令行参数速查

所有继承自 `EvConfig` 的应用都自动支持以下参数：

| 参数 | 说明 | 默认值 |
|------|------|--------|
| `--log-level=LEVEL` | `debug`/`info`/`warn`/`error` | `info` |
| `--log-sink=SINK` | `stdout`/`stderr`/`syslog`/`udp`/`file` | `stdout` |
| `--log-file=PATH` | 文件日志路径（`--log-sink=file` 时必填） | — |
| `--log-max-size=N` | 日志轮转大小（字节） | 10 MiB |
| `--log-max-files=N` | 保留备份文件数 | 5 |
| `--log-udp-host=H` | UDP 日志目标地址 | 127.0.0.1 |
| `--log-udp-port=P` | UDP 日志目标端口 | 5140 |
| `--app-name=NAME` | 应用名称 | argv[0] |
| `--config=PATH` | 加载 key=value 配置文件 | — |
| `--daemon` | 作为后台守护进程运行 | false |
| `--pid-file=PATH` | 守护进程 PID 文件 | — |
| `--reuse-port` | 启用 SO_REUSEPORT | false |
| `--lock-file=PATH` | 单实例锁文件 | — |
| `--help` | 打印用法并退出 | — |

---

## 16. 线程安全速查

| 类/方法 | 线程限制 |
|---------|----------|
| `EvEventLoop::loop()` | 必须在构造 loop 的线程调用 |
| `EvEventLoop::runInLoop()` | **线程安全** |
| `EvEventLoop::queueInLoop()` | **线程安全** |
| `EvEventLoop::quit()` | **线程安全** |
| `EvEventLoop::runAfter/runEvery` | **线程安全** |
| `EvChannel::enableReading()` 等 | loop 线程 only |
| `EvTcpConnection::send()` | **线程安全** |
| `EvTcpConnection::shutdown()` | loop 线程 only |
| `EvHttpClient::get/post/request` | **线程安全** |
| `EvMqttClient::publish/subscribe` | **线程安全** |
| `EvTcpConnector::reconnect()` | **线程安全** |
| `LOGD/LOGI/LOGW/LOGE` | **线程安全** |
