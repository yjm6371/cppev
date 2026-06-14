#include <ev_dns_resolver.h>

#include <cstdio>
#include <cstring>
#include <map>

#include <netdb.h>         // getaddrinfo, addrinfo, freeaddrinfo, gai_strerror
#include <netinet/in.h>    // sockaddr_in, sockaddr_in6
#include <sys/socket.h>

namespace cppev {
namespace framework {

// ---------------------------------------------------------------------------
// EvDnsResolver
// ---------------------------------------------------------------------------

EvDnsResolver::EvDnsResolver(EvEventLoop* loop)
    : loop_(loop)
    , worker_([this]() { workerLoop(); })
{}

EvDnsResolver::~EvDnsResolver() {
    {
        std::lock_guard<std::mutex> lg(mutex_);
        quit_ = true;
    }
    cond_.notify_one();
    worker_.join();
}

uint64_t EvDnsResolver::resolve(const std::string& hostname, uint16_t port,
                                int type, ResolveCallback cb) {
    Request req;
    req.hostname  = hostname;
    req.port      = port;
    req.type      = type;
    req.cb        = std::move(cb);
    req.cancelled = std::make_shared<std::atomic<bool>>(false);

    std::lock_guard<std::mutex> lg(mutex_);
    req.id = nextId_++;
    queue_.push_back(std::move(req));
    cond_.notify_one();
    return queue_.back().id;
}

void EvDnsResolver::cancel(uint64_t requestId) {
    std::lock_guard<std::mutex> lg(mutex_);
    for (Request& req : queue_) {
        if (req.id == requestId) {
            req.cancelled->store(true);
            break;
        }
    }
    // If the request is already being processed by the worker (getaddrinfo
    // blocking), the cancelled flag is stored in the Request struct that the
    // worker copied before dequeuing.  The connector also holds a copy of the
    // same shared_ptr, so setting it via the connector side is equivalent.
}

// ---------------------------------------------------------------------------
// workerLoop — runs entirely in the worker thread
// ---------------------------------------------------------------------------

void EvDnsResolver::workerLoop() {
    while (true) {
        Request req;
        {
            std::unique_lock<std::mutex> ul(mutex_);
            cond_.wait(ul, [this]() { return quit_ || !queue_.empty(); });
            if (quit_ && queue_.empty()) {
                break;
            }
            req = std::move(queue_.front());
            queue_.pop_front();
        }

        if (req.cancelled->load()) {
            continue;
        }

        // Resolve via getaddrinfo (blocking call on the worker thread).
        char portBuf[8];
        ::snprintf(portBuf, sizeof(portBuf), "%u",
                   static_cast<unsigned>(req.port));

        struct addrinfo hints;
        ::memset(&hints, 0, sizeof(hints));
        hints.ai_family   = AF_UNSPEC;
        hints.ai_socktype = req.type;

        struct addrinfo* res = nullptr;
        int err = ::getaddrinfo(req.hostname.c_str(), portBuf, &hints, &res);

        Result result;
        result.err = err;
        if (err == 0 && res != nullptr) {
            for (struct addrinfo* p = res; p != nullptr; p = p->ai_next) {
                sockaddr_storage ss;
                ::memset(&ss, 0, sizeof(ss));
                ::memcpy(&ss, p->ai_addr, static_cast<size_t>(p->ai_addrlen));
                result.addrs.push_back(
                    EvSockAddr::fromRaw(ss,
                                       static_cast<socklen_t>(p->ai_addrlen),
                                       p->ai_socktype));
            }
            ::freeaddrinfo(res);
        }

        if (req.cancelled->load()) {
            continue;
        }

        // Deliver result on the loop thread.  Capture cancelled to guard
        // against the window between here and the loop processing the task.
        std::shared_ptr<std::atomic<bool>> cancelled = req.cancelled;
        ResolveCallback cb = std::move(req.cb);
        loop_->queueInLoop([cb, result, cancelled]() {
            if (!cancelled->load()) {
                cb(result);
            }
        });
    }
}

// ---------------------------------------------------------------------------
// getForLoop — shared singleton per EvEventLoop
// ---------------------------------------------------------------------------

EvDnsResolver* EvDnsResolver::getForLoop(EvEventLoop* loop) {
    static std::mutex                                      s_mutex;
    static std::map<EvEventLoop*, EvDnsResolver*>          s_map;

    std::lock_guard<std::mutex> lg(s_mutex);
    std::map<EvEventLoop*, EvDnsResolver*>::iterator it = s_map.find(loop);
    if (it != s_map.end()) {
        return it->second;
    }
    EvDnsResolver* r = new EvDnsResolver(loop);
    s_map[loop] = r;
    return r;
}

}  // namespace framework
}  // namespace cppev
