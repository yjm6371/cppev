// http_server.h — lightweight HTTP REST API example built on EvHttpServer
//
// Demonstrates:
//   - GET  /             → HTML home page
//   - GET  /api/status   → JSON status (uptime, request count)
//   - POST /api/echo     → echoes request body with Content-Type mirroring
//   - GET  /api/config   → returns current config as JSON
//   - PUT  /api/config   → updates config value (key=value in body)
//   - GET  /health       → plain-text health check (good for monitoring)
//
// Usage:
//   ./http_server [--port=8080]
//
// Test with curl:
//   curl -s http://localhost:8080/
//   curl -s http://localhost:8080/api/status
//   curl -s -X POST http://localhost:8080/api/echo -d "hello world"
//   curl -s http://localhost:8080/health
#pragma once

#include <ev_app.h>
#include <ev_config.h>
#include <ev_http_server.h>

#include <map>
#include <memory>
#include <string>

namespace cppev {
namespace example {

// ---------------------------------------------------------------------------
// HttpServerConfig
// ---------------------------------------------------------------------------

class HttpServerConfig : public framework::EvConfig {
public:
    uint16_t port() const { return port_; }

protected:
    void printUsage() const override {
        framework::EvConfig::printUsage();
        std::puts("  --port=N         listen port (default: 8080)");
    }

    bool parseOption(const std::string& key,
                     const std::string& value) override {
        if (key == "port") {
            port_ = static_cast<uint16_t>(std::stoi(value));
            return true;
        }
        return framework::EvConfig::parseOption(key, value);
    }

private:
    uint16_t port_ {8080};
};

// ---------------------------------------------------------------------------
// HttpServerApp
// ---------------------------------------------------------------------------

class HttpServerApp : public framework::EvApp {
public:
    explicit HttpServerApp(const HttpServerConfig& cfg);
    ~HttpServerApp();

    HttpServerApp(const HttpServerApp&)            = delete;
    HttpServerApp& operator=(const HttpServerApp&) = delete;

protected:
    void onStart() override;
    void onStop()  override;

private:
    void handleRoot(const framework::EvHttpRequest& req,
                    framework::EvHttpResponse& resp);
    void handleStatus(const framework::EvHttpRequest& req,
                      framework::EvHttpResponse& resp);
    void handleEcho(const framework::EvHttpRequest& req,
                    framework::EvHttpResponse& resp);
    void handleGetConfig(const framework::EvHttpRequest& req,
                         framework::EvHttpResponse& resp);
    void handlePutConfig(const framework::EvHttpRequest& req,
                         framework::EvHttpResponse& resp);
    void handleHealth(const framework::EvHttpRequest& req,
                      framework::EvHttpResponse& resp);

    HttpServerConfig                          cfg_;
    std::unique_ptr<framework::EvHttpServer>  server_;
    uint64_t                                  requestCount_ {0};
    EvTimestamp                               startTime_;
    std::map<std::string, std::string>        configStore_;
};

}  // namespace example
}  // namespace cppev
