#include <ev_llm_json.h>

#include <ev_json.h>

#include <cstddef>

namespace cppev {
namespace ext {

namespace {

bool finishBuilder(EvJsonBuilder& builder, std::string* out) {
    return builder.finish(out);
}

void writeFunctionObject(EvJsonBuilder& builder,
                         const std::string& name,
                         const std::string& arguments) {
    EvJsonBuilder fnBuilder;
    fnBuilder.beginObject();
    fnBuilder.addString("name", name);
    fnBuilder.addString("arguments", arguments);
    fnBuilder.endObject();
    std::string fnJson;
    if (finishBuilder(fnBuilder, &fnJson)) {
        builder.addRawJson("function", fnJson);
    }
}

void writeToolFunctionDef(EvJsonBuilder& builder, const EvLlmToolDef& tool) {
    EvJsonBuilder fnBuilder;
    fnBuilder.beginObject();
    fnBuilder.addString("name", tool.name);
    fnBuilder.addString("description", tool.description);
    if (!tool.parametersJson.empty()) {
        fnBuilder.addRawJson("parameters", tool.parametersJson);
    } else {
        fnBuilder.addRawJson("parameters", "{}");
    }
    fnBuilder.endObject();
    std::string fnJson;
    if (finishBuilder(fnBuilder, &fnJson)) {
        builder.addRawJson("function", fnJson);
    }
}

void writeMessage(EvJsonBuilder& builder, const EvLlmMessage& msg) {
    builder.beginObject();
    builder.addString("role", msg.role);

    if (msg.role == "tool") {
        builder.addString("content", msg.content);
        if (!msg.toolCallId.empty()) {
            builder.addString("tool_call_id", msg.toolCallId);
        }
    } else if (msg.role == "assistant" && !msg.toolCalls.empty()) {
        if (!msg.content.empty()) {
            builder.addString("content", msg.content);
        } else {
            builder.addNull("content");
        }

        builder.beginArray("tool_calls");
        for (std::size_t i = 0; i < msg.toolCalls.size(); ++i) {
            const EvLlmToolCall& tc = msg.toolCalls[i];
            builder.beginObject();
            builder.addString("id", tc.id);
            builder.addString("type", "function");
            writeFunctionObject(builder, tc.name, tc.arguments);
            builder.endObject();
        }
        builder.endArray();
    } else {
        builder.addString("content", msg.content);
    }

    builder.endObject();
}

bool parseToolCallObject(const EvJsonDocument& tcDoc, EvLlmToolCall* out) {
    if (!out) {
        return false;
    }

    out->id.clear();
    out->name.clear();
    out->arguments.clear();

    tcDoc.getString("id", &out->id);

    EvJsonDocument function;
    if (!tcDoc.getObject("function", &function)) {
        return false;
    }

    if (!function.getString("name", &out->name)) {
        return false;
    }

    function.getString("arguments", &out->arguments);
    return true;
}

bool parseMessageObject(const EvJsonDocument& msgDoc, EvLlmMessage* out) {
    if (!out) {
        return false;
    }

    out->role.clear();
    out->content.clear();
    out->toolCallId.clear();
    out->toolCalls.clear();

    if (!msgDoc.getString("role", &out->role)) {
        return false;
    }

    if (out->role == "tool") {
        msgDoc.getString("content", &out->content);
        msgDoc.getString("tool_call_id", &out->toolCallId);
        return true;
    }

    if (out->role == "assistant") {
        msgDoc.getString("content", &out->content);
        if (!parseToolCalls(msgDoc, &out->toolCalls)) {
            return false;
        }
        return true;
    }

    msgDoc.getString("content", &out->content);
    return true;
}

bool parseToolCallDeltaObject(const EvJsonDocument& tcDoc,
                              EvLlmToolCallDelta* out) {
    if (!out) {
        return false;
    }

    out->id.clear();
    out->name.clear();
    out->arguments.clear();
    out->index = -1;

    int index = 0;
    if (tcDoc.getInt("index", &index)) {
        out->index = index;
    }

    tcDoc.getString("id", &out->id);

    EvJsonDocument function;
    if (!tcDoc.getObject("function", &function)) {
        return true;
    }

    function.getString("name", &out->name);
    function.getString("arguments", &out->arguments);
    return true;
}

void ensureToolCallSlot(std::vector<EvLlmToolCall>* toolCalls, int index) {
    if (!toolCalls || index < 0) {
        return;
    }

    const std::size_t need =
        static_cast<std::size_t>(index) + 1;
    while (toolCalls->size() < need) {
        toolCalls->push_back(EvLlmToolCall());
    }
}

}  // namespace

bool buildChatRequestJson(const EvLlmChatRequest& req, std::string* out) {
    if (!out || req.model.empty()) {
        return false;
    }

    EvJsonBuilder builder;
    builder.beginObject();
    builder.addString("model", req.model);
    builder.beginArray("messages");

    for (std::size_t i = 0; i < req.messages.size(); ++i) {
        writeMessage(builder, req.messages[i]);
    }

    builder.endArray();

    if (!req.tools.empty()) {
        builder.beginArray("tools");
        for (std::size_t i = 0; i < req.tools.size(); ++i) {
            const EvLlmToolDef& tool = req.tools[i];
            builder.beginObject();
            builder.addString("type", "function");
            writeToolFunctionDef(builder, tool);
            builder.endObject();
        }
        builder.endArray();

        if (!req.toolChoice.empty()) {
            builder.addString("tool_choice", req.toolChoice);
        }
    }

    builder.addBool("stream", req.stream);
    builder.endObject();

    return builder.finish(out);
}

bool parseToolCalls(const EvJsonDocument& message,
                    std::vector<EvLlmToolCall>* out) {
    if (!out) {
        return false;
    }

    out->clear();

    EvJsonDocument toolCalls;
    if (!message.getArray("tool_calls", &toolCalls)) {
        return true;
    }

    const std::size_t count = toolCalls.arraySize();
    for (std::size_t i = 0; i < count; ++i) {
        EvJsonDocument tcDoc;
        if (!toolCalls.getArrayItem(i, &tcDoc)) {
            return false;
        }

        EvLlmToolCall tc;
        if (!parseToolCallObject(tcDoc, &tc)) {
            return false;
        }
        out->push_back(tc);
    }

    return true;
}

bool parseChatResponse(const std::string& body, EvLlmChatResponse* out) {
    if (!out) {
        return false;
    }

    out->content.clear();
    out->finishReason.clear();
    out->toolCalls.clear();

    EvJsonDocument doc;
    if (!EvJsonDocument::parse(body, &doc)) {
        return false;
    }

    EvJsonDocument choices;
    if (!doc.getArray("choices", &choices)) {
        return false;
    }

    EvJsonDocument choice0;
    if (!choices.getArrayItem(0, &choice0)) {
        return false;
    }

    EvJsonDocument message;
    if (!choice0.getObject("message", &message)) {
        return false;
    }

    message.getString("content", &out->content);
    choice0.getString("finish_reason", &out->finishReason);

    if (!parseToolCalls(message, &out->toolCalls)) {
        return false;
    }

    return !out->content.empty() || !out->toolCalls.empty();
}

bool parseStreamDelta(const std::string& sseDataPayload, EvLlmStreamDelta* out) {
    if (!out) {
        return false;
    }

    out->content.clear();
    out->finishReason.clear();
    out->toolCallDeltas.clear();
    out->isDone = false;

    if (sseDataPayload == "[DONE]") {
        out->isDone = true;
        return true;
    }

    EvJsonDocument doc;
    if (!EvJsonDocument::parse(sseDataPayload, &doc)) {
        return false;
    }

    EvJsonDocument choices;
    if (!doc.getArray("choices", &choices)) {
        return false;
    }

    EvJsonDocument choice0;
    if (!choices.getArrayItem(0, &choice0)) {
        return false;
    }

    EvJsonDocument delta;
    if (choice0.getObject("delta", &delta)) {
        delta.getString("content", &out->content);

        EvJsonDocument toolCalls;
        if (delta.getArray("tool_calls", &toolCalls)) {
            const std::size_t count = toolCalls.arraySize();
            for (std::size_t i = 0; i < count; ++i) {
                EvJsonDocument tcDoc;
                if (!toolCalls.getArrayItem(i, &tcDoc)) {
                    return false;
                }

                EvLlmToolCallDelta tcDelta;
                if (!parseToolCallDeltaObject(tcDoc, &tcDelta)) {
                    return false;
                }
                out->toolCallDeltas.push_back(tcDelta);
            }
        }
    }

    choice0.getString("finish_reason", &out->finishReason);

    if (!out->finishReason.empty()) {
        out->isDone = true;
    }

    return true;
}

bool serializeMessagesJson(const std::vector<EvLlmMessage>& messages,
                           std::string* out) {
    if (!out) {
        return false;
    }

    EvJsonBuilder builder;
    builder.beginArray();
    for (std::size_t i = 0; i < messages.size(); ++i) {
        writeMessage(builder, messages[i]);
    }
    builder.endArray();
    return builder.finish(out);
}

bool parseMessagesJson(const std::string& json,
                       std::vector<EvLlmMessage>* out) {
    if (!out) {
        return false;
    }

    out->clear();

    EvJsonDocument doc;
    if (!EvJsonDocument::parse(json, &doc) || !doc.isArray()) {
        return false;
    }

    const std::size_t count = doc.arraySize();
    for (std::size_t i = 0; i < count; ++i) {
        EvJsonDocument msgDoc;
        if (!doc.getArrayItem(i, &msgDoc)) {
            return false;
        }

        EvLlmMessage msg;
        if (!parseMessageObject(msgDoc, &msg)) {
            return false;
        }
        out->push_back(msg);
    }

    return true;
}

void EvLlmStreamAccumulator::reset() {
    content_.clear();
    finishReason_.clear();
    toolCalls_.clear();
    isDone_ = false;
}

bool EvLlmStreamAccumulator::applyDelta(const EvLlmStreamDelta& delta) {
    if (!delta.content.empty()) {
        content_ += delta.content;
    }

    for (std::size_t i = 0; i < delta.toolCallDeltas.size(); ++i) {
        const EvLlmToolCallDelta& tcDelta = delta.toolCallDeltas[i];
        const int index = tcDelta.index >= 0
                              ? tcDelta.index
                              : static_cast<int>(toolCalls_.size());

        ensureToolCallSlot(&toolCalls_, index);
        EvLlmToolCall& slot = toolCalls_[static_cast<std::size_t>(index)];

        if (!tcDelta.id.empty()) {
            slot.id = tcDelta.id;
        }
        if (!tcDelta.name.empty()) {
            slot.name = tcDelta.name;
        }
        if (!tcDelta.arguments.empty()) {
            slot.arguments += tcDelta.arguments;
        }
    }

    if (!delta.finishReason.empty()) {
        finishReason_ = delta.finishReason;
    }

    if (delta.isDone) {
        isDone_ = true;
    }

    return true;
}

}  // namespace ext
}  // namespace cppev
