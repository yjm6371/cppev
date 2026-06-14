#include "llm_stream_demo.h"

#include <ev_logger.h>

#include <curl/curl.h>

#include <cstdio>

namespace cppev {
namespace example {

// ---------------------------------------------------------------------------
// construction / destruction
// ---------------------------------------------------------------------------

LlmStreamDemoApp::LlmStreamDemoApp(const LlmDemoConfig& cfg)
    : framework::EvApp(cfg)
    , cfg_(cfg)
{}

LlmStreamDemoApp::~LlmStreamDemoApp() {}

// ---------------------------------------------------------------------------
// lifecycle
// ---------------------------------------------------------------------------

void LlmStreamDemoApp::onStart() {
    if (cfg_.mock()) {
        runMock();
        queueInLoop([this]() { quit(); });
        return;
    }

    if (cfg_.url().empty() || cfg_.apiKey().empty()) {
        LOGW("LlmStreamDemo: --url and --api-key required (or use --mock)");
        queueInLoop([this]() { quit(); });
        return;
    }

    curl_global_init(CURL_GLOBAL_ALL);
    client_.reset(new ext::EvHttpClient(loop()));

    ext::EvLlmChatRequest llmReq;
    llmReq.model = cfg_.model();
    llmReq.stream = true;
    ext::EvLlmMessage msg;
    msg.role = "user";
    msg.content = cfg_.prompt();
    llmReq.messages.push_back(msg);

    std::string body;
    if (!ext::buildChatRequestJson(llmReq, &body)) {
        LOGE("LlmStreamDemo: buildChatRequestJson failed");
        queueInLoop([this]() { quit(); });
        return;
    }

    ext::EvHttpRequest httpReq;
    httpReq.method = "POST";
    httpReq.url = cfg_.url();
    httpReq.body = body;
    httpReq.headers["Authorization"] = "Bearer " + cfg_.apiKey();
    httpReq.headers["Content-Type"] = "application/json";
    httpReq.totalTimeoutSec = 120;

    parser_.setDataCallback([this](const std::string& payload) {
        ext::EvLlmStreamDelta delta;
        if (ext::parseStreamDelta(payload, &delta) && !delta.content.empty()) {
            std::fwrite(delta.content.data(), 1, delta.content.size(), stdout);
            std::fflush(stdout);
        }
    });

    LOGI("LlmStreamDemo: streaming POST %s", httpReq.url.c_str());
    client_->requestStream(
        httpReq,
        [this](const char* data, std::size_t len) {
            return parser_.feed(data, len);
        },
        [this](const std::string& url, int code,
               const std::string& /*body*/, const std::string& err) {
            if (!err.empty()) {
                LOGE("LlmStreamDemo: %s error=%s", url.c_str(), err.c_str());
            } else {
                LOGI("LlmStreamDemo: %s HTTP %d done", url.c_str(), code);
            }
            std::putchar('\n');
            quit();
        });
}

void LlmStreamDemoApp::onStop() {
    client_.reset();
    if (!cfg_.mock()) {
        curl_global_cleanup();
    }
}

// ---------------------------------------------------------------------------
// mock fixture
// ---------------------------------------------------------------------------

void LlmStreamDemoApp::runMock() {
    static const char kFixture[] =
        "data: {\"choices\":[{\"delta\":{\"content\":\"Hello\"}}]}\n\n"
        "data: {\"choices\":[{\"delta\":{\"content\":\" world\"}}]}\n\n"
        "data: [DONE]\n\n";

    ext::EvSseParser parser;
    parser.setDataCallback([](const std::string& payload) {
        ext::EvLlmStreamDelta delta;
        if (ext::parseStreamDelta(payload, &delta) && !delta.content.empty()) {
            std::fwrite(delta.content.data(), 1, delta.content.size(), stdout);
        }
    });

    parser.feed(kFixture, sizeof(kFixture) - 1);
    std::putchar('\n');
    LOGI("LlmStreamDemo: mock stream complete");
}

}  // namespace example
}  // namespace cppev

int main(int argc, char* argv[]) {
    cppev::example::LlmDemoConfig cfg;
    cfg.parse(argc, argv);

    cppev::example::LlmStreamDemoApp app(cfg);
    app.run();
    return 0;
}
