#pragma once

#include <cstddef>
#include <cstdint>
#include <mbedtls/ssl.h>

namespace cardputer_os {
namespace rss_reader {

// Installs an RSS-only verifier for the immutable embedded CA roots. It can
// terminate a cross-signed chain at an exact trusted subject + public key,
// rather than demanding trust in that root's optional cross-signing issuer.
// Returns 0 or a negative mbedTLS error (Arduino 2.0.16 checks ret < 0).
// The RSS worker uses one TLS connection at a time; the view is shared.
int configureRssTls(mbedtls_ssl_config* configuration,
                     const uint8_t* bundle, size_t length);

}  // namespace rss_reader
}  // namespace cardputer_os
