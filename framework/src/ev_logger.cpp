#include <ev_logger.h>

#include <arpa/inet.h>
#include <cerrno>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <netdb.h>
#include <syslog.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

namespace cppev {
namespace framework {

// ---------------------------------------------------------------------------
// Internal helpers (file-local)
// ---------------------------------------------------------------------------

namespace {

// Returns the base filename component of a path (no directory part).
const char* baseName(const char* path) {
    const char* p    = path;
    const char* last = path;
    while (*p) {
        if (*p == '/') { last = p + 1; }
        ++p;
    }
    return last;
}

// Maps EvLogLevel to a single-character label.
char levelChar(EvLogLevel level) {
    switch (level) {
        case EvLogLevel::kDebug: return 'D';
        case EvLogLevel::kInfo:  return 'I';
        case EvLogLevel::kWarn:  return 'W';
        case EvLogLevel::kError: return 'E';
        default:                 return '?';
    }
}

// Maps EvLogLevel to syslog(3) priority.
int levelToSyslogPriority(EvLogLevel level) {
    switch (level) {
        case EvLogLevel::kDebug: return LOG_DEBUG;
        case EvLogLevel::kInfo:  return LOG_INFO;
        case EvLogLevel::kWarn:  return LOG_WARNING;
        case EvLogLevel::kError: return LOG_ERR;
        default:                 return LOG_INFO;
    }
}

// Writes all bytes or returns false on unrecoverable error (EINTR is retried).
bool writeAll(int fd, const void* buf, size_t count) {
    const char* p = static_cast<const char*>(buf);
    while (count > 0) {
        ssize_t n = ::write(fd, p, count);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return false;
        }
        if (n == 0) {
            return false;
        }
        p += n;
        count -= static_cast<size_t>(n);
    }
    return true;
}

// Async-signal-safe best-effort write; stops on first failure.
void writeIgnore(int fd, const void* buf, size_t count) {
    const char* p = static_cast<const char*>(buf);
    while (count > 0) {
        ssize_t n = ::write(fd, p, count);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return;
        }
        if (n == 0) {
            return;
        }
        p += n;
        count -= static_cast<size_t>(n);
    }
}

}  // anonymous namespace

// ---------------------------------------------------------------------------
// Singleton
// ---------------------------------------------------------------------------

EvLogger& EvLogger::instance() {
    static EvLogger inst;
    return inst;
}

// ---------------------------------------------------------------------------
// Constructor / Destructor
// ---------------------------------------------------------------------------

EvLogger::EvLogger()
    : level_(static_cast<int>(EvLogLevel::kInfo))
    , sink_(EvLogSink::kStdout)
    , udpFd_(-1)
    , fileFd_(-1)
    , fileCurrentSize_(0)
    , fileMaxSize_(0)
    , fileMaxFiles_(5)
    , ringBuf_(nullptr)
    , ringCapacity_(0)
    , ringEntrySize_(0)
    , ringEntryStride_(0)
    , ringHead_(0)
    , pid_(static_cast<int>(::getpid()))
{
    ::memset(&udpAddr_, 0, sizeof(udpAddr_));
    ::memset(procName_, 0, sizeof(procName_));
    cacheProcessInfo();
}

EvLogger::~EvLogger() {
    if (udpFd_ >= 0)  { ::close(udpFd_); }
    if (fileFd_ >= 0) { ::close(fileFd_); }
    if (sink_ == EvLogSink::kSyslog) { ::closelog(); }
    delete[] ringBuf_;
}

// ---------------------------------------------------------------------------
// Process info cache
// ---------------------------------------------------------------------------

void EvLogger::cacheProcessInfo() {
    FILE* f = ::fopen("/proc/self/comm", "r");
    if (f) {
        if (::fgets(procName_, static_cast<int>(sizeof(procName_)), f)) {
            size_t len = ::strlen(procName_);
            if (len > 0 && procName_[len - 1] == '\n') {
                procName_[len - 1] = '\0';
            }
        }
        ::fclose(f);
    }
    if (procName_[0] == '\0') {
        ::strncpy(procName_, "unknown", sizeof(procName_) - 1);
    }
}

// ---------------------------------------------------------------------------
// Backend configuration
// ---------------------------------------------------------------------------

void EvLogger::closeSinkLocked() {
    if (sink_ == EvLogSink::kSyslog) { ::closelog(); }
    if (udpFd_ >= 0)  { ::close(udpFd_);  udpFd_  = -1; }
    if (fileFd_ >= 0) { ::close(fileFd_); fileFd_ = -1; }
}

void EvLogger::useStdout() {
    std::lock_guard<std::mutex> cfg(configMutex_);
    std::lock_guard<std::mutex> wr(writeMutex_);
    closeSinkLocked();
    sink_ = EvLogSink::kStdout;
}

void EvLogger::useStderr() {
    std::lock_guard<std::mutex> cfg(configMutex_);
    std::lock_guard<std::mutex> wr(writeMutex_);
    closeSinkLocked();
    sink_ = EvLogSink::kStderr;
}

void EvLogger::useSyslog(const char* ident) {
    std::lock_guard<std::mutex> cfg(configMutex_);
    std::lock_guard<std::mutex> wr(writeMutex_);
    closeSinkLocked();
    ::openlog(ident, LOG_PID | LOG_NDELAY, LOG_USER);
    sink_ = EvLogSink::kSyslog;
}

void EvLogger::useUdp(const char* host, uint16_t port) {
    int fd = ::socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) {
        ::perror("EvLogger::useUdp: socket");
        return;
    }

    struct sockaddr_in addr;
    ::memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port   = htons(port);

    if (::inet_pton(AF_INET, host, &addr.sin_addr) != 1) {
        struct hostent* he = ::gethostbyname(host);
        if (!he || he->h_addrtype != AF_INET) {
            ::fprintf(stderr, "EvLogger::useUdp: cannot resolve host '%s'\n", host);
            ::close(fd);
            return;
        }
        ::memcpy(&addr.sin_addr, he->h_addr_list[0], sizeof(addr.sin_addr));
    }

    std::lock_guard<std::mutex> cfg(configMutex_);
    std::lock_guard<std::mutex> wr(writeMutex_);
    closeSinkLocked();
    udpFd_   = fd;
    udpAddr_ = addr;
    sink_    = EvLogSink::kUdp;
}

void EvLogger::useFile(const std::string& path,
                        size_t maxSizeBytes,
                        int    maxFiles) {
    int fd = ::open(path.c_str(),
                    O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC,
                    0644);
    if (fd < 0) {
        ::perror("EvLogger::useFile: open");
        return;
    }

    // Query current file size so we account for pre-existing content.
    struct stat st;
    size_t existingSize = 0;
    if (::fstat(fd, &st) == 0) {
        existingSize = static_cast<size_t>(st.st_size);
    }

    std::lock_guard<std::mutex> cfg(configMutex_);
    std::lock_guard<std::mutex> wr(writeMutex_);
    closeSinkLocked();

    fileFd_          = fd;
    fileCurrentSize_ = existingSize;
    fileMaxSize_     = maxSizeBytes;
    fileMaxFiles_    = maxFiles;
    filePath_        = path;
    sink_            = EvLogSink::kFile;
}

// ---------------------------------------------------------------------------
// Ring buffer
// ---------------------------------------------------------------------------

void EvLogger::enableRingBuffer(size_t capacity, size_t entrySize) {
    char* newBuf = new char[capacity * (sizeof(uint32_t) + entrySize)]();

    std::lock_guard<std::mutex> wr(writeMutex_);
    delete[] ringBuf_;
    ringBuf_         = newBuf;
    ringCapacity_    = capacity;
    ringEntrySize_   = entrySize;
    ringEntryStride_ = sizeof(uint32_t) + entrySize;
    ringHead_.store(0, std::memory_order_relaxed);
}

void EvLogger::disableRingBuffer() {
    std::lock_guard<std::mutex> wr(writeMutex_);
    delete[] ringBuf_;
    ringBuf_         = nullptr;
    ringCapacity_    = 0;
    ringEntrySize_   = 0;
    ringEntryStride_ = 0;
    ringHead_.store(0, std::memory_order_relaxed);
}

void EvLogger::dumpRingBuffer(int fd) const {
    // Async-signal-safe path: only write(2) and memcpy are used.
    if (!ringBuf_) { return; }

    uint64_t head     = ringHead_.load(std::memory_order_acquire);
    size_t   cap      = ringCapacity_;
    size_t   stride   = ringEntryStride_;
    size_t   entSize  = ringEntrySize_;

    uint64_t count = (head < static_cast<uint64_t>(cap)) ? head
                                                          : static_cast<uint64_t>(cap);
    uint64_t start = head - count;

    for (uint64_t i = start; i < head; ++i) {
        size_t      slot  = static_cast<size_t>(i % static_cast<uint64_t>(cap));
        const char* entry = ringBuf_ + slot * stride;

        uint32_t len = 0;
        ::memcpy(&len, entry, sizeof(uint32_t));

        if (len == 0 || len > static_cast<uint32_t>(entSize)) {
            continue;
        }
        writeIgnore(fd, entry + sizeof(uint32_t), len);
        writeIgnore(fd, "\n", 1);
    }
}

// ---------------------------------------------------------------------------
// Emit helpers (called with writeMutex_ held)
// ---------------------------------------------------------------------------

void EvLogger::emitStdout(const char* buf, int /*len*/) {
    ::fputs(buf, stdout);
    ::fputc('\n', stdout);
}

void EvLogger::emitStderr(const char* buf, int /*len*/) {
    ::fputs(buf, stderr);
    ::fputc('\n', stderr);
}

void EvLogger::emitSyslog(EvLogLevel level, const char* buf, int /*len*/) {
    ::syslog(levelToSyslogPriority(level), "%s", buf);
}

void EvLogger::emitUdp(const char* buf, int len) {
    ::sendto(udpFd_, buf, static_cast<size_t>(len), 0,
             reinterpret_cast<const struct sockaddr*>(&udpAddr_),
             sizeof(udpAddr_));
}

void EvLogger::emitFile(const char* buf, int len) {
    if (fileFd_ < 0) { return; }

    // Write line + newline; skip size accounting when the write fails.
    const size_t payload = static_cast<size_t>(len);
    if (!writeAll(fileFd_, buf, payload)) {
        return;
    }
    if (!writeAll(fileFd_, "\n", 1)) {
        return;
    }
    fileCurrentSize_ += payload + 1;

    // Rotate when size limit is enabled and exceeded.
    if (fileMaxSize_ > 0 && fileCurrentSize_ >= fileMaxSize_) {
        rotateFile();
    }
}

void EvLogger::rotateFile() {
    ::close(fileFd_);
    fileFd_ = -1;

    // Shift backup files: path.N → path.(N+1), oldest deleted.
    // Build path strings on the stack using snprintf to avoid allocation.
    char srcBuf[1024];
    char dstBuf[1024];

    for (int i = fileMaxFiles_; i >= 1; --i) {
        ::snprintf(srcBuf, sizeof(srcBuf), "%s.%d", filePath_.c_str(), i);
        ::snprintf(dstBuf, sizeof(dstBuf), "%s.%d", filePath_.c_str(), i + 1);
        if (i == fileMaxFiles_) {
            ::unlink(srcBuf);   // discard the oldest backup
        } else {
            ::rename(srcBuf, dstBuf);
        }
    }

    // Rotate current file to path.1 (no backup when maxFiles == 0).
    if (fileMaxFiles_ > 0) {
        ::snprintf(dstBuf, sizeof(dstBuf), "%s.1", filePath_.c_str());
        ::rename(filePath_.c_str(), dstBuf);
    } else {
        ::unlink(filePath_.c_str());
    }

    // Open a fresh file.
    fileFd_ = ::open(filePath_.c_str(),
                     O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC,
                     0644);
    fileCurrentSize_ = 0;

    if (fileFd_ < 0) {
        ::perror("EvLogger: rotateFile: open");
    }
}

// ---------------------------------------------------------------------------
// Ring buffer append (called with writeMutex_ held)
// ---------------------------------------------------------------------------

void EvLogger::appendToRing(const char* buf, int len) {
    if (!ringBuf_) { return; }

    uint64_t idx = ringHead_.fetch_add(1, std::memory_order_relaxed)
                   % static_cast<uint64_t>(ringCapacity_);
    char*    entry   = ringBuf_ + idx * ringEntryStride_;
    uint32_t copyLen = static_cast<uint32_t>(
        len < static_cast<int>(ringEntrySize_)
            ? static_cast<size_t>(len)
            : ringEntrySize_);

    ::memcpy(entry + sizeof(uint32_t), buf, copyLen);
    ::memcpy(entry, &copyLen, sizeof(uint32_t));
}

// ---------------------------------------------------------------------------
// Level
// ---------------------------------------------------------------------------

void EvLogger::setLevel(EvLogLevel level) {
    level_.store(static_cast<int>(level));
}

EvLogLevel EvLogger::level() const {
    return static_cast<EvLogLevel>(level_.load());
}

// ---------------------------------------------------------------------------
// write — the hot path
// ---------------------------------------------------------------------------

void EvLogger::write(EvLogLevel  level,
                     const char* file,
                     int         line,
                     const char* /*func*/,
                     const char* fmt, ...) {
    // Fast pre-filter: atomic load, no lock required.
    if (static_cast<int>(level) < level_.load()) {
        return;
    }

    // Timestamp: seconds and milliseconds since epoch.
    struct timespec ts;
    ::clock_gettime(CLOCK_REALTIME, &ts);
    long sec = static_cast<long>(ts.tv_sec);
    int  ms  = static_cast<int>(ts.tv_nsec / 1000000);

    const char* base = baseName(file);
    char        lc   = levelChar(level);

    // Read the current sink under configMutex_.
    EvLogSink currentSink;
    {
        std::lock_guard<std::mutex> cfg(configMutex_);
        currentSink = sink_;
    }

    if (currentSink == EvLogSink::kUdp) {
        // UDP: hard-capped at kUdpMaxPayload.
        char msgBuf[kUdpMaxPayload];
        va_list ap;
        va_start(ap, fmt);
        int msgLen = ::vsnprintf(msgBuf, sizeof(msgBuf), fmt, ap);
        va_end(ap);
        if (msgLen < 0) { msgLen = 0; }

        bool truncated = (msgLen >= static_cast<int>(sizeof(msgBuf)));
        if (truncated) {
            static const char kTag[]  = "[truncated]";
            static const int  kTagLen = static_cast<int>(sizeof(kTag) - 1);
            ::memcpy(msgBuf + sizeof(msgBuf) - 1 - kTagLen, kTag, kTagLen);
            msgBuf[sizeof(msgBuf) - 1] = '\0';
            msgLen = static_cast<int>(sizeof(msgBuf)) - 1;
        }

        char lineBuf[kUdpMaxPayload + 128];
        int lineLen = ::snprintf(lineBuf, sizeof(lineBuf),
                                 "[%ld:%03d] [%c] %s [%d]: %s (%s:%d)",
                                 sec, ms, lc, procName_, pid_,
                                 msgBuf, base, line);
        if (lineLen < 0) { lineLen = 0; }

        std::lock_guard<std::mutex> lk(writeMutex_);
        if (udpFd_ >= 0) {
            emitUdp(lineBuf, lineLen);
        }
        appendToRing(lineBuf, lineLen);
        return;
    }

    // stdout / syslog / file: unlimited length.
    // Step 1: format the user message into a stack buffer; heap-allocate if needed.
    char   stackMsg[kStackBufSize];
    char*  msgPtr  = stackMsg;
    char*  heapMsg = nullptr;

    va_list ap;
    va_start(ap, fmt);
    int msgLen = ::vsnprintf(stackMsg, sizeof(stackMsg), fmt, ap);
    va_end(ap);

    if (msgLen < 0) {
        msgLen = 0;
    } else if (msgLen >= static_cast<int>(sizeof(stackMsg))) {
        heapMsg = static_cast<char*>(::malloc(static_cast<size_t>(msgLen + 1)));
        if (heapMsg) {
            va_list ap2;
            va_start(ap2, fmt);
            ::vsnprintf(heapMsg, static_cast<size_t>(msgLen + 1), fmt, ap2);
            va_end(ap2);
            msgPtr = heapMsg;
        } else {
            msgLen = static_cast<int>(sizeof(stackMsg)) - 1;
        }
    }

    // Step 2: build the full log line.
    int prefixLen = ::snprintf(nullptr, 0,
                               "[%ld:%03d] [%c] %s [%d]: ",
                               sec, ms, lc, procName_, pid_);
    int suffixLen = ::snprintf(nullptr, 0, " (%s:%d)", base, line);
    if (prefixLen < 0) { prefixLen = 0; }
    if (suffixLen < 0) { suffixLen = 0; }

    int    lineTotal = prefixLen + msgLen + suffixLen;
    char   stackLine[kStackBufSize + 256];
    char*  lineBuf  = stackLine;
    char*  heapLine = nullptr;

    if (lineTotal + 1 > static_cast<int>(sizeof(stackLine))) {
        heapLine = static_cast<char*>(::malloc(static_cast<size_t>(lineTotal + 1)));
        if (heapLine) { lineBuf = heapLine; }
    }

    int lineLen = ::snprintf(lineBuf,
                             heapLine ? static_cast<size_t>(lineTotal + 1)
                                      : sizeof(stackLine),
                             "[%ld:%03d] [%c] %s [%d]: %s (%s:%d)",
                             sec, ms, lc, procName_, pid_,
                             msgPtr, base, line);
    if (lineLen < 0) { lineLen = 0; }

    // Step 3: emit to primary sink and append to ring buffer, all under writeMutex_.
    {
        std::lock_guard<std::mutex> lk(writeMutex_);
        switch (sink_) {
            case EvLogSink::kStdout:
                emitStdout(lineBuf, lineLen);
                break;
            case EvLogSink::kStderr:
                emitStderr(lineBuf, lineLen);
                break;
            case EvLogSink::kSyslog:
                emitSyslog(level, lineBuf, lineLen);
                break;
            case EvLogSink::kFile:
                emitFile(lineBuf, lineLen);
                break;
            default:
                break;
        }
        appendToRing(lineBuf, lineLen);
    }

    ::free(heapLine);
    ::free(heapMsg);
}

}  // namespace framework
}  // namespace cppev
