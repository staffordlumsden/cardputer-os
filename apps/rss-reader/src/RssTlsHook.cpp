#include "RssTlsVerifier.h"

extern const uint8_t rootca_crt_bundle_start[] asm("_binary_data_cert_x509_crt_bundle_bin_start");
extern const uint8_t rootca_crt_bundle_end[] asm("_binary_data_cert_x509_crt_bundle_bin_end");

// Linker wrapping is limited to app-rss-reader. WiFiClientSecure keeps its
// normal transport, hostname, time, chain and VERIFY_REQUIRED checks. Neither
// the shared SDK nor other firmware environments acquire this callback.
extern "C" int __wrap_arduino_esp_crt_bundle_attach(void* configuration) {
    return cardputer_os::rss_reader::configureRssTls(
        static_cast<mbedtls_ssl_config*>(configuration), rootca_crt_bundle_start,
        static_cast<size_t>(rootca_crt_bundle_end - rootca_crt_bundle_start));
}
