#include <ev_buffer.h>

#include <gtest/gtest.h>

#include <cerrno>
#include <cstring>
#include <string>
#include <unistd.h>

namespace {

// ---------------------------------------------------------------------------
// Capacity queries
// ---------------------------------------------------------------------------

TEST(EvBufferTest, DefaultCapacity) {
    const size_t initialSize  = cppev::EvBuffer::kInitialSize;
    const size_t cheapPrepend = cppev::EvBuffer::kCheapPrepend;
    cppev::EvBuffer buf;
    EXPECT_EQ(buf.readableBytes(),    static_cast<size_t>(0));
    EXPECT_EQ(buf.writableBytes(),    initialSize);
    EXPECT_EQ(buf.prependableBytes(), cheapPrepend);
}

TEST(EvBufferTest, CustomInitialSize) {
    cppev::EvBuffer buf(256);
    EXPECT_EQ(buf.writableBytes(), static_cast<size_t>(256));
}

// ---------------------------------------------------------------------------
// Append / peek / retrieve
// ---------------------------------------------------------------------------

TEST(EvBufferTest, AppendStringIncreasesReadable) {
    cppev::EvBuffer buf;
    buf.append("hello");
    EXPECT_EQ(buf.readableBytes(), static_cast<size_t>(5));
}

TEST(EvBufferTest, PeekDoesNotConsume) {
    cppev::EvBuffer buf;
    buf.append("hello");
    size_t before = buf.readableBytes();
    const char* p = buf.peek();
    (void)p;
    EXPECT_EQ(buf.readableBytes(), before);
}

TEST(EvBufferTest, PeekReturnsCorrectData) {
    cppev::EvBuffer buf;
    buf.append("world");
    EXPECT_EQ(std::string(buf.peek(), 5), "world");
}

TEST(EvBufferTest, RetrieveAllClearsReadable) {
    cppev::EvBuffer buf;
    buf.append("hello");
    buf.retrieveAll();
    EXPECT_EQ(buf.readableBytes(), static_cast<size_t>(0));
}

TEST(EvBufferTest, RetrieveAsStringReturnsCorrectData) {
    cppev::EvBuffer buf;
    buf.append("hello");
    std::string s = buf.retrieveAsString(5);
    EXPECT_EQ(s, "hello");
    EXPECT_EQ(buf.readableBytes(), static_cast<size_t>(0));
}

TEST(EvBufferTest, RetrieveAllAsString) {
    cppev::EvBuffer buf;
    buf.append("world");
    std::string s = buf.retrieveAllAsString();
    EXPECT_EQ(s, "world");
    EXPECT_EQ(buf.readableBytes(), static_cast<size_t>(0));
}

TEST(EvBufferTest, EnsureWritableGrowsBuffer) {
    const size_t big = cppev::EvBuffer::kInitialSize * 2;
    cppev::EvBuffer buf;
    buf.ensureWritable(big);
    EXPECT_GE(buf.writableBytes(), big);
}

// ---------------------------------------------------------------------------
// Prepend
// ---------------------------------------------------------------------------

TEST(EvBufferTest, PrependAddsToFront) {
    cppev::EvBuffer buf;
    buf.append("data");
    size_t before = buf.readableBytes();
    uint32_t header = 0x12345678;
    buf.prepend(&header, sizeof(header));
    EXPECT_EQ(buf.readableBytes(), before + sizeof(header));
}

// ---------------------------------------------------------------------------
// Network byte-order integers — round-trip
// ---------------------------------------------------------------------------

TEST(EvBufferTest, AppendInt64RoundTrip) {
    cppev::EvBuffer buf;
    int64_t v = -1234567890123LL;
    buf.appendInt64(v);
    EXPECT_EQ(buf.readInt64(), v);
    EXPECT_EQ(buf.readableBytes(), static_cast<size_t>(0));
}

TEST(EvBufferTest, AppendInt64PositiveRoundTrip) {
    cppev::EvBuffer buf;
    int64_t v = 9876543210LL;
    buf.appendInt64(v);
    EXPECT_EQ(buf.readInt64(), v);
}

TEST(EvBufferTest, AppendInt32RoundTrip) {
    cppev::EvBuffer buf;
    int32_t v = -42;
    buf.appendInt32(v);
    EXPECT_EQ(buf.readInt32(), v);
    EXPECT_EQ(buf.readableBytes(), static_cast<size_t>(0));
}

TEST(EvBufferTest, AppendInt16RoundTrip) {
    cppev::EvBuffer buf;
    int16_t v = 1000;
    buf.appendInt16(v);
    EXPECT_EQ(buf.readInt16(), v);
    EXPECT_EQ(buf.readableBytes(), static_cast<size_t>(0));
}

TEST(EvBufferTest, AppendInt8RoundTrip) {
    cppev::EvBuffer buf;
    int8_t v = -7;
    buf.appendInt8(v);
    EXPECT_EQ(buf.readInt8(), v);
    EXPECT_EQ(buf.readableBytes(), static_cast<size_t>(0));
}

// ---------------------------------------------------------------------------
// Peek integers (non-consuming)
// ---------------------------------------------------------------------------

TEST(EvBufferTest, PeekInt64NonConsuming) {
    cppev::EvBuffer buf;
    buf.appendInt64(0x0102030405060708LL);
    size_t before = buf.readableBytes();
    int64_t v = buf.peekInt64();
    (void)v;
    EXPECT_EQ(buf.readableBytes(), before);
}

TEST(EvBufferTest, PeekInt32NonConsuming) {
    cppev::EvBuffer buf;
    buf.appendInt32(0x01020304);
    size_t before = buf.readableBytes();
    int32_t v = buf.peekInt32();
    (void)v;
    EXPECT_EQ(buf.readableBytes(), before);
}

// ---------------------------------------------------------------------------
// Network byte order (big-endian) verification
// ---------------------------------------------------------------------------

TEST(EvBufferTest, NetworkByteOrderInt32) {
    cppev::EvBuffer buf;
    buf.appendInt32(static_cast<int32_t>(0x01020304));
    const unsigned char* p = reinterpret_cast<const unsigned char*>(buf.peek());
    EXPECT_EQ(p[0], static_cast<unsigned char>(0x01));
    EXPECT_EQ(p[1], static_cast<unsigned char>(0x02));
    EXPECT_EQ(p[2], static_cast<unsigned char>(0x03));
    EXPECT_EQ(p[3], static_cast<unsigned char>(0x04));
}

// ---------------------------------------------------------------------------
// Move semantics
// ---------------------------------------------------------------------------

TEST(EvBufferTest, MoveConstructor) {
    cppev::EvBuffer src;
    src.append("move-me");
    size_t srcReadable = src.readableBytes();

    cppev::EvBuffer dst(std::move(src));
    // Destination has the original data.
    EXPECT_EQ(dst.readableBytes(), srcReadable);
    EXPECT_EQ(dst.retrieveAllAsString(), "move-me");
    // src is in a moved-from state; do not call methods on it.
}

TEST(EvBufferTest, MoveAssignment) {
    cppev::EvBuffer src;
    src.append("assign-me");
    size_t srcReadable = src.readableBytes();

    cppev::EvBuffer dst;
    dst = std::move(src);
    EXPECT_EQ(dst.readableBytes(), srcReadable);
    EXPECT_EQ(dst.retrieveAllAsString(), "assign-me");
    // src is in a moved-from state; do not call methods on it.
}

// ---------------------------------------------------------------------------
// Swap
// ---------------------------------------------------------------------------

TEST(EvBufferTest, SwapExchangesContents) {
    cppev::EvBuffer a;
    a.append("AAA");
    cppev::EvBuffer b;
    b.append("BBBBB");

    a.swap(b);
    EXPECT_EQ(a.readableBytes(), static_cast<size_t>(5));
    EXPECT_EQ(b.readableBytes(), static_cast<size_t>(3));
    EXPECT_EQ(a.retrieveAllAsString(), "BBBBB");
    EXPECT_EQ(b.retrieveAllAsString(), "AAA");
}

// ---------------------------------------------------------------------------
// ShrinkTo
// ---------------------------------------------------------------------------

TEST(EvBufferTest, ShrinkToReducesCapacity) {
    const size_t minCap = cppev::EvBuffer::kCheapPrepend + cppev::EvBuffer::kInitialSize + 1;
    cppev::EvBuffer buf(4096);
    buf.shrinkTo(0);
    // After shrink with 0 reserve, internal capacity should be near the minimum.
    EXPECT_LT(buf.internalCapacity(), minCap);
}

// ---------------------------------------------------------------------------
// readFd via pipe
// ---------------------------------------------------------------------------

TEST(EvBufferTest, ReadFdFromPipe) {
    int fds[2];
    ASSERT_EQ(::pipe(fds), 0);

    const char msg[] = "pipe-data";
    ssize_t written = ::write(fds[1], msg, sizeof(msg) - 1);
    ASSERT_EQ(written, static_cast<ssize_t>(sizeof(msg) - 1));

    cppev::EvBuffer buf;
    int savedErrno = 0;
    ssize_t n = buf.readFd(fds[0], &savedErrno);

    EXPECT_EQ(n, written);
    EXPECT_EQ(savedErrno, 0);
    EXPECT_EQ(buf.readableBytes(), static_cast<size_t>(written));
    EXPECT_EQ(buf.retrieveAllAsString(), std::string(msg, static_cast<size_t>(written)));

    ::close(fds[0]);
    ::close(fds[1]);
}

TEST(EvBufferTest, ReadFdErrorSetsErrno) {
    cppev::EvBuffer buf;
    int savedErrno = 0;
    ssize_t n = buf.readFd(-1, &savedErrno);
    EXPECT_EQ(n, static_cast<ssize_t>(-1));
    EXPECT_NE(savedErrno, 0);
}

// ---------------------------------------------------------------------------
// Multiple appends then ordered retrieve
// ---------------------------------------------------------------------------

TEST(EvBufferTest, MultipleAppendsThenRetrieve) {
    cppev::EvBuffer buf;
    buf.append("foo");
    buf.append("bar");
    buf.append("baz");
    EXPECT_EQ(buf.readableBytes(), static_cast<size_t>(9));
    std::string result = buf.retrieveAllAsString();
    EXPECT_EQ(result, "foobarbaz");
}

}  // namespace
