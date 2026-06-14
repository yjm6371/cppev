#include "ev_tls_context.h"

#include <openssl/err.h>
#include <openssl/x509.h>

#include <stdexcept>
#include <string>

namespace cppev {
namespace tls {

namespace {

// Returns a human-readable string from the OpenSSL error queue and clears it.
std::string sslErrorString() {
    unsigned long err = ERR_get_error();
    if (err == 0) {
        return "(no OpenSSL error)";
    }
    char buf[256];
    ERR_error_string_n(err, buf, sizeof(buf));
    return buf;
}

SSL_CTX* makeCtx() {
    SSL_CTX* ctx = SSL_CTX_new(TLS_method());
    if (!ctx) {
        throw std::runtime_error("SSL_CTX_new failed: " + sslErrorString());
    }
    // Require TLS 1.2 or higher; TLS 1.0 / 1.1 are obsolete.
    SSL_CTX_set_min_proto_version(ctx, TLS1_2_VERSION);
    return ctx;
}

}  // namespace

EvTlsContext EvTlsContext::server(const std::string& certPath,
                                  const std::string& keyPath,
                                  const std::string& caPath,
                                  bool               skipTimeCheck) {
    SSL_CTX* ctx = makeCtx();

    if (SSL_CTX_use_certificate_chain_file(ctx, certPath.c_str()) != 1) {
        SSL_CTX_free(ctx);
        throw std::runtime_error("SSL_CTX_use_certificate_chain_file failed: "
                                 + sslErrorString());
    }
    if (SSL_CTX_use_PrivateKey_file(ctx, keyPath.c_str(), SSL_FILETYPE_PEM) != 1) {
        SSL_CTX_free(ctx);
        throw std::runtime_error("SSL_CTX_use_PrivateKey_file failed: "
                                 + sslErrorString());
    }
    if (SSL_CTX_check_private_key(ctx) != 1) {
        SSL_CTX_free(ctx);
        throw std::runtime_error("SSL_CTX_check_private_key failed: "
                                 + sslErrorString());
    }

    if (!caPath.empty()) {
        // Enable mutual TLS: verify client certificate.
        if (SSL_CTX_load_verify_locations(ctx, caPath.c_str(), nullptr) != 1) {
            SSL_CTX_free(ctx);
            throw std::runtime_error("SSL_CTX_load_verify_locations failed: "
                                     + sslErrorString());
        }
        SSL_CTX_set_verify(ctx,
                           SSL_VERIFY_PEER | SSL_VERIFY_FAIL_IF_NO_PEER_CERT,
                           nullptr);
    }

    if (skipTimeCheck) {
        // X509_V_FLAG_NO_CHECK_TIME bypasses notBefore/notAfter validation only;
        // chain and signature checks remain fully active.
        X509_VERIFY_PARAM* param = SSL_CTX_get0_param(ctx);
        X509_VERIFY_PARAM_set_flags(param, X509_V_FLAG_NO_CHECK_TIME);
    }

    return EvTlsContext(ctx);
}

EvTlsContext EvTlsContext::client(bool               verifyPeer,
                                  const std::string& caPath,
                                  const std::string& certPath,
                                  const std::string& keyPath,
                                  bool               skipTimeCheck) {
    SSL_CTX* ctx = makeCtx();

    if (verifyPeer) {
        if (!caPath.empty()) {
            if (SSL_CTX_load_verify_locations(ctx, caPath.c_str(), nullptr) != 1) {
                SSL_CTX_free(ctx);
                throw std::runtime_error("SSL_CTX_load_verify_locations failed: "
                                         + sslErrorString());
            }
        } else {
            // Use the system default CA bundle.
            SSL_CTX_set_default_verify_paths(ctx);
        }
        SSL_CTX_set_verify(ctx, SSL_VERIFY_PEER, nullptr);
    } else {
        SSL_CTX_set_verify(ctx, SSL_VERIFY_NONE, nullptr);
    }

    if (!certPath.empty()) {
        if (SSL_CTX_use_certificate_chain_file(ctx, certPath.c_str()) != 1) {
            SSL_CTX_free(ctx);
            throw std::runtime_error("SSL_CTX_use_certificate_chain_file failed: "
                                     + sslErrorString());
        }
    }
    if (!keyPath.empty()) {
        if (SSL_CTX_use_PrivateKey_file(ctx, keyPath.c_str(), SSL_FILETYPE_PEM) != 1) {
            SSL_CTX_free(ctx);
            throw std::runtime_error("SSL_CTX_use_PrivateKey_file failed: "
                                     + sslErrorString());
        }
        if (SSL_CTX_check_private_key(ctx) != 1) {
            SSL_CTX_free(ctx);
            throw std::runtime_error("SSL_CTX_check_private_key failed: "
                                     + sslErrorString());
        }
    }

    if (skipTimeCheck) {
        // X509_V_FLAG_NO_CHECK_TIME bypasses notBefore/notAfter validation only;
        // chain and signature checks remain fully active.
        X509_VERIFY_PARAM* param = SSL_CTX_get0_param(ctx);
        X509_VERIFY_PARAM_set_flags(param, X509_V_FLAG_NO_CHECK_TIME);
    }

    return EvTlsContext(ctx);
}

EvTlsContext::~EvTlsContext() {
    SSL_CTX_free(ctx_);
}

EvTlsContext::EvTlsContext(const EvTlsContext& other) : ctx_(other.ctx_) {
    SSL_CTX_up_ref(ctx_);
}

EvTlsContext& EvTlsContext::operator=(const EvTlsContext& other) {
    if (this != &other) {
        SSL_CTX_free(ctx_);
        ctx_ = other.ctx_;
        SSL_CTX_up_ref(ctx_);
    }
    return *this;
}

}  // namespace tls
}  // namespace cppev
