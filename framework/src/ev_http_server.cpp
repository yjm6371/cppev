#include <ev_http_server.h>

#include <cassert>
#include <cctype>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <unistd.h>

namespace cppev {
namespace framework {

// ===========================================================================
// Internal helpers
// ===========================================================================

// Returns standard reason phrase for common HTTP status codes.
static const char* statusReason(int code) {
    switch (code) {
        case 100: return "Continue";
        case 200: return "OK";
        case 201: return "Created";
        case 202: return "Accepted";
        case 204: return "No Content";
        case 301: return "Moved Permanently";
        case 302: return "Found";
        case 304: return "Not Modified";
        case 400: return "Bad Request";
        case 401: return "Unauthorized";
        case 403: return "Forbidden";
        case 404: return "Not Found";
        case 405: return "Method Not Allowed";
        case 408: return "Request Timeout";
        case 409: return "Conflict";
        case 413: return "Content Too Large";
        case 415: return "Unsupported Media Type";
        case 500: return "Internal Server Error";
        case 501: return "Not Implemented";
        case 503: return "Service Unavailable";
        default:  return "Unknown";
    }
}

// Lowercases a string in place.
static std::string toLower(std::string s) {
    for (char& c : s) {
        c = static_cast<char>(::tolower(static_cast<unsigned char>(c)));
    }
    return s;
}

// Trims leading and trailing whitespace from a string.
static std::string trim(const std::string& s) {
    size_t start = s.find_first_not_of(" \t\r\n");
    if (start == std::string::npos) {
        return "";
    }
    size_t end = s.find_last_not_of(" \t\r\n");
    return s.substr(start, end - start + 1);
}

// URL-decodes a percent-encoded string.  '+' is treated as a space (form data).
static std::string urlDecode(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '+') {
            out += ' ';
        } else if (s[i] == '%' && i + 2 < s.size() &&
                   ::isxdigit(static_cast<unsigned char>(s[i + 1])) &&
                   ::isxdigit(static_cast<unsigned char>(s[i + 2]))) {
            char hex[3] = { s[i + 1], s[i + 2], '\0' };
            out += static_cast<char>(::strtol(hex, nullptr, 16));
            i += 2;
        } else {
            out += s[i];
        }
    }
    return out;
}

// Finds the first CRLF ("\r\n") in [data, data+size).
// Returns pointer to the '\r', or nullptr if not found.
static const char* findCRLF(const char* data, size_t size) {
    for (size_t i = 0; i + 1 < size; ++i) {
        if (data[i] == '\r' && data[i + 1] == '\n') {
            return data + i;
        }
    }
    return nullptr;
}

// Finds the header-body separator "\r\n\r\n" in [data, data+size).
// Returns pointer to the first '\r', or nullptr if not found.
static const char* findHeadersEnd(const char* data, size_t size) {
    for (size_t i = 0; i + 3 < size; ++i) {
        if (data[i]     == '\r' && data[i + 1] == '\n' &&
            data[i + 2] == '\r' && data[i + 3] == '\n') {
            return data + i;
        }
    }
    return nullptr;
}

// ===========================================================================
// EvHttpParser — incremental HTTP/1.1 request parser
// ===========================================================================

class EvHttpParser {
public:
    enum State {
        kExpectRequestLine,
        kExpectHeaders,
        kExpectBody,
        kComplete,
        kError
    };

    EvHttpParser() : state_(kExpectRequestLine), contentLength_(0) {}

    // Attempts to parse one complete request from buf.
    // Returns true when a complete request has been parsed.
    // Returns false when more data is needed.
    // On parse error, state() == kError.
    bool tryParse(EvBuffer& buf);

    State state() const { return state_; }

    // Returns the fully-parsed request.  Valid only when state == kComplete.
    const EvHttpRequest& request() const { return req_; }

    // Resets the parser for the next request on a keep-alive connection.
    void reset() {
        state_ = kExpectRequestLine;
        contentLength_ = 0;
        req_ = EvHttpRequest();
    }

private:
    bool parseRequestLine(const char* data, size_t len);
    bool parseHeaders(const char* data, size_t len);

    State        state_;
    size_t       contentLength_;
    EvHttpRequest req_;
};

bool EvHttpParser::parseRequestLine(const char* data, size_t len) {
    std::string line(data, len);

    // METHOD SP Request-URI SP HTTP-version
    size_t sp1 = line.find(' ');
    if (sp1 == std::string::npos) {
        return false;
    }
    size_t sp2 = line.find(' ', sp1 + 1);
    if (sp2 == std::string::npos) {
        return false;
    }

    req_.method_ = line.substr(0, sp1);
    std::string uri = line.substr(sp1 + 1, sp2 - sp1 - 1);
    // std::string version = line.substr(sp2 + 1);

    // Split URI into path and query string.
    size_t qmark = uri.find('?');
    if (qmark != std::string::npos) {
        req_.path_  = uri.substr(0, qmark);
        req_.query_ = uri.substr(qmark + 1);
    } else {
        req_.path_  = uri;
        req_.query_ = "";
    }

    return true;
}

bool EvHttpParser::parseHeaders(const char* data, size_t len) {
    // Parse each header line separated by "\r\n".
    const char* p   = data;
    const char* end = data + len;

    while (p < end) {
        const char* crlf = findCRLF(p, static_cast<size_t>(end - p));
        if (!crlf) {
            break;
        }
        if (crlf == p) {
            break;   // empty line — end of headers (shouldn't happen here)
        }
        std::string line(p, static_cast<size_t>(crlf - p));
        p = crlf + 2;

        size_t colon = line.find(':');
        if (colon == std::string::npos) {
            continue;   // malformed header — skip
        }
        std::string name  = toLower(trim(line.substr(0, colon)));
        std::string value = trim(line.substr(colon + 1));
        req_.headers_.push_back(std::make_pair(name, value));
    }

    // Extract well-known headers.
    std::string cl = req_.header("content-length");
    if (!cl.empty()) {
        contentLength_ = static_cast<size_t>(::strtoul(cl.c_str(), nullptr, 10));
    } else {
        contentLength_ = 0;
    }

    // HTTP/1.1: keep-alive by default; honour explicit "Connection" header.
    std::string conn = toLower(req_.header("connection"));
    req_.keepAlive_ = (conn != "close");

    return true;
}

bool EvHttpParser::tryParse(EvBuffer& buf) {
    while (true) {
        switch (state_) {

            case kExpectRequestLine: {
                const char* data = buf.peek();
                size_t      size = buf.readableBytes();
                const char* crlf = findCRLF(data, size);
                if (!crlf) {
                    return false;   // need more data
                }
                if (!parseRequestLine(data, static_cast<size_t>(crlf - data))) {
                    state_ = kError;
                    return false;
                }
                buf.retrieve(static_cast<size_t>(crlf - data) + 2);
                state_ = kExpectHeaders;
                break;
            }

            case kExpectHeaders: {
                const char* data = buf.peek();
                size_t      size = buf.readableBytes();
                const char* end4 = findHeadersEnd(data, size);
                if (!end4) {
                    return false;   // need more data
                }
                // end4 points to the first '\r' of the "\r\n\r\n" terminator.
                // The last header line's own "\r\n" lies at [end4, end4+2),
                // so we pass end4+2 so parseHeaders sees that trailing CRLF
                // and correctly processes the last header line.
                if (!parseHeaders(data, static_cast<size_t>(end4 - data) + 2)) {
                    state_ = kError;
                    return false;
                }
                buf.retrieve(static_cast<size_t>(end4 - data) + 4);

                if (contentLength_ == 0) {
                    state_ = kComplete;
                    return true;
                }
                state_ = kExpectBody;
                break;
            }

            case kExpectBody: {
                if (buf.readableBytes() < contentLength_) {
                    return false;   // need more data
                }
                req_.body_.assign(buf.peek(), contentLength_);
                buf.retrieve(contentLength_);
                state_ = kComplete;
                return true;
            }

            case kComplete:
                return true;

            case kError:
                return false;
        }
    }
}

// ===========================================================================
// EvHttpRequest — accessors
// ===========================================================================

const std::string& EvHttpRequest::method() const { return method_; }
const std::string& EvHttpRequest::path()   const { return path_;   }
const std::string& EvHttpRequest::query()  const { return query_;  }
const std::string& EvHttpRequest::body()   const { return body_;   }
bool               EvHttpRequest::keepAlive() const { return keepAlive_; }

std::string EvHttpRequest::header(const std::string& name) const {
    std::string lname = toLower(name);
    for (const auto& p : headers_) {
        if (p.first == lname) {
            return p.second;
        }
    }
    return "";
}

bool EvHttpRequest::hasHeader(const std::string& name) const {
    std::string lname = toLower(name);
    for (const auto& p : headers_) {
        if (p.first == lname) {
            return true;
        }
    }
    return false;
}

std::string EvHttpRequest::queryParam(const std::string& key) const {
    if (query_.empty()) {
        return "";
    }
    // Split on '&', then on '='
    const std::string& q = query_;
    size_t pos = 0;
    while (pos <= q.size()) {
        size_t amp = q.find('&', pos);
        if (amp == std::string::npos) {
            amp = q.size();
        }
        std::string pair = q.substr(pos, amp - pos);
        size_t eq = pair.find('=');
        std::string k = urlDecode(eq == std::string::npos ? pair : pair.substr(0, eq));
        if (k == key) {
            return eq == std::string::npos ? "" : urlDecode(pair.substr(eq + 1));
        }
        pos = amp + 1;
    }
    return "";
}

// ===========================================================================
// EvHttpResponse — builder
// ===========================================================================

EvHttpResponse::EvHttpResponse()
    : code_(200)
    , hasBody_(false)
{}

EvHttpResponse& EvHttpResponse::status(int code, const std::string& reason) {
    code_   = code;
    reason_ = reason;
    return *this;
}

EvHttpResponse& EvHttpResponse::header(const std::string& name,
                                        const std::string& value) {
    // Overwrite if already present.
    for (auto& p : headers_) {
        if (toLower(p.first) == toLower(name)) {
            p.second = value;
            return *this;
        }
    }
    headers_.push_back(std::make_pair(name, value));
    return *this;
}

EvHttpResponse& EvHttpResponse::body(const std::string& content,
                                      const std::string& contentType) {
    body_    = content;
    hasBody_ = true;
    header("Content-Type", contentType);
    return *this;
}

EvHttpResponse& EvHttpResponse::json(const std::string& content) {
    return body(content, "application/json; charset=utf-8");
}

EvHttpResponse& EvHttpResponse::html(const std::string& content) {
    return body(content, "text/html; charset=utf-8");
}

EvHttpResponse& EvHttpResponse::noBody() {
    body_    = "";
    hasBody_ = true;  // explicit empty body — suppress default behaviour
    return *this;
}

std::string EvHttpResponse::serialize(bool keepAlive) const {
    char buf[64];

    const char* reason = reason_.empty() ? statusReason(code_) : reason_.c_str();
    std::string out;
    out.reserve(256 + body_.size());

    // Status line.
    ::snprintf(buf, sizeof(buf), "HTTP/1.1 %d ", code_);
    out += buf;
    out += reason;
    out += "\r\n";

    // Server header.
    out += "Server: cppev/1.0\r\n";

    // Connection header.
    out += keepAlive ? "Connection: keep-alive\r\n" : "Connection: close\r\n";

    // Content-Length.
    if (hasBody_) {
        ::snprintf(buf, sizeof(buf), "Content-Length: %zu\r\n", body_.size());
        out += buf;
    } else {
        out += "Content-Length: 0\r\n";
    }

    // Custom headers (skip Content-Length if already set).
    for (const auto& p : headers_) {
        if (toLower(p.first) == "content-length") {
            continue;   // already written
        }
        out += p.first;
        out += ": ";
        out += p.second;
        out += "\r\n";
    }

    // Header/body separator.
    out += "\r\n";

    // Body.
    if (hasBody_) {
        out += body_;
    }

    return out;
}

// ===========================================================================
// EvHttpConnection — internal per-connection HTTP state
// ===========================================================================

class EvHttpServer::EvHttpConnection
    : public std::enable_shared_from_this<EvHttpConnection> {
public:
    EvHttpConnection(EvHttpServer* server,
                     int64_t id,
                     EvEventLoop* loop,
                     int connFd,
                     const EvSockAddr& peer)
        : server_(server)
        , id_(id)
        , conn_(std::make_shared<EvTcpConnection>(loop, connFd))
        , peer_(peer)
    {}

    void start() {
        std::shared_ptr<EvHttpConnection> self = shared_from_this();

        conn_->setMessageCallback(
            [self](std::shared_ptr<EvTcpConnection> /*c*/,
                   EvBuffer& buf,
                   EvTimestamp ts) {
                self->onData(buf, ts);
            });

        conn_->setCloseCallback(
            [self](std::shared_ptr<EvTcpConnection> /*c*/) {
                self->onClose();
            });

        conn_->start();
    }

    void send(const std::string& data) {
        conn_->send(data);
    }

    void close() {
        conn_->forceClose();
    }

private:
    void onData(EvBuffer& buf, EvTimestamp /*ts*/) {
        while (true) {
            bool complete = parser_.tryParse(buf);

            if (parser_.state() == EvHttpParser::kError) {
                // Send 400 Bad Request and close.
                EvHttpResponse resp;
                resp.status(400).body("Bad Request", "text/plain");
                conn_->send(resp.serialize(false));
                conn_->forceClose();
                return;
            }

            if (!complete) {
                return;   // wait for more data
            }

            const EvHttpRequest& req = parser_.request();
            bool keepAlive = req.keepAlive();

            // Dispatch to the server's router.
            EvHttpResponse resp;
            server_->dispatch(req, resp);

            std::string wire = resp.serialize(keepAlive);

            // For HEAD: strip body but keep all headers intact.
            if (req.method() == "HEAD") {
                size_t sep = wire.find("\r\n\r\n");
                if (sep != std::string::npos) {
                    wire = wire.substr(0, sep + 4);
                }
            }

            conn_->send(wire);

            if (!keepAlive) {
                conn_->shutdown();
                return;
            }

            parser_.reset();

            // No more data in the buffer — done for now.
            if (buf.readableBytes() == 0) {
                return;
            }
            // More data available — continue parsing the next request.
        }
    }

    void onClose() {
        server_->removeConn(id_);
    }

    EvHttpServer*                      server_;
    int64_t                            id_;
    std::shared_ptr<EvTcpConnection>   conn_;
    EvSockAddr                         peer_;
    EvHttpParser                       parser_;
};

// ===========================================================================
// EvHttpServer
// ===========================================================================

EvHttpServer::EvHttpServer(EvEventLoop* loop, const EvSockAddr& addr)
    : loop_(loop)
    , addr_(addr)
    , acceptor_(loop, addr)
{
    acceptor_.setNewConnectionCallback(
        [this](int connFd, const EvSockAddr& peer) {
            onNewConn(connFd, peer);
        });

    // Default 404 handler.
    notFoundHandler_ = [](const EvHttpRequest& /*req*/, EvHttpResponse& resp) {
        resp.status(404).body("404 Not Found\n", "text/plain; charset=utf-8");
    };
}

EvHttpServer::~EvHttpServer() {}

// ---------------------------------------------------------------------------
// Route registration
// ---------------------------------------------------------------------------

void EvHttpServer::addRoute(const std::string& method,
                             const std::string& path,
                             EvHttpHandler handler) {
    Route r;
    r.method  = method;
    r.path    = path;
    r.handler = std::move(handler);
    routes_.push_back(r);
}

void EvHttpServer::get(const std::string& path,  EvHttpHandler h)
    { addRoute("GET",    path, std::move(h)); }
void EvHttpServer::post(const std::string& path, EvHttpHandler h)
    { addRoute("POST",   path, std::move(h)); }
void EvHttpServer::put(const std::string& path,  EvHttpHandler h)
    { addRoute("PUT",    path, std::move(h)); }
void EvHttpServer::del(const std::string& path,  EvHttpHandler h)
    { addRoute("DELETE", path, std::move(h)); }
void EvHttpServer::head(const std::string& path, EvHttpHandler h)
    { addRoute("HEAD",   path, std::move(h)); }

void EvHttpServer::setNotFoundHandler(EvHttpHandler h) {
    notFoundHandler_ = std::move(h);
}

// ---------------------------------------------------------------------------
// Lifecycle
// ---------------------------------------------------------------------------

void EvHttpServer::start() {
    acceptor_.listen();

    char buf[64];
    const sockaddr* sa = addr_.addr();
    if (sa->sa_family == AF_INET) {
        ::snprintf(buf, sizeof(buf), "0.0.0.0:%u", port());
    } else if (sa->sa_family == AF_INET6) {
        ::snprintf(buf, sizeof(buf), "[::]:%u", port());
    } else {
        ::snprintf(buf, sizeof(buf), "(unix)");
    }
    ::fprintf(stderr, "EvHttpServer: listening on %s\n", buf);
}

uint16_t EvHttpServer::port() const {
    const sockaddr* sa = addr_.addr();
    if (sa->sa_family == AF_INET) {
        return ::ntohs(reinterpret_cast<const sockaddr_in*>(sa)->sin_port);
    }
    if (sa->sa_family == AF_INET6) {
        return ::ntohs(reinterpret_cast<const sockaddr_in6*>(sa)->sin6_port);
    }
    return 0;
}

// ---------------------------------------------------------------------------
// Internal: connection management
// ---------------------------------------------------------------------------

void EvHttpServer::onNewConn(int connFd, const EvSockAddr& peer) {
    int64_t id = ++nextConnId_;
    auto conn = std::make_shared<EvHttpConnection>(this, id, loop_, connFd, peer);
    conns_[id] = conn;
    conn->start();
}

void EvHttpServer::removeConn(int64_t id) {
    // Defer erasure so we do not destroy EvHttpConnection from within its
    // own callback chain.
    loop_->queueInLoop([this, id]() {
        conns_.erase(id);
    });
}

// ---------------------------------------------------------------------------
// Internal: routing
// ---------------------------------------------------------------------------

void EvHttpServer::dispatch(const EvHttpRequest& req, EvHttpResponse& resp) {
    const std::string& method = req.method();
    const std::string& path   = req.path();

    for (const Route& r : routes_) {
        // Method check: empty = any method.
        // HEAD falls through to GET routes when no explicit HEAD route matches.
        if (!r.method.empty() && r.method != method) {
            if (!(method == "HEAD" && r.method == "GET")) {
                continue;
            }
        }

        // Path check: exact or wildcard prefix.
        bool match = false;
        if (!r.path.empty() && r.path.back() == '*') {
            // Prefix match: strip the trailing '*' and compare.
            std::string prefix = r.path.substr(0, r.path.size() - 1);
            match = (path.substr(0, prefix.size()) == prefix);
        } else {
            match = (path == r.path);
        }

        if (match) {
            r.handler(req, resp);
            return;
        }
    }

    // No route matched.
    notFoundHandler_(req, resp);
}

}  // namespace framework
}  // namespace cppev
