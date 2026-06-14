#include "curl_http.h"

#include <ev_logger.h>

#include <curl/curl.h>

#include <cstdio>
#include <fstream>
#include <sstream>

namespace cppev {
namespace example {

// ---------------------------------------------------------------------------
// construction / destruction
// ---------------------------------------------------------------------------

CurlHttpApp::CurlHttpApp(const CurlHttpConfig& cfg)
    : framework::EvApp(cfg)
    , cfg_(cfg)
{}

CurlHttpApp::~CurlHttpApp() {}

// ---------------------------------------------------------------------------
// helpers
// ---------------------------------------------------------------------------

std::string CurlHttpApp::uniqueOutputFilename(const std::string& url) {
    std::string path = url;
    std::string::size_type q = path.find('?');
    if (q != std::string::npos) { path.erase(q); }
    std::string::size_type h = path.find('#');
    if (h != std::string::npos) { path.erase(h); }

    std::string::size_type slash = path.rfind('/');
    std::string base = (slash != std::string::npos) ? path.substr(slash + 1)
                                                    : path;
    if (base.empty()) { base = "download.bin"; }

    std::string candidate = base;
    int suffix = 2;
    while (usedFilenames_.count(candidate)) {
        char buf[32];
        std::snprintf(buf, sizeof(buf), ".(%d)", suffix++);
        candidate = base + buf;
    }
    usedFilenames_.insert(candidate);
    return candidate;
}

std::string CurlHttpApp::loadBodyFromFile(const std::string& path) {
    std::ifstream in(path.c_str(), std::ios::binary);
    if (!in) {
        return std::string();
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

ext::EvHttpRequest CurlHttpApp::buildPostRequest(const PostSpec& spec,
                                                  const std::string& body) {
    ext::EvHttpRequest req;
    req.method = "POST";
    req.url    = spec.url;
    req.body   = body;

    for (std::size_t i = 0; i < cfg_.headers().size(); ++i) {
        const std::string& hv = cfg_.headers()[i];
        std::string::size_type colon = hv.find(':');
        if (colon == std::string::npos) {
            continue;
        }
        std::string name  = hv.substr(0, colon);
        std::string value = hv.substr(colon + 1);
        while (!value.empty() && value[0] == ' ') {
            value.erase(0, 1);
        }
        req.headers[name] = value;
    }

    if (req.headers.find("Content-Type") == req.headers.end()) {
        req.headers["Content-Type"] = "application/json";
    }

    return req;
}

// ---------------------------------------------------------------------------
// lifecycle
// ---------------------------------------------------------------------------

void CurlHttpApp::onStart() {
    const std::vector<std::string>& urls      = cfg_.urls();
    const std::vector<std::string>& downloads = cfg_.downloads();
    const std::vector<PostSpec>&    posts     = cfg_.posts();

    if (urls.empty() && downloads.empty() && posts.empty()) {
        LOGW("CurlHttpApp: no --url, --download, --post, or --stream-post; "
             "use --help for usage");
        quit();
        return;
    }

    curl_global_init(CURL_GLOBAL_ALL);
    client_.reset(new ext::EvHttpClient(loop()));

    pending_ = static_cast<int>(urls.size() + downloads.size() + posts.size());

    std::string fileBody;
    if (!cfg_.bodyFromFile().empty()) {
        fileBody = loadBodyFromFile(cfg_.bodyFromFile());
        if (fileBody.empty()) {
            LOGE("CurlHttpApp: cannot read --body-file=%s",
                 cfg_.bodyFromFile().c_str());
        }
    }

    for (std::size_t i = 0; i < urls.size(); ++i) {
        const std::string& url = urls[i];
        LOGI("CurlHttpApp: queuing GET %s", url.c_str());
        client_->get(url, [this, url](const std::string& u,
                                     int                code,
                                     const std::string& body,
                                     const std::string& err) {
            onRequestDone(u, code, body, err);
        });
    }

    for (std::size_t i = 0; i < downloads.size(); ++i) {
        const std::string& url     = downloads[i];
        std::string        outPath = uniqueOutputFilename(url);

        FILE* fp = std::fopen(outPath.c_str(), "wb");
        if (!fp) {
            LOGE("CurlHttpApp: cannot open output file %s for %s",
                 outPath.c_str(), url.c_str());
            onOneDone();
            continue;
        }

        downloadFiles_[url] = fp;
        LOGI("CurlHttpApp: queuing download %s -> %s", url.c_str(), outPath.c_str());

        client_->download(
            url,
            [fp](const char* data, size_t size) -> bool {
                return std::fwrite(data, 1, size, fp) == size;
            },
            [this, url, outPath, fp](const std::string& u, int code,
                                     const std::string& /*body*/,
                                     const std::string& err) {
                onDownloadDone(u, code, err, outPath, fp);
            },
            [url](const std::string& /*u*/,
                  curl_off_t total, curl_off_t now) {
                if (total > 0) {
                    int pct = static_cast<int>(now * 100 / total);
                    LOGI("CurlHttpApp: download %s  %lld / %lld bytes (%d%%)",
                         url.c_str(),
                         static_cast<long long>(now),
                         static_cast<long long>(total),
                         pct);
                } else {
                    LOGI("CurlHttpApp: download %s  %lld bytes received",
                         url.c_str(),
                         static_cast<long long>(now));
                }
            });
    }

    for (std::size_t i = 0; i < posts.size(); ++i) {
        const PostSpec& spec = posts[i];
        std::string body = spec.body;
        if (body.empty() && !fileBody.empty()) {
            body = fileBody;
        }
        if (body.empty()) {
            body = "{\"demo\":true}";
        }

        ext::EvHttpRequest req = buildPostRequest(spec, body);

        if (spec.stream) {
            LOGI("CurlHttpApp: queuing stream POST %s", spec.url.c_str());
            client_->requestStream(
                req,
                [](const char* data, size_t size) -> bool {
                    std::fwrite(data, 1, size, stdout);
                    return true;
                },
                [this, spec](const std::string& u, int code,
                             const std::string& /*body*/,
                             const std::string& err) {
                    if (!err.empty()) {
                        LOGE("CurlHttpApp: stream POST %s error=%s",
                             u.c_str(), err.c_str());
                    } else {
                        LOGI("CurlHttpApp: stream POST %s HTTP %d done",
                             u.c_str(), code);
                    }
                    onOneDone();
                });
        } else {
            LOGI("CurlHttpApp: queuing POST %s", spec.url.c_str());
            client_->request(req, [this](const std::string& u, int code,
                                         const std::string& body,
                                         const std::string& err) {
                onRequestDone(u, code, body, err);
            });
        }
    }
}

void CurlHttpApp::onStop() {
    for (std::map<std::string, FILE*>::iterator it = downloadFiles_.begin();
         it != downloadFiles_.end(); ++it) {
        if (it->second) {
            std::fclose(it->second);
        }
    }
    downloadFiles_.clear();

    client_.reset();
    curl_global_cleanup();
    LOGI("CurlHttpApp: stopped");
}

// ---------------------------------------------------------------------------
// request completion
// ---------------------------------------------------------------------------

void CurlHttpApp::onRequestDone(const std::string& url,
                                 int                httpCode,
                                 const std::string& body,
                                 const std::string& error) {
    if (!error.empty()) {
        LOGE("CurlHttpApp: %s  error=%s", url.c_str(), error.c_str());
    } else {
        std::string preview = body.substr(0, 120);
        if (body.size() > 120) {
            preview += "...";
        }
        LOGI("CurlHttpApp: %s  HTTP %d  %zu bytes  preview: %s",
             url.c_str(), httpCode, body.size(), preview.c_str());
    }

    onOneDone();
}

void CurlHttpApp::onDownloadDone(const std::string& url,
                                  int                httpCode,
                                  const std::string& error,
                                  const std::string& outPath,
                                  FILE*              fp) {
    std::fclose(fp);
    downloadFiles_.erase(url);

    if (!error.empty()) {
        LOGE("CurlHttpApp: download %s  error=%s", url.c_str(), error.c_str());
    } else {
        long fileSize = 0;
        FILE* f = std::fopen(outPath.c_str(), "rb");
        if (f) {
            std::fseek(f, 0, SEEK_END);
            fileSize = std::ftell(f);
            std::fclose(f);
        }
        LOGI("CurlHttpApp: download %s  HTTP %d  saved %ld bytes -> %s",
             url.c_str(), httpCode, fileSize, outPath.c_str());
    }

    onOneDone();
}

void CurlHttpApp::onOneDone() {
    if (--pending_ <= 0) {
        LOGI("CurlHttpApp: all requests done, quitting");
        quit();
    }
}

}  // namespace example
}  // namespace cppev

int main(int argc, char* argv[]) {
    cppev::example::CurlHttpConfig cfg;
    cfg.parse(argc, argv);

    cppev::example::CurlHttpApp app(cfg);
    app.run();
    return 0;
}
