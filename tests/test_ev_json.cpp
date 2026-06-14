#include <gtest/gtest.h>

#include <ev_json.h>

using cppev::ext::EvJsonBuilder;
using cppev::ext::EvJsonDocument;

TEST(EvJsonTest, ParseAndGetFields) {
    const std::string json = "{\"name\":\"cppev\",\"count\":3,\"ok\":true}";

    EvJsonDocument doc;
    ASSERT_TRUE(EvJsonDocument::parse(json, &doc));
    ASSERT_TRUE(doc.isObject());

    std::string name;
    ASSERT_TRUE(doc.getString("name", &name));
    EXPECT_EQ(name, "cppev");

    int count = 0;
    ASSERT_TRUE(doc.getInt("count", &count));
    EXPECT_EQ(count, 3);

    bool ok = false;
    ASSERT_TRUE(doc.getBool("ok", &ok));
    EXPECT_TRUE(ok);
}

TEST(EvJsonTest, BuildRoundTrip) {
    EvJsonBuilder builder;
    builder.beginObject();
    builder.addString("role", "user");
    builder.addInt("n", 42);
    builder.endObject();

    std::string out;
    ASSERT_TRUE(builder.finish(&out));

    EvJsonDocument doc;
    ASSERT_TRUE(EvJsonDocument::parse(out, &doc));

    std::string role;
    ASSERT_TRUE(doc.getString("role", &role));
    EXPECT_EQ(role, "user");

    int n = 0;
    ASSERT_TRUE(doc.getInt("n", &n));
    EXPECT_EQ(n, 42);
}

TEST(EvJsonTest, NestedObjectAndArray) {
    EvJsonBuilder builder;
    builder.beginObject();
    builder.beginArray("items");
    builder.beginObject();
    builder.addString("id", "a");
    builder.endObject();
    builder.endArray();
    builder.endObject();

    std::string out;
    ASSERT_TRUE(builder.finish(&out));

    EvJsonDocument doc;
    ASSERT_TRUE(EvJsonDocument::parse(out, &doc));

    EvJsonDocument items;
    ASSERT_TRUE(doc.getArray("items", &items));
    EXPECT_EQ(items.arraySize(), 1U);

    EvJsonDocument item0;
    ASSERT_TRUE(items.getArrayItem(0, &item0));
    std::string id;
    ASSERT_TRUE(item0.getString("id", &id));
    EXPECT_EQ(id, "a");
}
