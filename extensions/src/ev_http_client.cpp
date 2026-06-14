#include <ev_http_client.h>

#include <ev_logger.h>

#include <algorithm>
#include <cassert>
#include <cctype>
#include <cstring>

namespace cppev {
namespace ext {

namespace {

std::string toUpperMethod(const std::string& method) {
    std::string upper = method;
    for (std::size_t i = 0; i < upper.size(); ++i) {
        upper[i] = static_cast<char>(std::toupper(static_cast<unsigned char>(upper[i])));
    }
    return upper;
}

}  // namespace

struct EvHttpClient::RequestCtx {
    EvHttpRequest        req;
    HttpDoneCallback     cb;
    HttpChunkCallback    chunkCb;
    HttpProgressCallback progressCb;
    std::string          responseBody;
    std::vector<std::string> headerStorage;
    curl_slist*          headerList {nullptr};
    int                  attempt    {0};
};

// ---------------------------------------------------------------------------
// construction / destruction
// ---------------------------------------------------------------------------

EvHttpClient::EvHttpClient(EvEventLoop* loop, const EvTlsConfig& tls)
    : EvHttpClient(loop, tls, EvHttpClientOptions())
{
}

EvHttpClient::EvHttpClient(EvEventLoop*              loop,
                           const EvTlsConfig&        tls,
                           const EvHttpClientOptions& options)
    : loop_(loop)
    , tls_(tls)
    , options_(options)
{
    assert(loop_ != nullptr);

    multi_ = curl_multi_init();
    assert(multi_ != nullptr);

    curl_multi_setopt(multi_, CURLMOPT_SOCKETFUNCTION, &EvHttpClient::curlSocketCb);
    curl_multi_setopt(multi_, CURLMOPT_SOCKETDATA,     this);
    curl_multi_setopt(multi_, CURLMOPT_TIMERFUNCTION,  &EvHttpClient::curlTimerCb);
    curl_multi_setopt(multi_, CURLMOPT_TIMERDATA,      this);
}

EvHttpClient::~EvHttpClient() {
    loop_->cancelTimer(timer_);

    for (std::map<int, std::unique_ptr<EvChannel>>::iterator it = channels_.begin();
         it != channels_.end(); ++it) {
        if (!it->second->isNoneEvent()) {
            it->second->disableAll();
            it->second->remove();
        }
    }
    channels_.clear();

    if (multi_) {
        curl_multi_cleanup(multi_);
        multi_ = nullptr;
    }
}

// ---------------------------------------------------------------------------
// public API
// ---------------------------------------------------------------------------

void EvHttpClient::request(const EvHttpRequest& req, HttpDoneCallback cb) {
    loop_->runInLoop([this, req, cb]() {
        enqueueOrStart(req, HttpChunkCallback(), HttpProgressCallback(), cb);
    });
}

void EvHttpClient::requestStream(const EvHttpRequest& req,
                                 HttpChunkCallback    chunkCb,
                                 HttpDoneCallback     doneCb,
                                 HttpProgressCallback progressCb) {
    loop_->runInLoop([this, req, chunkCb, doneCb, progressCb]() {
        enqueueOrStart(req, chunkCb, progressCb, doneCb);
    });
}

void EvHttpClient::get(const std::string& url, HttpDoneCallback cb) {
    EvHttpRequest req;
    req.method            = "GET";
    req.url               = url;
    req.connectTimeoutSec = 0;
    req.totalTimeoutSec   = 30;
    request(req, cb);
}

void EvHttpClient::post(const std::string& url,
                        const std::string& body,
                        HttpDoneCallback   cb) {
    EvHttpRequest req;
    req.method            = "POST";
    req.url               = url;
    req.body              = body;
    req.connectTimeoutSec = 0;
    req.totalTimeoutSec   = 30;
    request(req, cb);
}

void EvHttpClient::download(const std::string&   url,
                            HttpChunkCallback    chunkCb,
                            HttpDoneCallback     doneCb,
                            HttpProgressCallback progressCb) {
    EvHttpRequest req;
    req.method            = "GET";
    req.url               = url;
    req.connectTimeoutSec = 0;
    req.totalTimeoutSec   = 0;
    requestStream(req, chunkCb, doneCb, progressCb);
}

// ---------------------------------------------------------------------------
// curl static callback shims
// ---------------------------------------------------------------------------

int EvHttpClient::curlSocketCb(CURL* /*easy*/, curl_socket_t s, int what,
                               void* userp, void* /*socketp*/) {
    static_cast<EvHttpClient*>(userp)->handleSocket(s, what);
    return 0;
}

int EvHttpClient::curlTimerCb(CURLM* /*multi*/, long timeoutMs, void* userp) {
    static_cast<EvHttpClient*>(userp)->handleTimeout(timeoutMs);
    return 0;
}

size_t EvHttpClient::curlWriteCb(char* ptr, size_t size, size_t nmemb,
                                 void* userdata) {
    RequestCtx* ctx   = static_cast<RequestCtx*>(userdata);
    size_t      bytes = size * nmemb;

    if (ctx->chunkCb) {
        return ctx->chunkCb(ptr, bytes) ? bytes : 0;
    }

    ctx->responseBody.append(ptr, bytes);
    return bytes;
}

int EvHttpClient::curlProgressCb(void* userdata,
                                 curl_off_t dlTotal, curl_off_t dlNow,
                                 curl_off_t /*ulTotal*/, curl_off_t /*ulNow*/) {
    RequestCtx* ctx = static_cast<RequestCtx*>(userdata);
    if (ctx->progressCb) {
        ctx->progressCb(ctx->req.url, dlTotal, dlNow);
    }
    return 0;
}

// ---------------------------------------------------------------------------
// socket / timer management
// ---------------------------------------------------------------------------

void EvHttpClient::handleSocket(curl_socket_t s, int what) {
    int fd = static_cast<int>(s);

    if (what == CURL_POLL_REMOVE) {
        std::map<int, std::unique_ptr<EvChannel>>::iterator it = channels_.find(fd);
        if (it != channels_.end()) {
            if (!it->second->isNoneEvent()) {
                it->second->disableAll();
                it->second->remove();
            }
            std::shared_ptr<EvChannel> dying(it->second.release());
            channels_.erase(it);
            loop_->queueInLoop([dying]() {});
        }
        return;
    }

    std::unique_ptr<EvChannel>& ch = channels_[fd];
    if (!ch) {
        ch.reset(new EvChannel(loop_, fd));
        ch->setReadCallback([this, fd](EvTimestamp) { onSocketReadable(fd); });
        ch->setWriteCallback([this, fd]()            { onSocketWritable(fd); });
    }

    bool wantRead  = (what == CURL_POLL_IN  || what == CURL_POLL_INOUT);
    bool wantWrite = (what == CURL_POLL_OUT || what == CURL_POLL_INOUT);

    if (wantRead)  { ch->enableReading();  }
    if (wantWrite) { ch->enableWriting();  }
    if (!wantRead  && ch->isReading()) { ch->disableReading();  }
    if (!wantWrite && ch->isWriting()) { ch->disableWriting();  }
}

void EvHttpClient::handleTimeout(long timeoutMs) {
    loop_->cancelTimer(timer_);

    if (timeoutMs < 0) {
        return;
    }

    if (timeoutMs == 0) {
        loop_->queueInLoop([this]() { onTimeout(); });
        return;
    }

    double delaySec = static_cast<double>(timeoutMs) / 1000.0;
    timer_ = loop_->runAfter(delaySec, [this]() { onTimeout(); });
}

void EvHttpClient::onSocketReadable(int fd) {
    int still = 0;
    curl_multi_socket_action(multi_, static_cast<curl_socket_t>(fd),
                             CURL_CSELECT_IN, &still);
    checkDone();
}

void EvHttpClient::onSocketWritable(int fd) {
    int still = 0;
    curl_multi_socket_action(multi_, static_cast<curl_socket_t>(fd),
                             CURL_CSELECT_OUT, &still);
    checkDone();
}

void EvHttpClient::onTimeout() {
    int still = 0;
    curl_multi_socket_action(multi_, CURL_SOCKET_TIMEOUT, 0, &still);
    checkDone();
}

// ---------------------------------------------------------------------------
// request queue / start
// ---------------------------------------------------------------------------

void EvHttpClient::enqueueOrStart(const EvHttpRequest& req,
                                  HttpChunkCallback    chunkCb,
                                  HttpProgressCallback progressCb,
                                  HttpDoneCallback     doneCb) {
    if (options_.maxInFlight > 0 &&
        activeCount_ >= options_.maxInFlight) {
        PendingItem item;
        item.req         = req;
        item.chunkCb     = chunkCb;
        item.progressCb  = progressCb;
        item.doneCb      = doneCb;
        pendingQueue_.push_back(item);
        return;
    }

    RequestCtx* ctx = new RequestCtx();
    ctx->req        = req;
    ctx->cb         = doneCb;
    ctx->chunkCb    = chunkCb;
    ctx->progressCb = progressCb;
    ctx->attempt    = 0;

    activeCount_++;
    startRequestFromCtx(ctx);
}

void EvHttpClient::startRequestFromCtx(RequestCtx* ctx) {
    CURL* easy = curl_easy_init();
    if (!easy) {
        LOGE("EvHttpClient: curl_easy_init() failed for %s", ctx->req.url.c_str());
        if (ctx->cb) {
            ctx->cb(ctx->req.url, 0, std::string(), "curl_easy_init() failed");
        }
        if (ctx->headerList) {
            curl_slist_free_all(ctx->headerList);
        }
        delete ctx;
        activeCount_--;
        drainQueue();
        return;
    }

    if (!configureEasyHandle(easy, ctx)) {
        LOGE("EvHttpClient: configureEasyHandle() failed for %s",
             ctx->req.url.c_str());
        curl_easy_cleanup(easy);
        if (ctx->cb) {
            ctx->cb(ctx->req.url, 0, std::string(), "configureEasyHandle() failed");
        }
        if (ctx->headerList) {
            curl_slist_free_all(ctx->headerList);
        }
        delete ctx;
        activeCount_--;
        drainQueue();
        return;
    }

    curl_multi_add_handle(multi_, easy);
}

bool EvHttpClient::configureEasyHandle(CURL* easy, RequestCtx* ctx) {
    const EvHttpRequest& req = ctx->req;
    const std::string method = toUpperMethod(req.method.empty() ? "GET" : req.method);

    ctx->req.method = method;

    curl_easy_setopt(easy, CURLOPT_URL, req.url.c_str());
    curl_easy_setopt(easy, CURLOPT_WRITEFUNCTION, &EvHttpClient::curlWriteCb);
    curl_easy_setopt(easy, CURLOPT_WRITEDATA,     ctx);
    curl_easy_setopt(easy, CURLOPT_PRIVATE,       ctx);
    curl_easy_setopt(easy, CURLOPT_FOLLOWLOCATION, 1L);

    if (req.connectTimeoutSec > 0) {
        curl_easy_setopt(easy, CURLOPT_CONNECTTIMEOUT,
                         static_cast<long>(req.connectTimeoutSec));
    }
    curl_easy_setopt(easy, CURLOPT_TIMEOUT, static_cast<long>(req.totalTimeoutSec));

    curl_easy_setopt(easy, CURLOPT_SSL_VERIFYPEER, tls_.verifyPeer ? 1L : 0L);
    curl_easy_setopt(easy, CURLOPT_SSL_VERIFYHOST, tls_.verifyHost ? 2L : 0L);
    if (!tls_.caPath.empty()) {
        curl_easy_setopt(easy, CURLOPT_CAINFO, tls_.caPath.c_str());
    }
    if (!tls_.certPath.empty()) {
        curl_easy_setopt(easy, CURLOPT_SSLCERT, tls_.certPath.c_str());
    }
    if (!tls_.keyPath.empty()) {
        curl_easy_setopt(easy, CURLOPT_SSLKEY, tls_.keyPath.c_str());
    }

    ctx->headerStorage.clear();
    if (ctx->headerList) {
        curl_slist_free_all(ctx->headerList);
        ctx->headerList = nullptr;
    }

    for (std::map<std::string, std::string>::const_iterator it = req.headers.begin();
         it != req.headers.end(); ++it) {
        ctx->headerStorage.push_back(it->first + ": " + it->second);
        ctx->headerList = curl_slist_append(ctx->headerList,
                                            ctx->headerStorage.back().c_str());
    }
    if (ctx->headerList) {
        curl_easy_setopt(easy, CURLOPT_HTTPHEADER, ctx->headerList);
    }

    if (method == "GET" && req.body.empty()) {
        curl_easy_setopt(easy, CURLOPT_HTTPGET, 1L);
    } else if (method == "POST") {
        curl_easy_setopt(easy, CURLOPT_POST, 1L);
        if (!req.body.empty()) {
            curl_easy_setopt(easy, CURLOPT_POSTFIELDS, req.body.c_str());
            curl_easy_setopt(easy, CURLOPT_POSTFIELDSIZE,
                             static_cast<long>(req.body.size()));
        } else {
            curl_easy_setopt(easy, CURLOPT_POSTFIELDS, "");
            curl_easy_setopt(easy, CURLOPT_POSTFIELDSIZE, 0L);
        }
    } else {
        curl_easy_setopt(easy, CURLOPT_CUSTOMREQUEST, method.c_str());
        if (!req.body.empty()) {
            curl_easy_setopt(easy, CURLOPT_POSTFIELDS, req.body.c_str());
            curl_easy_setopt(easy, CURLOPT_POSTFIELDSIZE,
                             static_cast<long>(req.body.size()));
        }
    }

    if (ctx->progressCb) {
        curl_easy_setopt(easy, CURLOPT_XFERINFOFUNCTION, &EvHttpClient::curlProgressCb);
        curl_easy_setopt(easy, CURLOPT_XFERINFODATA,     ctx);
        curl_easy_setopt(easy, CURLOPT_NOPROGRESS,       0L);
    }

    return true;
}

// ---------------------------------------------------------------------------
// completion / retry
// ---------------------------------------------------------------------------

void EvHttpClient::checkDone() {
    int msgsLeft = 0;
    CURLMsg* msg = nullptr;

    while ((msg = curl_multi_info_read(multi_, &msgsLeft)) != nullptr) {
        if (msg->msg != CURLMSG_DONE) {
            continue;
        }

        CURL*       easy   = msg->easy_handle;
        CURLcode    result = msg->data.result;
        RequestCtx* ctx    = nullptr;

        curl_easy_getinfo(easy, CURLINFO_PRIVATE, &ctx);

        long httpCode = 0;
        curl_easy_getinfo(easy, CURLINFO_RESPONSE_CODE, &httpCode);

        finishRequest(easy, ctx, result, httpCode);
    }
}

void EvHttpClient::finishRequest(CURL* easy, RequestCtx* ctx,
                                 CURLcode result, long httpCode) {
    curl_multi_remove_handle(multi_, easy);
    curl_easy_cleanup(easy);

    std::string errorMsg;
    if (result != CURLE_OK) {
        errorMsg = curl_easy_strerror(result);
    }

    bool retryable = false;
    if (ctx->attempt < ctx->req.retry.maxRetries) {
        if (result != CURLE_OK) {
            retryable = true;
        } else if (ctx->req.retry.retryOn5xx && httpCode >= 500) {
            retryable = true;
        }
    }

    if (retryable) {
        LOGW("EvHttpClient: %s — %s HTTP %ld, retry %d/%d",
             ctx->req.url.c_str(),
             errorMsg.empty() ? "status" : errorMsg.c_str(),
             httpCode,
             ctx->attempt + 1,
             ctx->req.retry.maxRetries);
        scheduleRetry(ctx);
        return;
    }

    if (ctx->cb) {
        ctx->cb(ctx->req.url,
                static_cast<int>(httpCode),
                ctx->responseBody,
                errorMsg);
    }

    if (!errorMsg.empty()) {
        LOGW("EvHttpClient: %s — %s", ctx->req.url.c_str(), errorMsg.c_str());
    } else if (!ctx->chunkCb) {
        LOGI("EvHttpClient: %s — HTTP %ld  body=%zu bytes",
             ctx->req.url.c_str(), httpCode, ctx->responseBody.size());
    } else {
        LOGI("EvHttpClient: %s — HTTP %ld  (streamed)",
             ctx->req.url.c_str(), httpCode);
    }

    if (ctx->headerList) {
        curl_slist_free_all(ctx->headerList);
    }
    delete ctx;

    activeCount_--;
    drainQueue();
}

void EvHttpClient::scheduleRetry(RequestCtx* ctx) {
    double delay = retryDelaySec(ctx->req.retry, ctx->attempt);
    ctx->attempt++;
    ctx->responseBody.clear();

    if (ctx->headerList) {
        curl_slist_free_all(ctx->headerList);
        ctx->headerList = nullptr;
    }
    ctx->headerStorage.clear();

    loop_->runAfter(delay, [this, ctx]() {
        startRequestFromCtx(ctx);
    });
}

void EvHttpClient::drainQueue() {
    while (!pendingQueue_.empty()) {
        if (options_.maxInFlight > 0 &&
            activeCount_ >= options_.maxInFlight) {
            break;
        }

        PendingItem item = pendingQueue_.front();
        pendingQueue_.pop_front();

        RequestCtx* ctx = new RequestCtx();
        ctx->req        = item.req;
        ctx->cb         = item.doneCb;
        ctx->chunkCb    = item.chunkCb;
        ctx->progressCb = item.progressCb;
        ctx->attempt    = 0;

        activeCount_++;
        startRequestFromCtx(ctx);
    }
}

double EvHttpClient::retryDelaySec(const EvHttpRetryPolicy& policy, int attempt) {
    double delay = policy.initialDelaySec;
    for (int i = 0; i < attempt; ++i) {
        delay *= 2.0;
        if (delay >= policy.maxDelaySec) {
            return policy.maxDelaySec;
        }
    }
    return delay;
}

}  // namespace ext
}  // namespace cppev
