// llm_stream_demo.h — EvHttpClient + EvSseParser + LLM JSON helpers demo
//
// Demonstrates wiring requestStream(), EvSseParser, and parseStreamDelta()
// for OpenAI-compatible chat completion streaming.
//
// Usage:
//   ./llm_stream_demo --mock
//   ./llm_stream_demo --url=https://api.openai.com/v1/chat/completions
//       --api-key=KEY --model=gpt-4o-mini --prompt="Hello"
#pragma once

#include <cppev_curl.h>
#include <cppev_json.h>
#include <ev_app.h>
#include <ev_config.h>

#include <cstdio>
#include <memory>
#include <string>

namespace cppev {
namespace example {

// ---------------------------------------------------------------------------
// LlmDemoConfig
// ---------------------------------------------------------------------------

class LlmDemoConfig : public framework::EvConfig {
public:
    bool mock() const { return mock_; }
    const std::string& url() const { return url_; }
    const std::string& apiKey() const { return apiKey_; }
    const std::string& model() const { return model_; }
    const std::string& prompt() const { return prompt_; }

protected:
    void printUsage() const override {
        framework::EvConfig::printUsage();
        std::puts("  --mock              run offline SSE/JSON fixture");
        std::puts("  --url=URL           chat completions endpoint");
        std::puts("  --api-key=KEY       bearer token");
        std::puts("  --model=NAME        model name (default: gpt-4o-mini)");
        std::puts("  --prompt=TEXT       user prompt");
    }

    bool parseOption(const std::string& key,
                     const std::string& value) override {
        if (key == "mock") {
            mock_ = true;
            return true;
        }
        if (key == "url") {
            url_ = value;
            return true;
        }
        if (key == "api-key") {
            apiKey_ = value;
            return true;
        }
        if (key == "model") {
            model_ = value;
            return true;
        }
        if (key == "prompt") {
            prompt_ = value;
            return true;
        }
        return framework::EvConfig::parseOption(key, value);
    }

private:
    bool        mock_ {false};
    std::string url_;
    std::string apiKey_;
    std::string model_  {"gpt-4o-mini"};
    std::string prompt_ {"Hello"};
};

// ---------------------------------------------------------------------------
// LlmStreamDemoApp
// ---------------------------------------------------------------------------

class LlmStreamDemoApp : public framework::EvApp {
public:
    explicit LlmStreamDemoApp(const LlmDemoConfig& cfg);
    ~LlmStreamDemoApp();

    LlmStreamDemoApp(const LlmStreamDemoApp&)            = delete;
    LlmStreamDemoApp& operator=(const LlmStreamDemoApp&) = delete;

protected:
    void onStart() override;
    void onStop()  override;

private:
    void runMock();

    LlmDemoConfig                      cfg_;
    std::unique_ptr<ext::EvHttpClient> client_;
    ext::EvSseParser                   parser_;
};

}  // namespace example
}  // namespace cppev
