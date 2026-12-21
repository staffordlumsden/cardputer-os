// Link the production verifier against native Mbed TLS 2.28.7, matching the
// pinned ESP32 core. Fixtures are signed offline by test_rss_tls_native.py.
#include <cassert>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>
#include <mbedtls/ctr_drbg.h>
#include <mbedtls/entropy.h>
#include <mbedtls/net_sockets.h>
#include <mbedtls/x509_crt.h>

#include "RssTlsVerifier.h"

using namespace cardputer_os::rss_reader;

static int connectHost(const char* bundlePath, const char* host) {
    std::ifstream input(bundlePath, std::ios::binary);
    assert(input.good());
    const std::vector<uint8_t> roots(std::istreambuf_iterator<char>(input), {});
    mbedtls_net_context socket;
    mbedtls_net_init(&socket);
    mbedtls_entropy_context entropy;
    mbedtls_entropy_init(&entropy);
    mbedtls_ctr_drbg_context random;
    mbedtls_ctr_drbg_init(&random);
    mbedtls_ssl_config configuration;
    mbedtls_ssl_config_init(&configuration);
    mbedtls_ssl_context ssl;
    mbedtls_ssl_init(&ssl);
    const char* personalisation = "rss-native-tls-test";
    int result = mbedtls_ctr_drbg_seed(&random, mbedtls_entropy_func, &entropy,
        reinterpret_cast<const uint8_t*>(personalisation), std::strlen(personalisation));
    if (!result) result = mbedtls_ssl_config_defaults(&configuration,
        MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT);
    if (!result) result = configureRssTls(&configuration, roots.data(), roots.size());
    mbedtls_ssl_conf_rng(&configuration, mbedtls_ctr_drbg_random, &random);
    mbedtls_ssl_conf_read_timeout(&configuration, 12000);
    if (!result) result = mbedtls_ssl_setup(&ssl, &configuration);
    if (!result) result = mbedtls_ssl_set_hostname(&ssl, host);
    if (!result) result = mbedtls_net_connect(&socket, host, "443", MBEDTLS_NET_PROTO_TCP);
    mbedtls_ssl_set_bio(&ssl, &socket, mbedtls_net_send, mbedtls_net_recv, mbedtls_net_recv_timeout);
    if (!result) {
        do {
            result = mbedtls_ssl_handshake(&ssl);
        } while (result == MBEDTLS_ERR_SSL_WANT_READ || result == MBEDTLS_ERR_SSL_WANT_WRITE);
    }
    if (!result && mbedtls_ssl_get_verify_result(&ssl) != 0) result = -1;
    std::printf("LIVE_NATIVE_TLS %s result=%d\n", host, result);
    mbedtls_net_free(&socket);
    mbedtls_ssl_free(&ssl);
    mbedtls_ssl_config_free(&configuration);
    mbedtls_ctr_drbg_free(&random);
    mbedtls_entropy_free(&entropy);
    return result ? 1 : 0;
}

static int verify(const char* bundlePath, const char* chainPath, const char* host,
                    uint32_t* resultFlags = nullptr) {
    std::ifstream input(bundlePath, std::ios::binary);
    assert(input.good());
    const std::vector<uint8_t> roots(std::istreambuf_iterator<char>(input), {});
    mbedtls_ssl_config configuration;
    mbedtls_ssl_config_init(&configuration);
    assert(configureRssTls(&configuration, roots.data(), roots.size()) == 0);
    assert(configuration.authmode == MBEDTLS_SSL_VERIFY_REQUIRED);
    mbedtls_x509_crt chain;
    mbedtls_x509_crt_init(&chain);
    assert(mbedtls_x509_crt_parse_file(&chain, chainPath) == 0);
    uint32_t flags = 0;
    const int result = mbedtls_x509_crt_verify(&chain, configuration.ca_chain, nullptr,
        host, &flags, configuration.f_vrfy, configuration.p_vrfy);
    if (resultFlags) *resultFlags = flags;
    mbedtls_x509_crt_free(&chain);
    mbedtls_ssl_config_free(&configuration);
    return result;
}

int main(int argc, char** argv) {
    if (argc == 4 && std::strcmp(argv[1], "--connect") == 0) {
        return connectHost(argv[2], argv[3]);
    }
    if (argc == 5 && std::strcmp(argv[1], "--verify") == 0) {
        const int result = verify(argv[2], argv[3], argv[4]);
        std::printf("NATIVE_TLS %s result=%d\n", argv[4], result);
        return result ? 1 : 0;
    }
    assert(argc == 2);
    for (const char* family : {"rsa", "ec"}) {
        const std::string prefix = std::string(argv[1]) + "/" + family;
        const std::string bundle = prefix + "-roots.bin";
        const std::string cross = prefix + "-cross.pem";
        assert(verify(bundle.c_str(), (prefix + "-short.pem").c_str(), "reader.test") == 0);
        assert(verify(bundle.c_str(), cross.c_str(), "reader.test") == 0);
        assert(verify((prefix + "-duplicate-dn.bin").c_str(),
                        (prefix + "-short.pem").c_str(), "reader.test") == 0);
        uint32_t flags = 0;
        assert(verify(bundle.c_str(), cross.c_str(), "wrong.test", &flags) != 0);
        assert(flags & MBEDTLS_X509_BADCERT_CN_MISMATCH);
        assert(verify(bundle.c_str(), (prefix + "-expired.pem").c_str(), "reader.test", &flags) != 0);
        assert(flags & MBEDTLS_X509_BADCERT_EXPIRED);
        for (const char* bad : {"-same-name-wrong-key.pem", "-tampered.pem",
                                "-unknown.pem", "-missing-intermediate.pem", "-expired-intermediate.pem"}) {
            assert(verify(bundle.c_str(), (prefix + bad).c_str(), "reader.test") != 0);
        }
        std::ifstream input(bundle, std::ios::binary);
        const std::vector<uint8_t> roots(std::istreambuf_iterator<char>(input), {});
        mbedtls_ssl_config policy;
        mbedtls_ssl_config_init(&policy);
        assert(configureRssTls(&policy, roots.data(), roots.size()) == 0);
        mbedtls_x509_crt chain;
        mbedtls_x509_crt_init(&chain);
        assert(mbedtls_x509_crt_parse_file(&chain, cross.c_str()) == 0);
        assert(chain.next && chain.next->next);
        for (uint32_t extra : {uint32_t(MBEDTLS_X509_BADCERT_EXPIRED),
                               uint32_t(MBEDTLS_X509_BADCERT_CN_MISMATCH),
                               uint32_t(MBEDTLS_X509_BADCERT_KEY_USAGE),
                               uint32_t(MBEDTLS_X509_BADCERT_OTHER)}) {
            uint32_t rejected = MBEDTLS_X509_BADCERT_NOT_TRUSTED | extra;
            const uint32_t original = rejected;
            assert(policy.f_vrfy(policy.p_vrfy, chain.next->next, 2, &rejected) == 0);
            assert(rejected == original);
        }
        uint32_t weak = MBEDTLS_X509_BADCERT_NOT_TRUSTED | MBEDTLS_X509_BADCERT_BAD_MD;
        assert(policy.f_vrfy(policy.p_vrfy, chain.next, 1, &weak) == 0);
        assert(weak & MBEDTLS_X509_BADCERT_BAD_MD);
        mbedtls_x509_crt_free(&chain);
        mbedtls_ssl_config_free(&policy);
    }
    mbedtls_ssl_config configuration;
    mbedtls_ssl_config_init(&configuration);
    assert(configureRssTls(&configuration, nullptr, 0) < 0);
    assert(configuration.authmode == MBEDTLS_SSL_VERIFY_REQUIRED);
    assert(configureRssTls(nullptr, nullptr, 0) < 0);
    mbedtls_ssl_config_free(&configuration);
    std::puts("RSS native TLS certificate security tests passed!");
}
