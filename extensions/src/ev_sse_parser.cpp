#include <ev_sse_parser.h>

#include <cstring>
#include <vector>

namespace cppev {
namespace ext {

EvSseParser::EvSseParser() {}

void EvSseParser::setDataCallback(SseDataCallback cb) {
    dataCb_ = cb;
}

void EvSseParser::setDoneCallback(SseDoneCallback cb) {
    doneCb_ = cb;
}

void EvSseParser::reset() {
    lineBuffer_.clear();
}

std::string EvSseParser::trimCr(const std::string& line) {
    if (!line.empty() && line[line.size() - 1] == '\r') {
        return line.substr(0, line.size() - 1);
    }
    return line;
}

void EvSseParser::processLine(const std::string& rawLine) {
    std::string line = trimCr(rawLine);
    if (line.empty()) {
        return;
    }

    if (line[0] == ':') {
        return;
    }

    static const char kDataPrefix[] = "data:";
    static const std::size_t kPrefixLen = sizeof(kDataPrefix) - 1;

    if (line.size() < kPrefixLen ||
        line.compare(0, kPrefixLen, kDataPrefix) != 0) {
        return;
    }

    std::string payload = line.substr(kPrefixLen);
    if (!payload.empty() && payload[0] == ' ') {
        payload.erase(0, 1);
    }

    if (payload == "[DONE]") {
        if (doneCb_) {
            doneCb_();
        }
        return;
    }

    if (dataCb_) {
        dataCb_(payload);
    }
}

bool EvSseParser::feed(const char* data, std::size_t len) {
    if (!data || len == 0) {
        return true;
    }

    lineBuffer_.append(data, len);

    std::size_t start = 0;
    while (true) {
        std::size_t nl = lineBuffer_.find('\n', start);
        if (nl == std::string::npos) {
            lineBuffer_.erase(0, start);
            break;
        }

        processLine(lineBuffer_.substr(start, nl - start));
        start = nl + 1;
    }

    return true;
}

}  // namespace ext
}  // namespace cppev
