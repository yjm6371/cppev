#include <ev_json.h>

#include <ev_logger.h>

#include <cJSON.h>

#include <cmath>
#include <cstring>
#include <vector>

namespace cppev {
namespace ext {

namespace {

struct cJsonDeleter {
    void operator()(cJSON* node) const {
        if (node) {
            cJSON_Delete(node);
        }
    }
};

typedef std::unique_ptr<cJSON, cJsonDeleter> CJsonPtr;

bool isWholeNumber(double value) {
    return std::floor(value) == value;
}

}  // namespace

struct EvJsonDocument::Impl {
    cJSON* root {nullptr};
};

// ---------------------------------------------------------------------------
// EvJsonDocument
// ---------------------------------------------------------------------------

EvJsonDocument::EvJsonDocument()
    : impl_(new Impl())
{}

EvJsonDocument::~EvJsonDocument() {}

EvJsonDocument::EvJsonDocument(EvJsonDocument&& other)
    : impl_(other.impl_.release())
{}

EvJsonDocument& EvJsonDocument::operator=(EvJsonDocument&& other) {
    impl_.reset(other.impl_.release());
    return *this;
}

EvJsonDocument::EvJsonDocument(Impl* impl)
    : impl_(impl)
{}

bool EvJsonDocument::parse(const char* text, std::size_t len, EvJsonDocument* out) {
    if (!text || !out) {
        return false;
    }

    cJSON* root = cJSON_ParseWithLength(text, len);
    if (!root) {
        const char* err = cJSON_GetErrorPtr();
        if (err) {
            LOGE("EvJsonDocument: parse error near: %s", err);
        }
        return false;
    }

    Impl* impl = new Impl();
    impl->root = root;
    out->impl_.reset(impl);
    return true;
}

bool EvJsonDocument::parse(const std::string& text, EvJsonDocument* out) {
    return parse(text.data(), text.size(), out);
}

bool EvJsonDocument::isObject() const {
    return impl_->root && cJSON_IsObject(impl_->root);
}

bool EvJsonDocument::isArray() const {
    return impl_->root && cJSON_IsArray(impl_->root);
}

std::size_t EvJsonDocument::arraySize() const {
    if (!impl_->root || !cJSON_IsArray(impl_->root)) {
        return 0;
    }
    int size = cJSON_GetArraySize(impl_->root);
    return size < 0 ? 0 : static_cast<std::size_t>(size);
}

bool EvJsonDocument::getString(const char* key, std::string* out) const {
    if (!key || !out || !impl_->root || !cJSON_IsObject(impl_->root)) {
        return false;
    }

    cJSON* item = cJSON_GetObjectItemCaseSensitive(impl_->root, key);
    if (!item || !cJSON_IsString(item) || !item->valuestring) {
        return false;
    }

    *out = item->valuestring;
    return true;
}

bool EvJsonDocument::getInt(const char* key, int* out) const {
    if (!key || !out || !impl_->root || !cJSON_IsObject(impl_->root)) {
        return false;
    }

    cJSON* item = cJSON_GetObjectItemCaseSensitive(impl_->root, key);
    if (!item || !cJSON_IsNumber(item)) {
        return false;
    }

    if (!isWholeNumber(item->valuedouble)) {
        return false;
    }

    *out = static_cast<int>(item->valuedouble);
    return true;
}

bool EvJsonDocument::getBool(const char* key, bool* out) const {
    if (!key || !out || !impl_->root || !cJSON_IsObject(impl_->root)) {
        return false;
    }

    cJSON* item = cJSON_GetObjectItemCaseSensitive(impl_->root, key);
    if (!item || !cJSON_IsBool(item)) {
        return false;
    }

    *out = cJSON_IsTrue(item) != 0;
    return true;
}

bool EvJsonDocument::getObject(const char* key, EvJsonDocument* out) const {
    if (!key || !out || !impl_->root || !cJSON_IsObject(impl_->root)) {
        return false;
    }

    cJSON* item = cJSON_GetObjectItemCaseSensitive(impl_->root, key);
    if (!item || !cJSON_IsObject(item)) {
        return false;
    }

    cJSON* dup = cJSON_Duplicate(item, 1);
    if (!dup) {
        return false;
    }

    Impl* impl = new Impl();
    impl->root = dup;
    out->impl_.reset(impl);
    return true;
}

bool EvJsonDocument::getArray(const char* key, EvJsonDocument* out) const {
    if (!key || !out || !impl_->root || !cJSON_IsObject(impl_->root)) {
        return false;
    }

    cJSON* item = cJSON_GetObjectItemCaseSensitive(impl_->root, key);
    if (!item || !cJSON_IsArray(item)) {
        return false;
    }

    cJSON* dup = cJSON_Duplicate(item, 1);
    if (!dup) {
        return false;
    }

    Impl* impl = new Impl();
    impl->root = dup;
    out->impl_.reset(impl);
    return true;
}

bool EvJsonDocument::getArrayItem(std::size_t index, EvJsonDocument* out) const {
    if (!out || !impl_->root || !cJSON_IsArray(impl_->root)) {
        return false;
    }

    cJSON* item = cJSON_GetArrayItem(impl_->root, static_cast<int>(index));
    if (!item) {
        return false;
    }

    cJSON* dup = cJSON_Duplicate(item, 1);
    if (!dup) {
        return false;
    }

    Impl* impl = new Impl();
    impl->root = dup;
    out->impl_.reset(impl);
    return true;
}

std::string EvJsonDocument::toString(bool pretty) const {
    if (!impl_->root) {
        return std::string();
    }

    char* printed = pretty ? cJSON_Print(impl_->root)
                           : cJSON_PrintUnformatted(impl_->root);
    if (!printed) {
        return std::string();
    }

    std::string result(printed);
    cJSON_free(printed);
    return result;
}

// ---------------------------------------------------------------------------
// EvJsonBuilder
// ---------------------------------------------------------------------------

struct EvJsonBuilder::Impl {
    cJSON*              root {nullptr};
    std::vector<cJSON*> stack;
};

EvJsonBuilder::EvJsonBuilder()
    : impl_(new Impl())
{}

EvJsonBuilder::~EvJsonBuilder() {
    reset();
}

void EvJsonBuilder::reset() {
    if (impl_->root) {
        cJSON_Delete(impl_->root);
        impl_->root = nullptr;
    }
    impl_->stack.clear();
}

void EvJsonBuilder::beginObject() {
    cJSON* obj = cJSON_CreateObject();
    if (!obj) {
        return;
    }

    if (impl_->stack.empty()) {
        impl_->root = obj;
        impl_->stack.push_back(obj);
        return;
    }

    cJSON* parent = impl_->stack.back();
    if (cJSON_IsArray(parent)) {
        cJSON_AddItemToArray(parent, obj);
        impl_->stack.push_back(obj);
        return;
    }

    cJSON_Delete(obj);
    LOGE("EvJsonBuilder: beginObject() requires array parent or empty builder");
}

void EvJsonBuilder::endObject() {
    if (impl_->stack.empty()) {
        return;
    }

    cJSON* top = impl_->stack.back();
    if (!cJSON_IsObject(top)) {
        LOGE("EvJsonBuilder: endObject() mismatch");
        return;
    }

    impl_->stack.pop_back();
}

void EvJsonBuilder::beginArray(const char* key) {
    cJSON* arr = cJSON_CreateArray();
    if (!arr) {
        return;
    }

    if (impl_->stack.empty()) {
        impl_->root = arr;
        impl_->stack.push_back(arr);
        return;
    }

    cJSON* parent = impl_->stack.back();
    if (cJSON_IsObject(parent) && key) {
        cJSON_AddItemToObject(parent, key, arr);
        impl_->stack.push_back(arr);
        return;
    }

    if (cJSON_IsArray(parent)) {
        cJSON_AddItemToArray(parent, arr);
        impl_->stack.push_back(arr);
        return;
    }

    cJSON_Delete(arr);
    LOGE("EvJsonBuilder: beginArray() invalid context");
}

void EvJsonBuilder::endArray() {
    if (impl_->stack.empty()) {
        return;
    }

    cJSON* top = impl_->stack.back();
    if (!cJSON_IsArray(top)) {
        LOGE("EvJsonBuilder: endArray() mismatch");
        return;
    }

    impl_->stack.pop_back();
}

void EvJsonBuilder::addString(const char* key, const std::string& value) {
    if (impl_->stack.empty()) {
        return;
    }

    cJSON* parent = impl_->stack.back();
    if (cJSON_IsObject(parent) && key) {
        cJSON_AddStringToObject(parent, key, value.c_str());
        return;
    }

    if (cJSON_IsArray(parent) && !key) {
        cJSON_AddItemToArray(parent, cJSON_CreateString(value.c_str()));
    }
}

void EvJsonBuilder::addInt(const char* key, int value) {
    if (impl_->stack.empty()) {
        return;
    }

    cJSON* parent = impl_->stack.back();
    if (cJSON_IsObject(parent) && key) {
        cJSON_AddNumberToObject(parent, key, static_cast<double>(value));
        return;
    }

    if (cJSON_IsArray(parent) && !key) {
        cJSON_AddItemToArray(parent,
                             cJSON_CreateNumber(static_cast<double>(value)));
    }
}

void EvJsonBuilder::addBool(const char* key, bool value) {
    if (impl_->stack.empty()) {
        return;
    }

    cJSON* parent = impl_->stack.back();
    if (cJSON_IsObject(parent) && key) {
        cJSON_AddBoolToObject(parent, key, value ? cJSON_True : cJSON_False);
        return;
    }

    if (cJSON_IsArray(parent) && !key) {
        cJSON_AddItemToArray(parent,
                             cJSON_CreateBool(value ? cJSON_True : cJSON_False));
    }
}

void EvJsonBuilder::addNull(const char* key) {
    if (impl_->stack.empty()) {
        return;
    }

    cJSON* parent = impl_->stack.back();
    if (cJSON_IsObject(parent) && key) {
        cJSON_AddNullToObject(parent, key);
        return;
    }

    if (cJSON_IsArray(parent) && !key) {
        cJSON_AddItemToArray(parent, cJSON_CreateNull());
    }
}

void EvJsonBuilder::addRawJson(const char* key, const std::string& jsonFragment) {
    if (impl_->stack.empty()) {
        return;
    }

    cJSON* parsed = cJSON_Parse(jsonFragment.c_str());
    if (!parsed) {
        LOGE("EvJsonBuilder: addRawJson() parse failed");
        return;
    }

    cJSON* parent = impl_->stack.back();
    if (cJSON_IsObject(parent) && key) {
        cJSON_AddItemToObject(parent, key, parsed);
        return;
    }

    if (cJSON_IsArray(parent) && !key) {
        cJSON_AddItemToArray(parent, parsed);
        return;
    }

    cJSON_Delete(parsed);
}

bool EvJsonBuilder::finish(std::string* out) const {
    if (!out || !impl_->root || !impl_->stack.empty()) {
        return false;
    }

    char* printed = cJSON_PrintUnformatted(impl_->root);
    if (!printed) {
        return false;
    }

    out->assign(printed);
    cJSON_free(printed);
    return true;
}

}  // namespace ext
}  // namespace cppev
