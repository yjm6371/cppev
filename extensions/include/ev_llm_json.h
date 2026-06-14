// ev_llm_json.h — OpenAI-compatible Chat Completions JSON helpers
#pragma once

#include <string>
#include <vector>

namespace cppev {
namespace ext {

class EvJsonDocument;

struct EvLlmToolCall {
    std::string id;
    std::string name;
    std::string arguments;  // raw JSON object string
};

struct EvLlmToolDef {
    std::string name;
    std::string description;
    std::string parametersJson;  // JSON Schema object fragment
};

struct EvLlmMessage {
    std::string               role;
    std::string               content;
    std::string               toolCallId;  // role == "tool"
    std::vector<EvLlmToolCall> toolCalls;   // role == "assistant"
};

struct EvLlmChatRequest {
    std::string               model;
    std::vector<EvLlmMessage> messages;
    std::vector<EvLlmToolDef> tools;
    std::string               toolChoice;  // "auto", "none", or tool name
    bool                      stream {false};
};

struct EvLlmChatResponse {
    std::string               content;
    std::string               finishReason;
    std::vector<EvLlmToolCall> toolCalls;
};

struct EvLlmToolCallDelta {
    int         index {-1};
    std::string id;
    std::string name;
    std::string arguments;  // fragment to append for this index
};

struct EvLlmStreamDelta {
    std::string                    content;
    std::string                    finishReason;
    std::vector<EvLlmToolCallDelta> toolCallDeltas;
    bool                           isDone {false};
};

// Merge incremental stream tool-call fragments into final tool calls.
class EvLlmStreamAccumulator {
public:
    void reset();

    // Applies one SSE delta; returns false on malformed input.
    bool applyDelta(const EvLlmStreamDelta& delta);

    const std::string& content() const { return content_; }
    const std::string& finishReason() const { return finishReason_; }
    const std::vector<EvLlmToolCall>& toolCalls() const { return toolCalls_; }
    bool isDone() const { return isDone_; }

private:
    std::string               content_;
    std::string               finishReason_;
    std::vector<EvLlmToolCall> toolCalls_;
    bool                      isDone_ {false};
};

bool buildChatRequestJson(const EvLlmChatRequest& req, std::string* out);
bool parseChatResponse(const std::string& body, EvLlmChatResponse* out);
bool parseStreamDelta(const std::string& sseDataPayload, EvLlmStreamDelta* out);
bool parseToolCalls(const EvJsonDocument& message,
                    std::vector<EvLlmToolCall>* out);

bool serializeMessagesJson(const std::vector<EvLlmMessage>& messages,
                           std::string* out);
bool parseMessagesJson(const std::string& json,
                       std::vector<EvLlmMessage>* out);

}  // namespace ext
}  // namespace cppev
