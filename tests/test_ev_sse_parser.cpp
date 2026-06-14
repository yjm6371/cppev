#include <gtest/gtest.h>

#include <ev_sse_parser.h>

#include <cstring>
#include <string>
#include <vector>

using cppev::ext::EvSseParser;

TEST(EvSseParserTest, SingleChunkLines) {
    EvSseParser parser;
    std::vector<std::string> payloads;

    parser.setDataCallback([&payloads](const std::string& payload) {
        payloads.push_back(payload);
    });

    const char* input =
        "data: {\"a\":1}\n\n"
        "data: [DONE]\n";

    ASSERT_TRUE(parser.feed(input, std::strlen(input)));

    ASSERT_EQ(payloads.size(), 1U);
    EXPECT_EQ(payloads[0], "{\"a\":1}");
}

TEST(EvSseParserTest, SplitAcrossChunks) {
    EvSseParser parser;
    std::vector<std::string> payloads;

    parser.setDataCallback([&payloads](const std::string& payload) {
        payloads.push_back(payload);
    });

    const char* part1 = "data: {\"hel";
    const char* part2 = "lo\":true}\n";

    ASSERT_TRUE(parser.feed(part1, std::strlen(part1)));
    ASSERT_TRUE(parser.feed(part2, std::strlen(part2)));

    ASSERT_EQ(payloads.size(), 1U);
    EXPECT_EQ(payloads[0], "{\"hello\":true}");
}

TEST(EvSseParserTest, IgnoreCommentLines) {
    EvSseParser parser;
    std::vector<std::string> payloads;
    bool done = false;

    parser.setDataCallback([&payloads](const std::string& payload) {
        payloads.push_back(payload);
    });
    parser.setDoneCallback([&done]() { done = true; });

    const char* input = ": keep-alive\n\ndata: ok\n\ndata: [DONE]\n";
    ASSERT_TRUE(parser.feed(input, std::strlen(input)));

    ASSERT_EQ(payloads.size(), 1U);
    EXPECT_EQ(payloads[0], "ok");
    EXPECT_TRUE(done);
}
