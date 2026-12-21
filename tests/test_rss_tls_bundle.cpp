#include <cassert>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <vector>

#include "TlsRootBundle.h"

using namespace cardputer_os::rss_reader;

int main() {
    std::ifstream input("data/cert/x509_crt_bundle.bin", std::ios::binary);
    assert(input.good());
    const std::vector<uint8_t> data(std::istreambuf_iterator<char>(input), {});
    TlsRootBundle roots;
    assert(roots.open(data.data(), data.size()));
    assert(roots.count() > 100 && roots.count() <= TlsRootBundle::kMaxRoots);
    TlsRootKey key;
    for (size_t i = 0; i < roots.count(); ++i) {
        assert(roots.root(i, key));
        assert(key.subjectLength > 0 && key.keyLength > 0);
        assert(key.subject >= data.data() && key.key + key.keyLength <= data.data() + data.size());
    }
    assert(!roots.root(roots.count(), key));
    for (size_t truncated : {size_t(0), size_t(1), size_t(5), data.size() - 1}) {
        assert(!roots.open(data.data(), truncated));
        assert(roots.count() == 0 && !roots.root(0, key));
    }
    auto corrupt = data;
    corrupt[0] = 255;
    corrupt[1] = 255;
    assert(!roots.open(corrupt.data(), corrupt.size()));
    corrupt = data;
    corrupt[2] = 255;
    corrupt[3] = 255;
    assert(!roots.open(corrupt.data(), corrupt.size()));
    corrupt = data;
    corrupt.push_back(0);
    assert(!roots.open(corrupt.data(), corrupt.size()));
    assert(!roots.open(nullptr, data.size()));
    assert(!roots.open(data.data(), TlsRootBundle::kMaxBytes + 1));
    static_assert(sizeof(TlsRootBundle) < 1024, "Trust index must stay below 1 KiB");
    std::puts("RSS TLS bundle bounds tests passed!");
}
