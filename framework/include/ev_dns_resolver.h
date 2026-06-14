// ev_dns_resolver.h — asynchronous DNS resolution for EvEventLoop
//
// EvDnsResolver resolves hostnames to EvSockAddr objects without blocking
// the event loop thread.  Resolution runs in a dedicated worker thread that
// calls the POSIX getaddrinfo(3) API; the result callback is always delivered
// on the owning EvEventLoop thread via queueInLoop().
//
// Typical usage (via EvTcpConnector — which handles this automatically):
//
//   EvDnsResolver* resolver = EvDnsResolver::getForLoop(loop);
//   uint64_t id = resolver->resolve("api.example.com", 443, SOCK_STREAM,
//       [](const EvDnsResolver::Result& r) {
//           if (r.err != 0) { /* handle failure */ return; }
//           EvSockAddr addr = r.addrs[0];
//           // ... connect ...
//       });
//   // To cancel (e.g. before the resolver fires):
//   resolver->cancel(id);
//
// Thread safety:
//   resolve() and cancel() are thread-safe and may be called from any thread.
//   The callback always executes on the EvEventLoop thread.
//
// Lifetime:
//   getForLoop() returns a singleton per EvEventLoop pointer (created on first
//   call, never destroyed until process exit).  Direct construction is also
//   allowed when finer lifetime control is needed.
#pragma once

#include <ev_sock_addr.h>
#include <ev_event_loop.h>

#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace cppev {
namespace framework {

class EvDnsResolver {
public:
    struct Result {
        int                  err;    // 0 = success; EAI_* code on failure
        std::vector<EvSockAddr> addrs;  // resolved addresses; empty on error
    };

    using ResolveCallback = std::function<void(const Result&)>;

    explicit EvDnsResolver(EvEventLoop* loop);
    ~EvDnsResolver();

    EvDnsResolver(const EvDnsResolver&)            = delete;
    EvDnsResolver& operator=(const EvDnsResolver&) = delete;

    // Enqueues an asynchronous DNS resolution for hostname:port.
    // type is passed as hints.ai_socktype to getaddrinfo().
    // Returns a monotonically increasing request ID that can be passed to
    // cancel().  The callback always fires on the owning loop thread.
    // Thread-safe.
    uint64_t resolve(const std::string& hostname, uint16_t port, int type,
                     ResolveCallback cb);

    // Marks a pending request as cancelled so its callback will not fire.
    // Safe to call after the callback has already been dispatched — the
    // callback will silently discard itself.  Thread-safe.
    void cancel(uint64_t requestId);

    // Returns the shared EvDnsResolver for the given loop, creating it on
    // first call.  The returned pointer is valid for the lifetime of the
    // process.  Callers do not own the returned pointer.
    static EvDnsResolver* getForLoop(EvEventLoop* loop);

private:
    struct Request {
        uint64_t                          id;
        std::string                       hostname;
        uint16_t                          port;
        int                               type;
        ResolveCallback                   cb;
        std::shared_ptr<std::atomic<bool>> cancelled;
    };

    void workerLoop();

    EvEventLoop*           loop_;
    std::mutex             mutex_;
    std::condition_variable cond_;
    std::deque<Request>    queue_;
    bool                   quit_   {false};
    uint64_t               nextId_ {1};
    std::thread            worker_;
};

}  // namespace framework
}  // namespace cppev
