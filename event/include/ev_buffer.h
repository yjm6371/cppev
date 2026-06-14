// ev_buffer.h — non-contiguous read/write buffer with cheap prepend area
//
// Memory layout:
//   +-------------------+------------------+-------------------+
//   | prependable bytes |  readable bytes  |  writable bytes   |
//   +-------------------+------------------+-------------------+
//   0              readerIndex         writerIndex           capacity
//
// THREAD SAFETY: Not thread-safe. An EvBuffer instance must be accessed
// exclusively from the single EvEventLoop thread that owns the connection.
// To pass data across threads, transfer ownership via runInLoop() and
// std::move rather than sharing the same EvBuffer from multiple threads.
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <sys/types.h>   // ssize_t

namespace cppev {

class EvBuffer {
public:
    // Space reserved before the readable area for cheap frame-length prepending.
    static const size_t kCheapPrepend = 8;
    static const size_t kInitialSize  = 1024;

    explicit EvBuffer(size_t initialSize = kInitialSize);
    ~EvBuffer();

    // After a move, the source object is in an invalid state (impl_ is null).
    // The only safe operation on a moved-from EvBuffer is destruction.
    EvBuffer(EvBuffer&& rhs);
    EvBuffer& operator=(EvBuffer&& rhs);

    EvBuffer(const EvBuffer&)            = delete;
    EvBuffer& operator=(const EvBuffer&) = delete;

    // -- Capacity queries -------------------------------------------------------
    size_t readableBytes()    const;
    size_t writableBytes()    const;
    size_t prependableBytes() const;
    size_t internalCapacity() const;

    // -- Read end: inspect without consuming ------------------------------------

    // Returns a pointer to the first readable byte. Valid until the next write.
    const char* peek() const;

    // -- Read end: consume data -------------------------------------------------
    void        retrieve(size_t len);
    void        retrieveAll();
    std::string retrieveAsString(size_t len);
    std::string retrieveAllAsString();

    // -- Write end: append data -------------------------------------------------
    void ensureWritable(size_t len);
    void append(const char* data, size_t len);
    void append(const std::string& str);
    void append(const void* data, size_t len);

    // -- Prepend (write before the current readable area) -----------------------
    void prepend(const void* data, size_t len);

    // -- Network byte-order integer writes (big-endian) -------------------------
    void appendInt64(int64_t x);
    void appendInt32(int32_t x);
    void appendInt16(int16_t x);
    void appendInt8(int8_t x);

    // -- Network byte-order integer reads (consume) -----------------------------
    int64_t readInt64();
    int32_t readInt32();
    int16_t readInt16();
    int8_t  readInt8();

    // -- Network byte-order integer peeks (non-consuming) -----------------------
    int64_t peekInt64() const;
    int32_t peekInt32() const;
    int16_t peekInt16() const;
    int8_t  peekInt8()  const;

    // -- File descriptor I/O ----------------------------------------------------
    // Reads from fd into the buffer using readv(2).
    // Returns bytes read on success, -1 on error (*savedErrno is set).
    ssize_t readFd(int fd, int* savedErrno);

    // -- Capacity management ----------------------------------------------------
    void shrinkTo(size_t reserve);
    void swap(EvBuffer& rhs);

private:
    // All implementation details (std::vector, indices, helpers) live in Impl,
    // which is defined entirely in ev_buffer.cpp.
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace cppev
