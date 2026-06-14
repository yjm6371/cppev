#include "../include/ev_buffer.h"

#include <algorithm>
#include <cassert>
#include <cstring>
#include <vector>

#include <sys/uio.h>
#include <unistd.h>
#include <cerrno>

// Network byte-order conversion
#ifdef CPPEV_PLATFORM_LINUX
#  include <endian.h>
#  define CPPEV_HTOBE64(x) htobe64(x)
#  define CPPEV_HTOBE32(x) htobe32(x)
#  define CPPEV_HTOBE16(x) htobe16(x)
#  define CPPEV_BE64TOH(x) be64toh(x)
#  define CPPEV_BE32TOH(x) be32toh(x)
#  define CPPEV_BE16TOH(x) be16toh(x)
#else
#  include <cstdint>
static inline uint64_t cppev_bswap64(uint64_t x) {
    return (static_cast<uint64_t>(__builtin_bswap32(
                static_cast<uint32_t>(x))) << 32)
         | __builtin_bswap32(static_cast<uint32_t>(x >> 32));
}
static inline uint32_t cppev_bswap32(uint32_t x) { return __builtin_bswap32(x); }
static inline uint16_t cppev_bswap16(uint16_t x) { return __builtin_bswap16(x); }
#  define CPPEV_HTOBE64(x) cppev_bswap64(x)
#  define CPPEV_HTOBE32(x) cppev_bswap32(x)
#  define CPPEV_HTOBE16(x) cppev_bswap16(x)
#  define CPPEV_BE64TOH(x) cppev_bswap64(x)
#  define CPPEV_BE32TOH(x) cppev_bswap32(x)
#  define CPPEV_BE16TOH(x) cppev_bswap16(x)
#endif

namespace cppev {

// ---------------------------------------------------------------------------
// Impl — hidden from the public header
// ---------------------------------------------------------------------------

struct EvBuffer::Impl {
    std::vector<char> buf;
    size_t            readerIdx;
    size_t            writerIdx;

    explicit Impl(size_t initialSize)
        : buf(EvBuffer::kCheapPrepend + initialSize)
        , readerIdx(EvBuffer::kCheapPrepend)
        , writerIdx(EvBuffer::kCheapPrepend)
    {}

    size_t readableBytes()    const { return writerIdx - readerIdx; }
    size_t writableBytes()    const { return buf.size() - writerIdx; }
    size_t prependableBytes() const { return readerIdx; }

    char*       begin()      { return buf.data(); }
    const char* begin() const { return buf.data(); }
    char*       beginWrite() { return begin() + writerIdx; }

    void makeSpace(size_t len) {
        if (writableBytes() + prependableBytes() < len + EvBuffer::kCheapPrepend) {
            buf.resize(writerIdx + len);
        } else {
            // Compact: shift readable data to the start of the buffer.
            size_t readable = readableBytes();
            std::copy(begin() + readerIdx, begin() + writerIdx,
                      begin() + EvBuffer::kCheapPrepend);
            readerIdx = EvBuffer::kCheapPrepend;
            writerIdx = readerIdx + readable;
            assert(readable == readableBytes());
        }
    }
};

// ---------------------------------------------------------------------------
// EvBuffer — forwarding to Impl
// ---------------------------------------------------------------------------

EvBuffer::EvBuffer(size_t initialSize)
    : impl_(new Impl(initialSize))
{}

EvBuffer::~EvBuffer() {}

EvBuffer::EvBuffer(EvBuffer&& rhs)
    : impl_(std::move(rhs.impl_))
{}

EvBuffer& EvBuffer::operator=(EvBuffer&& rhs) {
    impl_ = std::move(rhs.impl_);
    return *this;
}

size_t EvBuffer::readableBytes()    const { return impl_->readableBytes(); }
size_t EvBuffer::writableBytes()    const { return impl_->writableBytes(); }
size_t EvBuffer::prependableBytes() const { return impl_->prependableBytes(); }
size_t EvBuffer::internalCapacity() const { return impl_->buf.capacity(); }

const char* EvBuffer::peek() const {
    return impl_->begin() + impl_->readerIdx;
}

void EvBuffer::retrieve(size_t len) {
    assert(len <= readableBytes());
    if (len < readableBytes()) {
        impl_->readerIdx += len;
    } else {
        retrieveAll();
    }
}

void EvBuffer::retrieveAll() {
    impl_->readerIdx = kCheapPrepend;
    impl_->writerIdx = kCheapPrepend;
}

std::string EvBuffer::retrieveAsString(size_t len) {
    assert(len <= readableBytes());
    std::string result(peek(), len);
    retrieve(len);
    return result;
}

std::string EvBuffer::retrieveAllAsString() {
    return retrieveAsString(readableBytes());
}

void EvBuffer::ensureWritable(size_t len) {
    if (impl_->writableBytes() < len) {
        impl_->makeSpace(len);
    }
}

void EvBuffer::append(const char* data, size_t len) {
    ensureWritable(len);
    std::copy(data, data + len, impl_->beginWrite());
    impl_->writerIdx += len;
}

void EvBuffer::append(const std::string& str) {
    append(str.data(), str.size());
}

void EvBuffer::append(const void* data, size_t len) {
    append(static_cast<const char*>(data), len);
}

void EvBuffer::prepend(const void* data, size_t len) {
    if (len > prependableBytes()) {
        ::fprintf(stderr,
            "EvBuffer::prepend: len (%zu) exceeds prependableBytes (%zu)\n",
            len, prependableBytes());
        ::abort();
    }
    impl_->readerIdx -= len;
    const char* d = static_cast<const char*>(data);
    std::copy(d, d + len, impl_->begin() + impl_->readerIdx);
}

void EvBuffer::appendInt8(int8_t x) {
    append(&x, sizeof x);
}

void EvBuffer::appendInt16(int16_t x) {
    int16_t be = static_cast<int16_t>(CPPEV_HTOBE16(static_cast<uint16_t>(x)));
    append(&be, sizeof be);
}

void EvBuffer::appendInt32(int32_t x) {
    int32_t be = static_cast<int32_t>(CPPEV_HTOBE32(static_cast<uint32_t>(x)));
    append(&be, sizeof be);
}

void EvBuffer::appendInt64(int64_t x) {
    int64_t be = static_cast<int64_t>(CPPEV_HTOBE64(static_cast<uint64_t>(x)));
    append(&be, sizeof be);
}

int8_t EvBuffer::readInt8() {
    int8_t result = peekInt8();
    retrieve(sizeof result);
    return result;
}

int16_t EvBuffer::readInt16() {
    int16_t result = peekInt16();
    retrieve(sizeof result);
    return result;
}

int32_t EvBuffer::readInt32() {
    int32_t result = peekInt32();
    retrieve(sizeof result);
    return result;
}

int64_t EvBuffer::readInt64() {
    int64_t result = peekInt64();
    retrieve(sizeof result);
    return result;
}

int8_t EvBuffer::peekInt8() const {
    assert(readableBytes() >= sizeof(int8_t));
    return static_cast<int8_t>(*peek());
}

int16_t EvBuffer::peekInt16() const {
    assert(readableBytes() >= sizeof(int16_t));
    int16_t be16 = 0;
    ::memcpy(&be16, peek(), sizeof be16);
    return static_cast<int16_t>(CPPEV_BE16TOH(static_cast<uint16_t>(be16)));
}

int32_t EvBuffer::peekInt32() const {
    assert(readableBytes() >= sizeof(int32_t));
    int32_t be32 = 0;
    ::memcpy(&be32, peek(), sizeof be32);
    return static_cast<int32_t>(CPPEV_BE32TOH(static_cast<uint32_t>(be32)));
}

int64_t EvBuffer::peekInt64() const {
    assert(readableBytes() >= sizeof(int64_t));
    int64_t be64 = 0;
    ::memcpy(&be64, peek(), sizeof be64);
    return static_cast<int64_t>(CPPEV_BE64TOH(static_cast<uint64_t>(be64)));
}

ssize_t EvBuffer::readFd(int fd, int* savedErrno) {
    char   extra[65536];
    size_t writable = writableBytes();

    struct iovec vec[2];
    vec[0].iov_base = impl_->beginWrite();
    vec[0].iov_len  = writable;
    vec[1].iov_base = extra;
    vec[1].iov_len  = sizeof extra;

    const int iovcnt = (writable < sizeof extra) ? 2 : 1;
    ssize_t   n      = ::readv(fd, vec, iovcnt);

    if (n < 0) {
        *savedErrno = errno;
    } else if (static_cast<size_t>(n) <= writable) {
        impl_->writerIdx += static_cast<size_t>(n);
    } else {
        impl_->writerIdx = impl_->buf.size();
        append(extra, static_cast<size_t>(n) - writable);
    }

    return n;
}

void EvBuffer::shrinkTo(size_t reserve) {
    EvBuffer other(reserve);
    other.append(peek(), readableBytes());
    swap(other);
}

void EvBuffer::swap(EvBuffer& rhs) {
    impl_.swap(rhs.impl_);
}

}  // namespace cppev
