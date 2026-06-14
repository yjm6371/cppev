// ev_http_server.h — lightweight HTTP/1.1 server built on EvTcpAcceptor
//
// EvHttpServer provides a simple route-based HTTP server intended for
// embedded Linux devices: local web configuration pages, REST APIs, and
// OTA download endpoints.  It has no external dependencies beyond the
// cppev framework itself.
//
// Feature set:
//   - HTTP/1.1 persistent connections (keep-alive by default)
//   - GET / POST / PUT / DELETE / HEAD methods
//   - Content-Length based request body parsing
//   - URL-decoded query parameters  (?key=value&...)
//   - Case-insensitive header lookup
//   - Route matching: exact path or prefix wildcard ("/path/*")
//   - Configurable 404 / default handler
//
// Usage:
//
//   EvHttpServer srv(loop, EvSockAddr::ipv4("0.0.0.0", 8080));
//
//   srv.get("/api/status", [](const EvHttpRequest& req, EvHttpResponse& resp) {
//       resp.json("{\"ok\":true}");
//   });
//
//   srv.post("/api/echo", [](const EvHttpRequest& req, EvHttpResponse& resp) {
//       resp.body(req.body(), "text/plain");
//   });
//
//   srv.start();   // call in loop thread
//
// Call in loop thread only — all methods except none are loop-thread-bound.
#pragma once

#include <ev_sock_addr.h>
#include <ev_tcp_acceptor.h>
#include <ev_tcp_connection.h>

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace cppev {
namespace framework {

// Forward declaration — full definition in ev_http_server.cpp
class EvHttpParser;

// ===========================================================================
// EvHttpRequest
// ===========================================================================

class EvHttpRequest {
public:
    // HTTP method string: "GET", "POST", "PUT", "DELETE", "HEAD", …
    const std::string& method() const;

    // Request path, without the query string (e.g. "/api/status").
    const std::string& path() const;

    // Raw query string (everything after '?'), or empty if absent.
    const std::string& query() const;

    // Returns the URL-decoded value of a single query parameter, or empty
    // string when the key is not present.
    std::string queryParam(const std::string& key) const;

    // Returns the header value for name (case-insensitive lookup), or empty
    // string when the header is absent.
    std::string header(const std::string& name) const;

    // Returns true when the named header is present.
    bool hasHeader(const std::string& name) const;

    // Request body bytes.  Empty for GET / HEAD / DELETE without a body.
    const std::string& body() const;

    // True when the connection should be kept alive after this request.
    bool keepAlive() const;

private:
    friend class EvHttpParser;

    std::string method_;
    std::string path_;
    std::string query_;
    std::vector<std::pair<std::string, std::string>> headers_;  // lowercase names
    std::string body_;
    bool        keepAlive_ {true};
};

// ===========================================================================
// EvHttpResponse
// ===========================================================================

class EvHttpResponse {
public:
    EvHttpResponse();

    // Sets the response status code (default 200).
    // An empty reason phrase uses the standard phrase for the code.
    EvHttpResponse& status(int code, const std::string& reason = "");

    // Adds (or overwrites) a response header.
    EvHttpResponse& header(const std::string& name, const std::string& value);

    // Sets the response body and Content-Type.
    // Default content type is "text/plain; charset=utf-8".
    EvHttpResponse& body(const std::string& content,
                         const std::string& contentType =
                             "text/plain; charset=utf-8");

    // Convenience wrappers that set Content-Type automatically.
    EvHttpResponse& json(const std::string& content);
    EvHttpResponse& html(const std::string& content);

    // Explicitly produce a response with no body (e.g. 204 No Content).
    // Content-Length: 0 is set and no body bytes are appended.
    EvHttpResponse& noBody();

private:
    // Called by EvHttpServer to serialize the response into a sendable string.
    // keepAlive controls the Connection header value.
    std::string serialize(bool keepAlive) const;

    // Allow EvHttpServer internals to call serialize().
    friend class EvHttpServer;

    int                code_    {200};
    std::string        reason_;
    std::vector<std::pair<std::string, std::string>> headers_;
    std::string        body_;
    bool               hasBody_ {false};
};

// ===========================================================================
// EvHttpServer
// ===========================================================================

using EvHttpHandler =
    std::function<void(const EvHttpRequest&, EvHttpResponse&)>;

class EvHttpServer {
public:
    // Constructs the server listening on addr.  Does NOT start listening yet;
    // call start() after registering all routes.
    EvHttpServer(EvEventLoop* loop, const EvSockAddr& addr);
    ~EvHttpServer();

    EvHttpServer(const EvHttpServer&)            = delete;
    EvHttpServer& operator=(const EvHttpServer&) = delete;

    // ---------------------------------------------------------------------------
    // Route registration — must be called before start()
    // ---------------------------------------------------------------------------

    // Register a handler for the given HTTP method and path.
    // path may be:
    //   "/exact/path"  — exact match only
    //   "/prefix/*"    — matches any path starting with "/prefix/"
    // Routes are checked in registration order; first match wins.
    void addRoute(const std::string& method,
                  const std::string& path,
                  EvHttpHandler      handler);

    // Convenience wrappers around addRoute().
    void get(const std::string& path,  EvHttpHandler h);
    void post(const std::string& path, EvHttpHandler h);
    void put(const std::string& path,  EvHttpHandler h);
    void del(const std::string& path,  EvHttpHandler h);
    void head(const std::string& path, EvHttpHandler h);

    // Handler invoked when no route matches.  Defaults to a plain-text 404.
    void setNotFoundHandler(EvHttpHandler h);

    // ---------------------------------------------------------------------------
    // Lifecycle
    // ---------------------------------------------------------------------------

    // Starts listening and accepting connections.
    // Call in loop thread only, after all routes are registered.
    void start();

    // Returns the listening port (useful when the OS chose the port).
    uint16_t port() const;

private:
    // Internal types — defined in ev_http_server.cpp
    struct Route;
    class  EvHttpConnection;

    // Called by EvTcpAcceptor for each new client connection.
    void onNewConn(int connFd, const EvSockAddr& peer);

    // Called by EvHttpConnection when it closes; removes it from the map.
    void removeConn(int64_t id);

    // Dispatches a fully-parsed request to the registered routes.
    void dispatch(const EvHttpRequest& req, EvHttpResponse& resp);

    EvEventLoop*                 loop_;
    EvSockAddr                   addr_;
    EvTcpAcceptor                acceptor_;
    int64_t                      nextConnId_ {0};

    // Active connections keyed by monotonic ID.
    std::map<int64_t, std::shared_ptr<EvHttpConnection>> conns_;

    // Registered routes, checked in order.
    struct Route {
        std::string    method;   // empty string = any method
        std::string    path;     // exact or prefix (ends with '*')
        EvHttpHandler  handler;
    };
    std::vector<Route> routes_;
    EvHttpHandler      notFoundHandler_;
};

}  // namespace framework
}  // namespace cppev
