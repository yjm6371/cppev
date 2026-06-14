// ev_json.h — thin C++11 wrapper around vendored cJSON
//
// Integral JSON numbers are exposed as int.  cJSON stores numbers as double
// internally; values beyond 2^53 may lose precision.  uint64_t is not supported.
#pragma once

#include <cstddef>
#include <memory>
#include <string>

namespace cppev {
namespace ext {

class EvJsonDocument {
public:
    EvJsonDocument();
    ~EvJsonDocument();

    EvJsonDocument(EvJsonDocument&& other);
    EvJsonDocument& operator=(EvJsonDocument&& other);

    EvJsonDocument(const EvJsonDocument&)            = delete;
    EvJsonDocument& operator=(const EvJsonDocument&) = delete;

    static bool parse(const char* text, std::size_t len, EvJsonDocument* out);
    static bool parse(const std::string& text, EvJsonDocument* out);

    bool isObject() const;
    bool isArray() const;
    std::size_t arraySize() const;

    bool getString(const char* key, std::string* out) const;
    bool getInt(const char* key, int* out) const;
    bool getBool(const char* key, bool* out) const;
    bool getObject(const char* key, EvJsonDocument* out) const;
    bool getArray(const char* key, EvJsonDocument* out) const;
    bool getArrayItem(std::size_t index, EvJsonDocument* out) const;

    std::string toString(bool pretty = false) const;

private:
    struct Impl;
    friend class EvJsonBuilder;
    explicit EvJsonDocument(Impl* impl);

    std::unique_ptr<Impl> impl_;
};

class EvJsonBuilder {
public:
    EvJsonBuilder();
    ~EvJsonBuilder();

    EvJsonBuilder(const EvJsonBuilder&)            = delete;
    EvJsonBuilder& operator=(const EvJsonBuilder&) = delete;

    void reset();
    void beginObject();
    void endObject();
    void beginArray(const char* key = nullptr);
    void endArray();
    void addString(const char* key, const std::string& value);
    void addInt(const char* key, int value);
    void addBool(const char* key, bool value);
    void addNull(const char* key);
    void addRawJson(const char* key, const std::string& jsonFragment);

    bool finish(std::string* out) const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace ext
}  // namespace cppev
