// curl_http.h — concurrent HTTP GET / download / POST example built on EvHttpClient
//
// CurlHttpApp demonstrates EvHttpClient modes:
//
//   --url=URL              GET, buffer full response, print preview
//   --download=URL         GET stream to local file
//   --post=URL             POST with JSON body (LLM-style headers demo)
//   --stream-post=URL      POST stream, print chunks as they arrive
//   --header=Name:Value    custom header (repeatable; applies to --post/--stream-post)
//   --body=STRING          request body for --post / --stream-post
//   --body-file=PATH       read request body from file
//
// Usage:
//   ./curl_http --url=https://example.com
//   ./curl_http --post=https://httpbin.org/post
//       --header=Content-Type:application/json --body='{"model":"demo"}'
//   ./curl_http --stream-post=https://httpbin.org/post --body='{"stream":true}'
#pragma once

#include <ev_http_client.h>
#include <ev_app.h>
#include <ev_config.h>

#include <cstdio>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace cppev {
namespace example {

struct PostSpec {
    std::string url;
    std::string body;
    bool        stream {false};
};

// ---------------------------------------------------------------------------
// CurlHttpConfig
// ---------------------------------------------------------------------------

class CurlHttpConfig : public framework::EvConfig {
public:
    const std::vector<std::string>& urls()        const { return urls_;        }
    const std::vector<std::string>& downloads()   const { return downloads_;   }
    const std::vector<PostSpec>&    posts()       const { return posts_;       }
    const std::vector<std::string>& headers()     const { return headers_;     }
    const std::string&              bodyFromFile() const { return bodyFromFile_; }

    void setPendingBody(const std::string& body) { pendingBody_ = body; }

protected:
    void printUsage() const override {
        framework::EvConfig::printUsage();
        std::puts("  --url=URL           URL to GET (may repeat)");
        std::puts("  --download=URL      URL to stream to a local file (may repeat)");
        std::puts("  --post=URL          POST URL with buffered response (may repeat)");
        std::puts("  --stream-post=URL   POST URL with streamed response (may repeat)");
        std::puts("  --header=K:V        custom header for POST modes (may repeat)");
        std::puts("  --body=STRING       request body for the next --post/--stream-post");
        std::puts("  --body-file=PATH    read request body from file for next POST");
    }

    bool parseOption(const std::string& key,
                     const std::string& value) override {
        if (key == "url") {
            urls_.push_back(value);
            return true;
        }
        if (key == "download") {
            downloads_.push_back(value);
            return true;
        }
        if (key == "post") {
            PostSpec spec;
            spec.url  = value;
            spec.body = pendingBody_;
            posts_.push_back(spec);
            pendingBody_.clear();
            return true;
        }
        if (key == "stream-post") {
            PostSpec spec;
            spec.url    = value;
            spec.body   = pendingBody_;
            spec.stream = true;
            posts_.push_back(spec);
            pendingBody_.clear();
            return true;
        }
        if (key == "header") {
            headers_.push_back(value);
            return true;
        }
        if (key == "body") {
            pendingBody_ = value;
            return true;
        }
        if (key == "body-file") {
            bodyFromFile_ = value;
            return true;
        }
        return framework::EvConfig::parseOption(key, value);
    }

private:
    std::vector<std::string> urls_;
    std::vector<std::string> downloads_;
    std::vector<PostSpec>    posts_;
    std::vector<std::string> headers_;
    std::string              bodyFromFile_;
    std::string              pendingBody_;
};

// ---------------------------------------------------------------------------
// CurlHttpApp
// ---------------------------------------------------------------------------

class CurlHttpApp : public framework::EvApp {
public:
    explicit CurlHttpApp(const CurlHttpConfig& cfg);
    ~CurlHttpApp();

    CurlHttpApp(const CurlHttpApp&)            = delete;
    CurlHttpApp& operator=(const CurlHttpApp&) = delete;

protected:
    void onStart() override;
    void onStop()  override;

private:
    std::string uniqueOutputFilename(const std::string& url);
    std::string loadBodyFromFile(const std::string& path);
    ext::EvHttpRequest buildPostRequest(const PostSpec& spec, const std::string& body);

    void onRequestDone(const std::string& url,
                       int                httpCode,
                       const std::string& body,
                       const std::string& error);

    void onDownloadDone(const std::string& url,
                        int                httpCode,
                        const std::string& error,
                        const std::string& outPath,
                        FILE*              fp);

    void onOneDone();

    CurlHttpConfig                      cfg_;
    std::unique_ptr<ext::EvHttpClient>  client_;
    int                                 pending_ {0};

    std::map<std::string, FILE*>        downloadFiles_;
    std::set<std::string>               usedFilenames_;
};

}  // namespace example
}  // namespace cppev
