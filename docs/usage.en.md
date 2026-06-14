# cppev Usage Guide

## 1. Getting Started

### 1.1 Build

```bash
# Recommended: use presets (requires CMake 3.21+)
cmake --preset host-debug    # Debug + ASan + tests
cmake --build --preset host-debug

# Or specify manually
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j4
```

Dependencies (as needed): `libcurl-dev`, `libssl-dev`, `libmosquitto-dev`, `libgtest-dev`

### 1.2 Header Organisation

| Use case | Include |
|----------|---------|
| Event loop only | `#include <cppev_event.h>` |
| Application framework (TCP/HTTP/serial) | `#include <cppev_framework.h>` |
| HTTP client | `#include <cppev_curl.h>` |
| JSON / LLM utilities | `#include <cppev_json.h>` |
| TLS | `#include <cppev_tls.h>` |
| MQTT | `#include <cppev_mqtt.h>` |

---

## 2. Application Skeleton: EvApp

All applications derive from `EvApp` and override `onStart()`/`onStop()`.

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
        // create acceptors, connectors, timers, etc. here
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
    cfg.parse(argc, argv);   // parses --port=N etc.
    MyApp app(cfg);
    app.run();               // blocks until SIGINT/SIGTERM
    return 0;
}
```

---

## 3. TCP Server

### 3.1 Minimal Example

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

### 3.2 Multi-threaded Server

```cpp
void onStart() override {
    setThreadNum(4);  // 4 I/O worker threads; initialised before run()
    acc_.reset(new EvTcpAcceptor(
        loop(), EvSockAddr::ipv4("0.0.0.0", 9000)));
    acc_->setNewConnectionCallback([this](int fd, const EvSockAddr& peer) {
        // distribute the connection to the next worker loop (round-robin)
        EvEventLoop* workerLoop = nextLoop();
        auto conn = std::shared_ptr<EvTcpConnection>(
            new EvTcpConnection(workerLoop, fd));
        // ... set callbacks ...
        workerLoop->runInLoop([conn]() { conn->start(); });
    });
    acc_->listen();
}
```

---

## 4. TCP Client

```cpp
#include <ev_tcp_connector.h>

EvTcpConnector conn(loop(), EvSockAddr::fromHostOrIp("api.example.com", 443));

// optional: exponential back-off reconnect policy
EvReconnectPolicy policy;
policy.initialDelaySec = 1.0;
policy.maxDelaySec     = 30.0;
policy.exponential     = true;
policy.maxRetries      = -1;   // retry indefinitely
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

## 5. HTTP Server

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
    // prefix wildcard route
    resp.status(404).json("{\"error\":\"not found\"}");
});

srv.start();
```

---

## 6. HTTP Client

### 6.1 Simple GET / POST

```cpp
#include <cppev_curl.h>

// client requires an EvEventLoop* at construction
EvHttpClient client(loop());

client.get("https://api.example.com/v1/data",
    [](const std::string& url, int code,
       const std::string& body, const std::string& err) {
        if (!err.empty()) { LOGE("GET failed: %s", err.c_str()); return; }
        LOGI("HTTP %d: %s", code, body.c_str());
    });
```

### 6.2 Streaming SSE (LLM Chat)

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
        return parser.feed(data, size);   // return false to abort transfer
    },
    [](const std::string&, int code, const std::string&,
       const std::string& err) {
        if (!err.empty()) LOGE("stream error: %s", err.c_str());
    });
```

### 6.3 Full-Featured Request (Timeout + Retry)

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

## 7. Timers

```cpp
// fire once after a delay
EvTimerId id = app.runAfter(3.0, []() { LOGI("3 seconds later"); });

// fire repeatedly
EvTimerId statId = app.runEvery(1.0, [this]() { printStats(); });

// cancel
app.cancelTimer(statId);

// use directly on EvEventLoop (without EvApp)
loop->runAt(EvTimestamp::fromNowSeconds(10.0), cb);
```

---

## 8. Logging

```cpp
// use macros (recommended, printf-style)
LOGI("server started on port %d", port);
LOGW("connection limit reached: %zu", conns_.size());
LOGE("accept failed: %s", strerror(errno));
LOGD("raw frame: %s", hexDump(data).c_str());  // debug level

// switch backend (call once at startup, before worker threads are spawned)
EvLogger::instance().useStderr();
EvLogger::instance().useFile("/var/log/myapp.log", 10*1024*1024, 5);
EvLogger::instance().useSyslog("myapp");
EvLogger::instance().useUdp("192.168.1.100", 5140);

// or configure via CLI flags automatically
// ./myapp --log-sink=file --log-file=/var/log/myapp.log
// ./myapp --log-sink=stderr --log-level=debug
```

---

## 9. UDP

```cpp
#include <ev_udp_socket.h>

// server mode (bind and receive)
EvUdpSocket server(loop(), EvSockAddr::ipv4("0.0.0.0", 9001, SOCK_DGRAM));
server.setRecvCallback([&server](const char* data, size_t len,
                                  const EvSockAddr& peer) {
    server.sendTo(data, len, peer);  // echo back
});
server.start();

// client mode (send only)
EvUdpSocket client(loop(), EvSockAddr::ephemeral(AF_INET, SOCK_DGRAM));
client.sendTo("hello", 5, EvSockAddr::ipv4("127.0.0.1", 9001, SOCK_DGRAM));
```

---

## 10. Serial Port

```cpp
#include <ev_serial_port.h>

EvSerialConfig cfg;
cfg.baudRate = 115200;
cfg.dataBits = 8;
cfg.parity   = 'N';
cfg.stopBits = 1;
// cfg.rs485Mode = true;  // RS-485 half-duplex

auto port = EvSerialPort::open(loop(), "/dev/ttyUSB0", cfg);
if (!port) { LOGE("failed to open serial port"); return; }

port->setMessageCallback([](EvSerialPort::SerialPtr p,
                             EvBuffer& buf, EvTimestamp) {
    std::string data = buf.retrieveAllAsString();
    LOGI("recv %zu bytes: %s", data.size(), data.c_str());
    p->send("ACK\n");
});
port->setCloseCallback([](EvSerialPort::SerialPtr) {
    LOGW("serial port closed");
});
port->start();

// send from any thread
port->send("hello\n");
```

---

## 11. TLS

```cpp
#include <cppev_tls.h>

// TLS server
EvTlsContext ctx = EvTlsContext::server("server.crt", "server.key");
EvTlsAcceptor acc(loop(), EvSockAddr::ipv4("0.0.0.0", 8443), ctx);
acc.setNewConnectionCallback([](std::shared_ptr<EvTlsConnection> conn) {
    conn->setMessageCallback(...);
    conn->start();
});
acc.listen();

// TLS client (embedded device with unreliable RTC)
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

// publish from any thread
mqtt.publish("device/data", "{\"temp\":42}", 0);
```

---

## 13. JSON Utilities

```cpp
#include <cppev_json.h>

// parse JSON
cppev::ext::EvJsonDocument doc;
if (EvJsonDocument::parse(body, &doc)) {
    std::string name;
    int         count = 0;
    doc.getString("name", &name);
    doc.getInt("count", &count);
}

// build JSON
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

## 14. Async Background Tasks

```cpp
// no return value
app.runAsync(
    []() { doBlockingDiskIO(); },     // runs in a background thread
    [this]() { updateUiAfterIO(); }  // result delivered on the loop thread
);

// with return value (template overload)
app.runAsync<std::string>(
    []() { return readFileBlocking("/etc/config"); },
    [this](const std::string& content) { applyConfig(content); }
);
```

---

## 15. CLI Flags Quick Reference

All applications that derive from `EvConfig` automatically support:

| Flag | Description | Default |
|------|-------------|---------|
| `--log-level=LEVEL` | `debug`/`info`/`warn`/`error` | `info` |
| `--log-sink=SINK` | `stdout`/`stderr`/`syslog`/`udp`/`file` | `stdout` |
| `--log-file=PATH` | Log file path (required when `--log-sink=file`) | — |
| `--log-max-size=N` | Rotate log file at this size in bytes | 10 MiB |
| `--log-max-files=N` | Number of backup files to keep | 5 |
| `--log-udp-host=H` | UDP log destination host | 127.0.0.1 |
| `--log-udp-port=P` | UDP log destination port | 5140 |
| `--app-name=NAME` | Application name | argv[0] |
| `--config=PATH` | Load a `key=value` config file | — |
| `--daemon` | Run as a background daemon | false |
| `--pid-file=PATH` | Daemon PID file path | — |
| `--reuse-port` | Enable `SO_REUSEPORT` | false |
| `--lock-file=PATH` | Single-instance flock guard file | — |
| `--help` | Print usage and exit | — |

---

## 16. Thread Safety Quick Reference

| Class / Method | Thread constraint |
|----------------|-------------------|
| `EvEventLoop::loop()` | Must be called on the thread that constructed the loop |
| `EvEventLoop::runInLoop()` | **Thread-safe** |
| `EvEventLoop::queueInLoop()` | **Thread-safe** |
| `EvEventLoop::quit()` | **Thread-safe** |
| `EvEventLoop::runAfter/runEvery` | **Thread-safe** |
| `EvChannel::enableReading()` etc. | Loop thread only |
| `EvTcpConnection::send()` | **Thread-safe** |
| `EvTcpConnection::shutdown()` | Loop thread only |
| `EvHttpClient::get/post/request` | **Thread-safe** |
| `EvMqttClient::publish/subscribe` | **Thread-safe** |
| `EvTcpConnector::reconnect()` | **Thread-safe** |
| `LOGD/LOGI/LOGW/LOGE` | **Thread-safe** |
