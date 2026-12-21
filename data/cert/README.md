# Embedded HTTPS Certificate Bundle

`x509_crt_bundle.bin` is an ESP-IDF x509 certificate bundle generated from
Certifi 2026.10.23 CA roots for the Cardputer OS RSS Reader.

Generation command (using ESP-IDF `gen_crt_bundle.py` and a certifi PEM):

```bash
python3 gen_crt_bundle.py --quiet --input <certifi>/cacert.pem
mv x509_crt_bundle x509_crt_bundle.bin
```

The binary is embedded only by the `app-rss-reader` PlatformIO environment and
is passed to `WiFiClientSecure::setCACertBundle()`. TLS verification is never
disabled. Re-generate and revalidate this bundle when updating the CA source.

RSS Reader 0.5.5 keeps this exact bundle but installs an application-local
verification callback through `--wrap=arduino_esp_crt_bundle_attach`. It accepts
an embedded trust anchor only when the certificate subject and public key both
match, including cross-signed forms of that anchor. Normal issuer signature,
hostname, expiry and usage checks remain enabled. No obsolete root is added
back to work around cross-signing. Other applications retain their SDK verifier.

SHA-256: `8ca330673e7ecd07610eecfaffd23aba8b9ceca10a381d3878f268348edf5aec`
