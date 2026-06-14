// ev_logger.h — thread-safe application logger
//
// Provides four severity macros that can be called from any thread:
//
//   LOGD("connecting to %s:%d", host, port);
//   LOGI("server started");
//   LOGW("retry %d of %d", attempt, maxRetry);
//   LOGE("accept failed: %s", strerror(errno));
//
// Output format:
//   [<sec>:<ms>] [<L>] <proc> [<pid>]: <message> (<file>:<line>)
//
// Example:
//   [1778675754:662] [I] my_app [3353]: server started (ev_app.cpp:42)
//
// Default backend: stdout.  Switch backend once at startup (before any
// worker threads call the macros):
//
//   EvLogger::instance().useSyslog("my_app");
//   EvLogger::instance().useUdp("192.168.1.100", 5140);
//   EvLogger::instance().useFile("/var/log/myapp.log", 10*1024*1024, 5);
//   EvLogger::instance().useStdout();   // revert to stdout
//   EvLogger::instance().useStderr();   // stderr (keeps stdout free for chat I/O)
//
// File sink with rotation:
//   useFile(path, maxSizeBytes, maxFiles) opens path for appending.  When the
//   file reaches maxSizeBytes it is rotated: path.1 .. path.maxFiles are
//   shifted up (path.maxFiles is deleted) and a new path is opened.
//   maxSizeBytes == 0 disables size-based rotation.
//   maxFiles     == 0 means keep no backup files (overwrite on rotate).
//
// In-memory ring buffer:
//   enableRingBuffer(capacity, entrySize) pre-allocates a circular array.
//   Each log entry written via write() is also stored in the ring buffer
//   (independent of the primary sink).
//   dumpRingBuffer(fd) iterates the buffer oldest-to-newest and writes each
//   entry to fd using only write(2) and memcpy — safe to call from a signal
//   handler after a crash.
//
// Message length limits:
//   stdout / syslog / file: unlimited.  A stack buffer (kStackBufSize) is
//     used for the common case; messages that exceed it are heap-allocated
//     and freed immediately after the call.
//   UDP: hard-capped at kUdpMaxPayload bytes (MTU constraint).  Messages that
//     exceed this limit are truncated and suffixed with "[truncated]".
//
// Thread safety:
//   - write() (called by macros) is fully thread-safe.
//   - Backend switch methods are protected by a separate mutex; calling them
//     concurrently with write() is safe but strongly discouraged — configure
//     the backend once before spawning worker threads.
#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>
#include <netinet/in.h>
#include <string>

namespace cppev {
namespace framework {

// Stack buffer size for the common (short message) path.
static const int kStackBufSize = 1024;

// Maximum UDP payload kept after truncation.  Ethernet MTU (1500) minus IP
// header (20) minus UDP header (8) = 1472; we use a slightly smaller value
// to leave headroom for the log prefix.
static const int kUdpMaxPayload = 1400;

enum class EvLogLevel {
    kDebug = 0,
    kInfo  = 1,
    kWarn  = 2,
    kError = 3,
    kOff   = 4,
};

enum class EvLogSink {
    kStdout,
    kStderr,
    kSyslog,
    kUdp,
    kFile,
};

class EvLogger {
public:
    // Returns the process-wide singleton.  C++11 function-local static
    // initialisation is thread-safe.
    static EvLogger& instance();

    EvLogger(const EvLogger&)            = delete;
    EvLogger& operator=(const EvLogger&) = delete;

    // -- Backend configuration --------------------------------------------------
    // Call these before spawning worker threads.  Each method is protected by
    // configMutex_ and is safe to call from any single thread at startup.

    // Switch to stdout (the default).
    void useStdout();

    // Switch to stderr (for CLI apps that print user I/O on stdout).
    void useStderr();

    // Switch to syslog.  ident must remain valid for the lifetime of the logger
    // (a string literal is the safest choice).
    void useSyslog(const char* ident);

    // Switch to UDP.  A SOCK_DGRAM socket is created and each log message is
    // sent via sendto to host:port.  Delivery is best-effort.
    void useUdp(const char* host, uint16_t port);

    // Switch to a rotating file sink.
    //   path         — log file path (e.g. "/var/log/myapp.log")
    //   maxSizeBytes — rotate when the file reaches this size (0 = no limit)
    //   maxFiles     — number of backup files to keep (0 = no backups)
    void useFile(const std::string& path,
                 size_t maxSizeBytes = 10 * 1024 * 1024,
                 int    maxFiles     = 5);

    // -- Ring buffer ------------------------------------------------------------
    // Can be enabled independently of the primary sink.  Safe to call before
    // or after useFile/useSyslog/etc.

    // Allocates the ring buffer.  May be called multiple times; each call
    // replaces the previous buffer (do not call from worker threads).
    //   capacity  — maximum number of log entries kept (oldest are discarded)
    //   entrySize — maximum bytes stored per entry (longer lines are truncated)
    void enableRingBuffer(size_t capacity  = 256,
                          size_t entrySize = 512);

    // Disables the ring buffer and frees memory.
    void disableRingBuffer();

    // Dumps all buffered entries (oldest-to-newest) to fd using only write(2)
    // and memcpy.  Async-signal-safe: safe to call from a crash signal handler.
    // Entries are separated by '\n'.  Does nothing when ring buffer is disabled.
    void dumpRingBuffer(int fd) const;

    // -- Level filter -----------------------------------------------------------
    // thread-safe (atomic store/load)
    void       setLevel(EvLogLevel level);
    EvLogLevel level() const;

    // -- Core write -------------------------------------------------------------
    // Called by LOGD/LOGI/LOGW/LOGE.  Thread-safe.
    void write(EvLogLevel  level,
               const char* file,
               int         line,
               const char* func,
               const char* fmt, ...) __attribute__((format(printf, 6, 7)));

private:
    EvLogger();
    ~EvLogger();

    // Reads /proc/self/comm on Linux; falls back to an empty string.
    void cacheProcessInfo();

    // Low-level output helpers — called with writeMutex_ held.
    void emitStdout(const char* buf, int len);
    void emitStderr(const char* buf, int len);
    void emitSyslog(EvLogLevel level, const char* buf, int len);
    void emitUdp(const char* buf, int len);
    void emitFile(const char* buf, int len);    // also handles rotation

    // Closes the current log file, shifts backups, and opens a new file.
    // Called under writeMutex_ from emitFile().
    void rotateFile();

    // Closes file / udp resources held by the current sink (if any).
    // Must be called under both configMutex_ and writeMutex_.
    void closeSinkLocked();

    // Appends a formatted log line to the ring buffer (if enabled).
    // Called under writeMutex_.
    void appendToRing(const char* buf, int len);

    // Protects format + emit path; held for the duration of each write().
    std::mutex writeMutex_;

    // Protects sink type and associated resources (udpFd_, syslogIdent_, sink_).
    std::mutex configMutex_;

    // Fast pre-filter: compared before taking writeMutex_.
    std::atomic<int> level_;

    EvLogSink   sink_;
    int         udpFd_;
    struct sockaddr_in udpAddr_;

    // File sink state (guarded by writeMutex_).
    int         fileFd_;
    size_t      fileCurrentSize_;
    size_t      fileMaxSize_;
    int         fileMaxFiles_;
    std::string filePath_;

    // Ring buffer state.
    // ringBuf_ layout: [uint32_t len | char data[ringEntrySize_]] per slot.
    // ringHead_ is the next-write slot index (monotonically increasing).
    char*                    ringBuf_;
    size_t                   ringCapacity_;
    size_t                   ringEntrySize_;
    size_t                   ringEntryStride_;  // sizeof(uint32_t) + ringEntrySize_
    std::atomic<uint64_t>    ringHead_;

    // Cached at construction time — never mutated afterwards.
    char procName_[64];
    int  pid_;
};

}  // namespace framework
}  // namespace cppev

// ---------------------------------------------------------------------------
// Public macros
// ---------------------------------------------------------------------------
//
// LOG_IMPL is an internal helper that absorbs the level and forwards all
// remaining arguments (including the format string) to write().  Keeping the
// format string inside __VA_ARGS__ means callers never trigger the pedantic
// "ISO C++11 requires at least one argument for '...'" warning, because there
// is always at least one argument (the format string itself).

#define LOG_IMPL(lvl, ...) \
    ::cppev::framework::EvLogger::instance().write( \
        lvl, __FILE__, __LINE__, __func__, __VA_ARGS__)

#define LOGD(...) LOG_IMPL(::cppev::framework::EvLogLevel::kDebug, __VA_ARGS__)
#define LOGI(...) LOG_IMPL(::cppev::framework::EvLogLevel::kInfo,  __VA_ARGS__)
#define LOGW(...) LOG_IMPL(::cppev::framework::EvLogLevel::kWarn,  __VA_ARGS__)
#define LOGE(...) LOG_IMPL(::cppev::framework::EvLogLevel::kError, __VA_ARGS__)
