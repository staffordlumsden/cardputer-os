#include "RssTlsVerifier.h"

#include <cstdio>
#include <cstring>
#include <mbedtls/md.h>
#include <mbedtls/pk.h>
#include <mbedtls/x509_crt.h>

#include "TlsRootBundle.h"

namespace cardputer_os {
namespace rss_reader {
namespace {

TlsRootBundle sRoots;
mbedtls_x509_crt sDummyAnchor;

bool equalBytes(const uint8_t* left, size_t leftLength,
                 const uint8_t* right, size_t rightLength) {
    return left && right && leftLength == rightLength && leftLength > 0 &&
           std::memcmp(left, right, leftLength) == 0;
}

int verifySignature(mbedtls_x509_crt& child, const TlsRootKey& root) {
    const mbedtls_md_info_t* digest = mbedtls_md_info_from_type(child.sig_md);
    if (!digest) return MBEDTLS_ERR_X509_FEATURE_UNAVAILABLE;
    mbedtls_pk_context key;
    mbedtls_pk_init(&key);
    int result = mbedtls_pk_parse_public_key(&key, root.key, root.keyLength);
    if (!result && !mbedtls_pk_can_do(&key, child.sig_pk)) result = MBEDTLS_ERR_PK_TYPE_MISMATCH;
    unsigned char hash[MBEDTLS_MD_MAX_SIZE];
    if (!result) result = mbedtls_md(digest, child.tbs.p, child.tbs.len, hash);
    if (!result) {
        result = mbedtls_pk_verify_ext(child.sig_pk, child.sig_opts, &key, child.sig_md,
                                       hash, mbedtls_md_get_size(digest),
                                       child.sig.p, child.sig.len);
    }
    mbedtls_pk_free(&key);
    return result;
}

int verifyRoot(void*, mbedtls_x509_crt* certificate, int depth, uint32_t* flags) {
    if (!certificate || !flags || !sRoots.count()) return MBEDTLS_ERR_X509_FATAL_ERROR;
    if (!(*flags & MBEDTLS_X509_BADCERT_NOT_TRUSTED)) return 0;

    // Leave expiry, hostname, usage, weak-key and all other policy failures
    // intact. Only root signature hash strength is irrelevant to an anchor,
    // matching the existing ESP bundle's policy for trusted root signatures.
    const uint32_t anchorFlags = MBEDTLS_X509_BADCERT_NOT_TRUSTED | MBEDTLS_X509_BADCERT_BAD_MD;
    if (*flags & ~anchorFlags) return 0;

    TlsRootKey root;
    if (depth > 0 && certificate->ca_istrue) {
        for (size_t i = 0; i < sRoots.count(); ++i) {
            if (!sRoots.root(i, root)) return MBEDTLS_ERR_X509_FATAL_ERROR;
            if (equalBytes(certificate->subject_raw.p, certificate->subject_raw.len,
                            root.subject, root.subjectLength) &&
                equalBytes(certificate->pk_raw.p, certificate->pk_raw.len,
                            root.key, root.keyLength)) {
                *flags &= ~anchorFlags;
                std::printf("[rss-tls] trusted root matched subject and public key depth=%d\n", depth);
                return 0;
            }
        }
    }

    // The cross-signature of an exact embedded anchor is not needed for
    // trust. A weak signature on any other certificate must still fail.
    if (*flags & MBEDTLS_X509_BADCERT_BAD_MD) return 0;

    // Usual short chain: verify the last certificate with its trusted issuer.
    // Try every matching DN; a name alone never establishes trust.
    int reason = MBEDTLS_ERR_X509_CERT_VERIFY_FAILED;
    for (size_t i = 0; i < sRoots.count(); ++i) {
        if (!sRoots.root(i, root)) return MBEDTLS_ERR_X509_FATAL_ERROR;
        if (!equalBytes(certificate->issuer_raw.p, certificate->issuer_raw.len,
                         root.subject, root.subjectLength)) continue;
        reason = verifySignature(*certificate, root);
        if (!reason) {
            *flags &= ~MBEDTLS_X509_BADCERT_NOT_TRUSTED;
            return 0;
        }
    }
    char issuer[144] = {};
    mbedtls_x509_dn_gets(issuer, sizeof(issuer), &certificate->issuer);
    std::printf("[rss-tls] rejected issuer=%s crypto=%d flags=%lu\n",
                issuer, reason, static_cast<unsigned long>(*flags));
    return MBEDTLS_ERR_X509_FATAL_ERROR;
}

}  // namespace

int configureRssTls(mbedtls_ssl_config* configuration,
                     const uint8_t* bundle, size_t length) {
    if (!configuration) return MBEDTLS_ERR_SSL_BAD_INPUT_DATA;
    mbedtls_ssl_conf_authmode(configuration, MBEDTLS_SSL_VERIFY_REQUIRED);
    mbedtls_ssl_conf_ca_chain(configuration, &sDummyAnchor, nullptr);
    mbedtls_ssl_conf_verify(configuration, verifyRoot, nullptr);
    if (!sRoots.open(bundle, length)) return MBEDTLS_ERR_X509_FATAL_ERROR;
    return 0;
}

}  // namespace rss_reader
}  // namespace cardputer_os
