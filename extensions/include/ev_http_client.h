// ev_http_client.h — async HTTP client bridging libcurl multi-socket and cppev
//
// EvHttpClient drives libcurl's multi-socket interface entirely through
// cppev's EvEventLoop/EvChannel so that HTTP I/O participates in the same
// epoll instance as all other network events.
//
// How it works
// ------------
// libcurl's multi-socket API requires the application to:
//   1. Watch/unwatch file descriptors as curl requests it via a socket callback.
//   2. Call curl_multi_socket_action() when activity is detected on those fds.
//   3. Arm a timer as curl requests via a timer callback, then call
//      curl_multi_socket_action(CURL_SOCKET_TIMEOUT) when it fires.
//
// EvHttpClient fulfils these duties by:
//   1. Creating one EvChannel per curl socket fd, enabling read and/or write
//      interest as directed by curl.
//   2. Delegating fd activity notifications from EvChannel callbacks to
//      curl_multi_socket_action().
//   3. Using EvEventLoop::runAfter() / cancelTimer() for the curl timer.
//
// Thread safety
// -------------
// get(), post(), download(), request(), and requestStream() are thread-safe:
// they dispatch via loop_->runInLoop() so curl handles are always added on the
// loop thread.
//
// Lifetime
// --------
// The EvEventLoop passed to the constructor must outlive this object.
// Destroy EvHttpClient before the loop exits, or from within onStop().
#pragma once

#include <ev_channel.h>
#include <ev_event_loop.h>
#include <ev_timer_id.h>

#include <curl/curl.h>

#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace cppev {
namespace ext {

// Called on the loop thread when a request completes (successfully or not).
//   url      — the request URL
//   httpCode — HTTP status code (e.g. 200), or 0 on transport error
//   body     — response body (empty for streaming requests)
//   error    — non-empty string on transport error; empty on success
using HttpDoneCallback =
    std::function<void(const std::string& url,
                       int                httpCode,
                       const std::string& body,
                       const std::string& error)>;

// Called on the loop thread each time a chunk of response data arrives.
// Return false to abort the transfer; return true to continue.
using HttpChunkCallback =
    std::function<bool(const char* data, size_t size)>;

// Called on the loop thread periodically during a transfer to report progress.
using HttpProgressCallback =
    std::function<void(const std::string& url,
                       curl_off_t         dlTotal,
                       curl_off_t         dlNow)>;

// Retry policy for a single request (opt-in: maxRetries defaults to 0).
struct EvHttpRetryPolicy {
    int    maxRetries        {0};
    bool   retryOn5xx        {true};
    double initialDelaySec   {1.0};
    double maxDelaySec       {30.0};
};

// Fully configurable HTTP request used by request() and requestStream().
struct EvHttpRequest {
    std::string method;   // "GET", "POST", "PUT", "DELETE", ...
    std::string url;
    std::string body;
    std::map<std::string, std::string> headers;
    long connectTimeoutSec {10};   // 0 = libcurl default
    long totalTimeoutSec   {120};  // 0 = no limit
    EvHttpRetryPolicy retry;
};

// Client-wide options applied at construction time.
struct EvHttpClientOptions {
    int maxInFlight {0};   // 0 = unlimited concurrent transfers
};

// TLS configuration for HTTPS requests.
struct EvTlsConfig {
    bool verifyPeer {true};
    bool verifyHost {true};
    std::string caPath;
    std::string certPath;
    std::string keyPath;
};

class EvHttpClient {
public:
    explicit EvHttpClient(EvEventLoop*       loop,
                          const EvTlsConfig& tls = EvTlsConfig());
    EvHttpClient(EvEventLoop*              loop,
                 const EvTlsConfig&        tls,
                 const EvHttpClientOptions& options);
    ~EvHttpClient();

    EvHttpClient(const EvHttpClient&)            = delete;
    EvHttpClient& operator=(const EvHttpClient&) = delete;

    // General-purpose buffered request. Thread-safe.
    void request(const EvHttpRequest& req, HttpDoneCallback cb);

    // Streaming request (GET or POST); response body delivered via chunkCb.
    // Thread-safe.
    void requestStream(const EvHttpRequest& req,
                       HttpChunkCallback    chunkCb,
                       HttpDoneCallback     doneCb,
                       HttpProgressCallback progressCb = HttpProgressCallback());

    // Legacy convenience wrappers (unchanged behaviour).
    void get(const std::string& url, HttpDoneCallback cb);
    void post(const std::string& url,
              const std::string& body,
              HttpDoneCallback   cb);
    void download(const std::string&   url,
                  HttpChunkCallback    chunkCb,
                  HttpDoneCallback     doneCb,
                  HttpProgressCallback progressCb = HttpProgressCallback());

private:
    struct RequestCtx;

    struct PendingItem {
        EvHttpRequest        req;
        HttpChunkCallback    chunkCb;
        HttpProgressCallback progressCb;
        HttpDoneCallback     doneCb;
    };

    static int    curlSocketCb(CURL* easy, curl_socket_t s, int what,
                               void* userp, void* socketp);
    static int    curlTimerCb(CURLM* multi, long timeoutMs, void* userp);
    static size_t curlWriteCb(char* ptr, size_t size, size_t nmemb,
                              void* userdata);
    static int    curlProgressCb(void* userdata,
                                 curl_off_t dlTotal, curl_off_t dlNow,
                                 curl_off_t ulTotal, curl_off_t ulNow);

    void handleSocket(curl_socket_t s, int what);
    void handleTimeout(long timeoutMs);
    void onSocketReadable(int fd);
    void onSocketWritable(int fd);
    void onTimeout();
    void checkDone();

    void enqueueOrStart(const EvHttpRequest& req,
                        HttpChunkCallback    chunkCb,
                        HttpProgressCallback progressCb,
                        HttpDoneCallback     doneCb);
    void startRequestFromCtx(RequestCtx* ctx);
    bool configureEasyHandle(CURL* easy, RequestCtx* ctx);
    void finishRequest(CURL* easy, RequestCtx* ctx,
                       CURLcode result, long httpCode);
    void scheduleRetry(RequestCtx* ctx);
    void drainQueue();
    static double retryDelaySec(const EvHttpRetryPolicy& policy, int attempt);

    EvEventLoop*                              loop_;
    EvTlsConfig                               tls_;
    EvHttpClientOptions                       options_;
    CURLM*                                    multi_       {nullptr};
    std::map<int, std::unique_ptr<EvChannel>> channels_;
    EvTimerId                                 timer_;
    int                                       activeCount_ {0};
    std::deque<PendingItem>                   pendingQueue_;
};

}  // namespace ext
}  // namespace cppev
