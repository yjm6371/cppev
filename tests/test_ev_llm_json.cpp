#include <gtest/gtest.h>

#include <ev_llm_json.h>

using cppev::ext::EvLlmChatRequest;
using cppev::ext::EvLlmChatResponse;
using cppev::ext::EvLlmMessage;
using cppev::ext::EvLlmStreamDelta;
using cppev::ext::EvLlmToolDef;
using cppev::ext::EvLlmToolCall;

TEST(EvLlmJsonTest, BuildChatRequest) {
    EvLlmChatRequest req;
    req.model = "gpt-4o-mini";
    req.stream = true;
    EvLlmMessage msg;
    msg.role = "user";
    msg.content = "hello";
    req.messages.push_back(msg);

    std::string json;
    ASSERT_TRUE(cppev::ext::buildChatRequestJson(req, &json));
    EXPECT_NE(json.find("\"model\":\"gpt-4o-mini\""), std::string::npos);
    EXPECT_NE(json.find("\"stream\":true"), std::string::npos);
    EXPECT_NE(json.find("\"content\":\"hello\""), std::string::npos);
}

TEST(EvLlmJsonTest, ParseChatResponse) {
    const std::string body =
        "{\"choices\":[{\"message\":{\"role\":\"assistant\","
        "\"content\":\"Hi there\"},\"finish_reason\":\"stop\"}]}";

    EvLlmChatResponse resp;
    ASSERT_TRUE(cppev::ext::parseChatResponse(body, &resp));
    EXPECT_EQ(resp.content, "Hi there");
    EXPECT_EQ(resp.finishReason, "stop");
}

TEST(EvLlmJsonTest, ParseStreamDelta) {
    const std::string payload =
        "{\"choices\":[{\"delta\":{\"content\":\"Hel\"},\"index\":0}]}";

    EvLlmStreamDelta delta;
    ASSERT_TRUE(cppev::ext::parseStreamDelta(payload, &delta));
    EXPECT_EQ(delta.content, "Hel");
    EXPECT_FALSE(delta.isDone);

    EvLlmStreamDelta doneDelta;
    ASSERT_TRUE(cppev::ext::parseStreamDelta("[DONE]", &doneDelta));
    EXPECT_TRUE(doneDelta.isDone);
}

TEST(EvLlmJsonTest, BuildChatRequestWithTools) {
    EvLlmChatRequest req;
    req.model = "gpt-4o-mini";
    req.toolChoice = "auto";

    EvLlmToolDef tool;
    tool.name = "get_status";
    tool.description = "Get device status";
    tool.parametersJson = "{\"type\":\"object\",\"properties\":{}}";
    req.tools.push_back(tool);

    EvLlmMessage user;
    user.role = "user";
    user.content = "status?";
    req.messages.push_back(user);

    std::string json;
    ASSERT_TRUE(cppev::ext::buildChatRequestJson(req, &json));
    EXPECT_NE(json.find("\"tool_choice\":\"auto\""), std::string::npos);
    EXPECT_NE(json.find("\"get_status\""), std::string::npos);
}

TEST(EvLlmJsonTest, ParseChatResponseToolCalls) {
    const std::string body =
        "{\"choices\":[{\"message\":{\"role\":\"assistant\",\"content\":null,"
        "\"tool_calls\":[{\"id\":\"call_1\",\"type\":\"function\","
        "\"function\":{\"name\":\"get_status\",\"arguments\":\"{}\"}}]},"
        "\"finish_reason\":\"tool_calls\"}]}";

    EvLlmChatResponse resp;
    ASSERT_TRUE(cppev::ext::parseChatResponse(body, &resp));
    EXPECT_EQ(resp.finishReason, "tool_calls");
    ASSERT_EQ(resp.toolCalls.size(), 1u);
    EXPECT_EQ(resp.toolCalls[0].name, "get_status");
}

TEST(EvLlmJsonTest, StreamToolCallAccumulator) {
    cppev::ext::EvLlmStreamAccumulator acc;

    EvLlmStreamDelta d1;
    const std::string payload1 =
        R"json({"choices":[{"delta":{"tool_calls":[{"index":0,"id":"call_1","function":{"name":"get_status","arguments":"{\"uptime\":"}}]}}]})json";
    ASSERT_TRUE(cppev::ext::parseStreamDelta(payload1, &d1));
    ASSERT_TRUE(acc.applyDelta(d1));

    EvLlmStreamDelta d2;
    const std::string payload2 =
        R"json({"choices":[{"delta":{"tool_calls":[{"index":0,"function":{"arguments":"3600}"}}]}}]})json";
    ASSERT_TRUE(cppev::ext::parseStreamDelta(payload2, &d2));
    ASSERT_TRUE(acc.applyDelta(d2));

    ASSERT_EQ(acc.toolCalls().size(), 1u);
    EXPECT_EQ(acc.toolCalls()[0].name, "get_status");
    EXPECT_EQ(acc.toolCalls()[0].arguments, "{\"uptime\":3600}");
}

TEST(EvLlmJsonTest, SerializeParseMessagesRoundTrip) {
    EvLlmMessage user;
    user.role = "user";
    user.content = "hello";

    EvLlmMessage assistant;
    assistant.role = "assistant";
    assistant.content = "hi";
    EvLlmToolCall tc;
    tc.id = "call_1";
    tc.name = "get_status";
    tc.arguments = "{}";
    assistant.toolCalls.push_back(tc);

    EvLlmMessage tool;
    tool.role = "tool";
    tool.toolCallId = "call_1";
    tool.content = "{\"ok\":true}";

    std::vector<EvLlmMessage> messages;
    messages.push_back(user);
    messages.push_back(assistant);
    messages.push_back(tool);

    std::string json;
    ASSERT_TRUE(cppev::ext::serializeMessagesJson(messages, &json));

    std::vector<EvLlmMessage> parsed;
    ASSERT_TRUE(cppev::ext::parseMessagesJson(json, &parsed));
    ASSERT_EQ(parsed.size(), 3u);
    EXPECT_EQ(parsed[0].role, "user");
    EXPECT_EQ(parsed[1].toolCalls.size(), 1u);
    EXPECT_EQ(parsed[1].toolCalls[0].name, "get_status");
    EXPECT_EQ(parsed[2].toolCallId, "call_1");
}
