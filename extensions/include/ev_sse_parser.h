// ev_sse_parser.h — incremental Server-Sent Events line parser
//
// Parses OpenAI-style SSE streams: "data: {...}" lines and "data: [DONE]".
#pragma once

#include <functional>
#include <string>

namespace cppev {
namespace ext {

using SseDataCallback = std::function<void(const std::string& payload)>;
using SseDoneCallback = std::function<void()>;

class EvSseParser {
public:
    EvSseParser();

    void setDataCallback(SseDataCallback cb);
    void setDoneCallback(SseDoneCallback cb);

    // Returns false when a callback returns false (caller may abort HTTP transfer).
    bool feed(const char* data, std::size_t len);

    void reset();

private:
    void processLine(const std::string& line);
    static std::string trimCr(const std::string& line);

    SseDataCallback dataCb_;
    SseDoneCallback doneCb_;
    std::string     lineBuffer_;
};

}  // namespace ext
}  // namespace cppev
