#include "http_server.h"

#include <ev_logger.h>
#include <ev_sock_addr.h>
#include <ev_timestamp.h>

#include <cstdio>
#include <cstring>

namespace cppev {
namespace example {

// ---------------------------------------------------------------------------
// construction / destruction
// ---------------------------------------------------------------------------

HttpServerApp::HttpServerApp(const HttpServerConfig& cfg)
    : framework::EvApp(cfg)
    , cfg_(cfg)
    , startTime_(EvTimestamp::now())
{
    // Seed config store with some defaults.
    configStore_["device_name"] = "cppev-device";
    configStore_["log_level"]   = "info";
}

HttpServerApp::~HttpServerApp() {}

// ---------------------------------------------------------------------------
// lifecycle
// ---------------------------------------------------------------------------

void HttpServerApp::onStart() {
    framework::EvSockAddr addr =
        framework::EvSockAddr::ipv4("0.0.0.0", cfg_.port());

    server_.reset(new framework::EvHttpServer(loop(), addr));

    server_->get("/",           [this](const framework::EvHttpRequest& req, framework::EvHttpResponse& resp) { handleRoot(req, resp); });
    server_->get("/api/status", [this](const framework::EvHttpRequest& req, framework::EvHttpResponse& resp) { handleStatus(req, resp); });
    server_->post("/api/echo",  [this](const framework::EvHttpRequest& req, framework::EvHttpResponse& resp) { handleEcho(req, resp); });
    server_->get("/api/config", [this](const framework::EvHttpRequest& req, framework::EvHttpResponse& resp) { handleGetConfig(req, resp); });
    server_->put("/api/config", [this](const framework::EvHttpRequest& req, framework::EvHttpResponse& resp) { handlePutConfig(req, resp); });
    server_->get("/health",     [this](const framework::EvHttpRequest& req, framework::EvHttpResponse& resp) { handleHealth(req, resp); });

    server_->start();

    LOGI("HttpServerApp: listening on port %u", cfg_.port());
    LOGI("HttpServerApp: routes registered:");
    LOGI("  GET  /");
    LOGI("  GET  /api/status");
    LOGI("  POST /api/echo");
    LOGI("  GET  /api/config");
    LOGI("  PUT  /api/config");
    LOGI("  GET  /health");
}

void HttpServerApp::onStop() {
    server_.reset();
    LOGI("HttpServerApp: stopped  requests_served=%llu",
         static_cast<unsigned long long>(requestCount_));
}

// ---------------------------------------------------------------------------
// route handlers
// ---------------------------------------------------------------------------

void HttpServerApp::handleRoot(const framework::EvHttpRequest& /*req*/,
                                framework::EvHttpResponse& resp) {
    ++requestCount_;
    resp.html(
        "<!DOCTYPE html>\n"
        "<html><head><title>cppev device</title></head>\n"
        "<body>\n"
        "<h1>cppev HTTP Server</h1>\n"
        "<p>Lightweight embedded HTTP server built on the cppev framework.</p>\n"
        "<ul>\n"
        "  <li><a href='/api/status'>/api/status</a> — JSON status</li>\n"
        "  <li><a href='/api/config'>/api/config</a> — device configuration</li>\n"
        "  <li><a href='/health'>/health</a> — health check</li>\n"
        "</ul>\n"
        "</body></html>\n");
}

void HttpServerApp::handleStatus(const framework::EvHttpRequest& /*req*/,
                                  framework::EvHttpResponse& resp) {
    ++requestCount_;

    double uptimeSec = EvTimestamp::now() - startTime_;

    char buf[256];
    ::snprintf(buf, sizeof(buf),
               "{\"uptime_sec\":%.1f,\"requests\":%llu,\"ok\":true}",
               uptimeSec,
               static_cast<unsigned long long>(requestCount_));

    resp.json(buf);
}

void HttpServerApp::handleEcho(const framework::EvHttpRequest& req,
                                framework::EvHttpResponse& resp) {
    ++requestCount_;

    std::string ct = req.header("content-type");
    if (ct.empty()) {
        ct = "application/octet-stream";
    }
    resp.body(req.body(), ct);
}

void HttpServerApp::handleGetConfig(const framework::EvHttpRequest& req,
                                     framework::EvHttpResponse& resp) {
    ++requestCount_;

    // Optional ?key=name filter.
    std::string key = req.queryParam("key");

    std::string json = "{";
    bool first = true;
    for (const auto& kv : configStore_) {
        if (!key.empty() && kv.first != key) {
            continue;
        }
        if (!first) {
            json += ",";
        }
        json += "\"" + kv.first + "\":\"" + kv.second + "\"";
        first = false;
    }
    json += "}";

    if (!key.empty() && first) {
        resp.status(404).json("{\"error\":\"key not found\"}");
        return;
    }

    resp.json(json);
}

void HttpServerApp::handlePutConfig(const framework::EvHttpRequest& req,
                                     framework::EvHttpResponse& resp) {
    ++requestCount_;

    // Expect body: "key=value" (simple form encoding).
    const std::string& body = req.body();
    size_t eq = body.find('=');
    if (eq == std::string::npos || eq == 0) {
        resp.status(400).json("{\"error\":\"body must be key=value\"}");
        return;
    }

    std::string key   = body.substr(0, eq);
    std::string value = body.substr(eq + 1);
    configStore_[key] = value;

    LOGI("HttpServerApp: config updated: %s = %s", key.c_str(), value.c_str());

    char buf[256];
    ::snprintf(buf, sizeof(buf),
               "{\"key\":\"%s\",\"value\":\"%s\",\"ok\":true}",
               key.c_str(), value.c_str());
    resp.status(200).json(buf);
}

void HttpServerApp::handleHealth(const framework::EvHttpRequest& /*req*/,
                                  framework::EvHttpResponse& resp) {
    ++requestCount_;
    resp.body("OK\n", "text/plain");
}

}  // namespace example
}  // namespace cppev

int main(int argc, char* argv[]) {
    cppev::example::HttpServerConfig cfg;
    cfg.parse(argc, argv);

    cppev::example::HttpServerApp app(cfg);
    app.run();
    return 0;
}
