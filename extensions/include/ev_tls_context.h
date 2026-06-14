// ev_tls_context.h — RAII wrapper around OpenSSL SSL_CTX
//
// EvTlsContext holds an SSL_CTX* and provides static factory methods
// for creating server-side and client-side TLS contexts.  The object is
// copyable via reference counting (SSL_CTX_up_ref / SSL_CTX_free).
//
// Usage (server):
//   EvTlsContext ctx = EvTlsContext::server("server.crt", "server.key");
//   EvTlsAcceptor acc(loop, addr, ctx);
//
// Usage (client):
//   EvTlsContext ctx = EvTlsContext::client();   // default: verify peer
//   EvTlsConnector conn(loop, addr, ctx);
//
// Usage (embedded device with unreliable system clock):
//   EvTlsContext ctx = EvTlsContext::client(true, "", "", "", /*skipTimeCheck=*/true);
//   This skips notBefore/notAfter validation while still verifying the
//   certificate chain and signatures.
#pragma once

#include <openssl/ssl.h>

#include <string>

namespace cppev {
namespace tls {

class EvTlsContext {
public:
    // -- Static factories -------------------------------------------------------

    // Server context: loads certificate and private key. caPath is optional;
    // when supplied it configures client certificate verification (mTLS).
    // skipTimeCheck: set true on devices with unreliable clocks to bypass
    //   certificate notBefore/notAfter validation (X509_V_FLAG_NO_CHECK_TIME).
    //   Chain and signature verification remain active.
    static EvTlsContext server(const std::string& certPath,
                               const std::string& keyPath,
                               const std::string& caPath       = "",
                               bool               skipTimeCheck = false);

    // Client context: verifyPeer enables certificate chain verification.
    // caPath overrides the default CA bundle.  certPath/keyPath enable
    // mutual TLS (mTLS).
    // skipTimeCheck: set true on devices with unreliable clocks to bypass
    //   certificate notBefore/notAfter validation (X509_V_FLAG_NO_CHECK_TIME).
    //   Chain and signature verification remain active.
    static EvTlsContext client(bool               verifyPeer    = true,
                               const std::string& caPath        = "",
                               const std::string& certPath      = "",
                               const std::string& keyPath       = "",
                               bool               skipTimeCheck = false);

    ~EvTlsContext();

    EvTlsContext(const EvTlsContext& other);
    EvTlsContext& operator=(const EvTlsContext& other);

    // Returns the underlying SSL_CTX* for use by EvTlsConnection.
    SSL_CTX* get() const { return ctx_; }

private:
    explicit EvTlsContext(SSL_CTX* ctx) : ctx_(ctx) {}

    SSL_CTX* ctx_;
};

}  // namespace tls
}  // namespace cppev
