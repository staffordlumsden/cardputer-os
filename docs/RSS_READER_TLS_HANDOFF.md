# RSS Reader 0.5.5 — TLS trust-chain repair

## Outcome

The reported `TLS ERROR -12288` is reproduced with the original ESP32
certificate callback and corrected in RSS Reader 0.5.5 by recognising existing
trusted cross-signed anchors. Source, native security tests, live host TLS,
firmware build and package integrity checks pass. Device testing is pending.

## Cause and reproduction

The existing CA bundle exactly matches Certifi 2026.10.23: 118 roots,
54,752 bytes, SHA-256
`8ca330673e7ecd07610eecfaffd23aba8b9ceca10a381d3878f268348edf5aec`.
It contains the relevant Google roots. The older Arduino 2.0.16 verifier
searches only the current certificate's **issuer**, so it can follow a
cross-signed Google root to an older GlobalSign issuer absent from the current
trust store instead of terminating at the already-trusted Google key.

Public certificate chains were collected via verified TLS 1.2 connections for
all 34 initial hosts in the curated OPML. The actual, unmodified installed
`WiFiClientSecure/src/esp_crt_bundle.c`, compiled against native Mbed TLS
**2.28.7** (the same version as the firmware), returned **-12288 for 16/34**.
Examples include Simon Willison, Ollama, Inside Higher Ed, CNX Software,
Fratello, Worn & Wound, HODINKEE and Australian Aviation. The repaired production
callback passes **34/34 captured chains** and **34/34 live host TLS handshakes**.
This identifies a common cause without asking the user to classify 30 feeds.
It does not prove every device failure has the same cause.

The upstream discussion documents the same class of cross-signing failure:
[Arduino-ESP32 issue 8626](https://github.com/espressif/arduino-esp32/issues/8626).
The repair retains the current trust set rather than adding a retired issuer.

## Files changed in this repair

New application files:

- `apps/rss-reader/src/TlsRootBundle.h`
- `apps/rss-reader/src/TlsRootBundle.cpp`
- `apps/rss-reader/src/RssTlsVerifier.h`
- `apps/rss-reader/src/RssTlsVerifier.cpp`
- `apps/rss-reader/src/RssTlsHook.cpp`

Existing files modified:

- `platformio.ini` — one linker flag inside `app-rss-reader` only
- `apps/rss-reader/manifest.json`
- `apps/rss-reader/README.md`
- `apps/rss-reader/src/FeedRefreshClient.cpp`
- `apps/rss-reader/src/FeedRefreshStatus.cpp`
- `data/cert/README.md` (the binary bundle itself is unchanged)
- `tests/test_rss_reader_contract.py`
- `tests/test_rss_refresh_http.cpp`
- `tests/fakes/rss_http/WiFiClient.h`
- `tests/fakes/rss_http/HTTPClient.h`
- `README.md`
- `docs/ARCHITECTURE_AND_VALIDATION.md`

New test/tool/documentation files:

- `tests/test_rss_tls.py`
- `tests/test_rss_tls_bundle.cpp`
- `tests/test_rss_tls_native.cpp`
- `tools/test_rss_tls_native.py`
- `docs/RSS_READER_TLS_HANDOFF.md`

Regenerated artifacts:

- `dist/app-rss-reader/app-rss-reader-firmware.bin`
- `dist/app-rss-reader/app-rss-reader-firmware.bin.sha256`
- `dist/sd/apps/rss-reader/app.bin`
- `dist/sd/apps/rss-reader/manifest.json`

## Behaviour and safety

- A provided CA can terminate the chain only when its **complete raw subject
  and complete SubjectPublicKeyInfo DER** both match an embedded trust anchor.
  A matching name alone cannot establish trust. Existing short chains still
  require a valid cryptographic issuer signature.
- The callback preserves hostname, time, usage, weak-key and other validation
  flags. A weak signature on a non-anchor certificate remains rejected. Only
  the optional cross-signature on an already exact-matched trust anchor is
  unnecessary to establish trust in that anchor.
- `MBEDTLS_SSL_VERIFY_REQUIRED` is set explicitly. Invalid bundle input returns
  a **negative** error, because Arduino's caller checks `ret < 0`. No insecure
  TLS mode or HTTPS-to-HTTP fallback is introduced.
- `--wrap=arduino_esp_crt_bundle_attach` applies only to RSS Reader. ELF
  disassembly confirms the actual SDK TLS call resolves to the wrapper; the
  launcher and display-test ELFs contain no wrapper. Shared SDK/toolchain
  files and other environments were not edited.
- Root indexing is bounded below 1 KiB: at most 200 roots / 64 KiB bundle,
  at most 2 KiB per DN/key, exact lengths, complete bounds validation and
  support for duplicate names. All trust bytes remain immutable firmware data.
- ParsedFeed and XML state allocation now happens after HTTP headers, leaving
  approximately 33 KiB additional heap during the TLS handshake. A host
  regression checks that no payload exists when GET begins, including failure.
- Remaining `-12288` errors display `TLS TRUST CHAIN FAILED (-12288)`.
  Serial diagnostics retain TLS codes and report the rejected issuer and
  underlying cryptographic verification error.
- Existing feed/category/configuration, article cache formats, reader, font
  sizes, keyboard shortcuts, OPML, display layout and SPI discipline remain.

## Verification commands and outcomes

```bash
# Provision pinned native Mbed TLS once (CMake, compiler, Python cryptography).
python3 tools/test_rss_tls_native.py

# Complete suite, including native TLS tests. This session reused its prepared
# verified cache; omit RSS_TLS_NATIVE_CACHE when using the default .pio cache.
RSS_TLS_NATIVE_CACHE=/tmp/cardputer-rss-tls-native \
  python3 -m unittest discover -s tests -p 'test_*.py' -v

# Security fixtures, sanitizers, captured chains and live feed-host TLS.
python3 tools/test_rss_tls_native.py \
  --cache /tmp/cardputer-rss-tls-native --no-download --sanitize \
  --chains-dir /tmp/cardputer-rss-tls-diagnostic --live-bundled-feeds

c++ -std=c++11 -Isdk/config/src tests/test_display_profile.cpp \
  sdk/config/src/DisplayProfile.cpp -o /tmp/cardputer-profile-test \
  && /tmp/cardputer-profile-test
pio run -e app-rss-reader
pio run -e launcher-cardputer-adv
pio run -e app-display-test
python3 tools/package_app.py --manifest apps/rss-reader/manifest.json \
  --binary .pio/build/app-rss-reader/firmware.bin --out dist/sd/apps/rss-reader
git diff --check
git status --short
```

Results: **75/75 tests pass**, all three builds pass, display-profile test
passes, native certificate validation and live TLS pass **34/34**, sanitizer
checks pass, and package verification passes. The captured server files are
temporary public diagnostic data, not repository fixtures. Optional live tests
check initial feed hosts, not redirects, HTTP status or article content.

Native security fixtures cover RSA and ECDSA anchors; short/cross-signed
chains; duplicate CA names; rejection of wrong hostnames, expired leaf and
intermediate certificates, untrusted roots, a same-name/wrong-key forged CA,
tampered signatures and missing intermediates; preservation of usage/other
policy flags and non-anchor weak-hash rejection; malformed/oversized bundles;
and required-verification configuration. Synthetic private keys exist only in
test-process memory.

The native dependency is downloaded from the official Mbed TLS v2.28.7 archive
and SHA-256 pinned to
`1df6073f0cf6a4e1953890bf5e0de2a8c7e6be50d6d6c69fa9fefcb1d14e981a`.
Later native runs are offline. Without preparation, that optional native test
clearly skips; the complete run above had no skips.

Firmware binary: **1,351,168 bytes**; SHA-256
`85b0ed5af9d7a644acf8b7d0c1e5343ce6e2466a006ec644b49305af82506558`.
Linked program: 1,350,797 bytes. Static RAM: **162,688 / 327,680 (49.6%)**.
Worker stack remains 16,384 bytes. No framebuffer was added. Existing article,
network-response and cache limits remain documented in the app README.
Launcher/display-test exported artifacts were compared with their previous
snapshot and remain byte-identical.

## Deployment and remaining acceptance

The verified installable package is `dist/sd/apps/rss-reader/` with the unchanged
curated OPML. After the user mounted the 32 GB FAT32 `<sd-volume>` card
(`/dev/disk4s1`), **0.5.5 was copied to `SD:/apps/rss-reader/` and verified
byte-for-byte against the host package**, including the manifest size and
SHA-256 above. Hash comparisons confirmed 23 configuration/cache/OPML/unrelated
app files remained unchanged. The obsolete 0.5.4 staging backup was removed
after verification. `diskutil eject <sd-mount>` succeeded and the
unmount was confirmed.

The user must still install/launch **0.5.5 through APPS** on the Cardputer;
copying the SD package does not replace the currently installed OTA image.
Physical installation and refresh of this build remain unverified. This
deployment changed no firmware source; prior build and test results above
apply to the identical copied artifact.

Not verified: physical refresh on 0.5.5, actual ESP32 heap/stack minima,
long-running refresh/reader responsiveness and radio/SD/display concurrency.
Host TLS cannot substitute for device acceptance. No hardware was flashed,
and no commit, push or publication was performed.

Specialist review needed: **no additional specialist is required for this
scoped application repair**; physical Cardputer acceptance remains pending.

Worktree warning: prior RSS work was already untracked, and `README.md`,
`docs/ARCHITECTURE_AND_VALIDATION.md` and `platformio.ini` were already modified.
All pre-existing changes were preserved. The only new INI edit is the RSS-only
linker flag. Unlisted prior RSS files, other apps, shared SDK, partition table,
bootloader configuration and the CA binary were not changed.
