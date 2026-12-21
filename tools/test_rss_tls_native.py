#!/usr/bin/env python3
"""Prepare pinned host Mbed TLS and test the actual RSS certificate verifier.

Dependencies: CMake, a C/C++ compiler and Python cryptography. The first run
downloads a SHA-256-pinned Mbed TLS 2.28.7 source archive; later runs are offline.
Build state stays in .pio/rss-tls-native or RSS_TLS_NATIVE_CACHE.
"""

import argparse
import concurrent.futures
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import tarfile
import tempfile
import urllib.request
import urllib.parse
import xml.etree.ElementTree as ET

ROOT = Path(__file__).resolve().parents[1]
VERSION = "2.28.7"
ARCHIVE_SHA256 = "1df6073f0cf6a4e1953890bf5e0de2a8c7e6be50d6d6c69fa9fefcb1d14e981a"


def prepare(cache, no_download):
    source = cache / f"mbedtls-{VERSION}"
    build = cache / f"build-{VERSION}"
    cache.mkdir(parents=True, exist_ok=True)
    archive = cache / f"mbedtls-{VERSION}.tar.gz"
    if not archive.is_file():
        if no_download:
            raise RuntimeError("Run python3 tools/test_rss_tls_native.py once to prepare host TLS tests")
        url = f"https://codeload.github.com/Mbed-TLS/mbedtls/tar.gz/refs/tags/v{VERSION}"
        with urllib.request.urlopen(url, timeout=30) as response:
            data = response.read(16 * 1024 * 1024 + 1)
        if hashlib.sha256(data).hexdigest() != ARCHIVE_SHA256:
            raise RuntimeError("Native Mbed TLS archive checksum mismatch")
        archive.write_bytes(data)
    if hashlib.sha256(archive.read_bytes()).hexdigest() != ARCHIVE_SHA256:
        raise RuntimeError("Cached Mbed TLS archive checksum mismatch")
    if not source.is_dir():
        with tarfile.open(archive) as bundle:
            bundle.extractall(cache, filter="data")
    libraries = [build / "library" / name for name in
                 ("libmbedtls.a", "libmbedx509.a", "libmbedcrypto.a")]
    if not all(path.is_file() for path in libraries):
        with (cache / "build.log").open("w") as log:
            subprocess.run(["cmake", "-S", str(source), "-B", str(build),
                            "-DENABLE_TESTING=OFF", "-DENABLE_PROGRAMS=OFF",
                            "-DCMAKE_BUILD_TYPE=Release", "-DCMAKE_POLICY_VERSION_MINIMUM=3.5"],
                           stdout=log, stderr=log, check=True)
            subprocess.run(["cmake", "--build", str(build), "-j4"],
                           stdout=log, stderr=log, check=True)
    return source, libraries


def fixtures(directory):
    # Private keys exist in memory only. All files are synthetic public certs.
    from datetime import datetime, timezone
    from cryptography import x509
    from cryptography.hazmat.primitives import hashes, serialization
    from cryptography.hazmat.primitives.asymmetric import ec, rsa
    from cryptography.x509.oid import NameOID

    start = datetime(2020, 1, 1, tzinfo=timezone.utc)
    end = datetime(2050, 1, 1, tzinfo=timezone.utc)
    expired = datetime(2021, 1, 1, tzinfo=timezone.utc)
    serial = 1

    def name(text):
        return x509.Name([x509.NameAttribute(NameOID.COMMON_NAME, text)])

    def certificate(subject, issuer, public_key, signing_key, ca, expiry=end, dns=None):
        nonlocal serial
        serial += 1
        builder = (x509.CertificateBuilder().subject_name(subject).issuer_name(issuer)
                   .public_key(public_key).serial_number(serial)
                   .not_valid_before(start).not_valid_after(expiry)
                   .add_extension(x509.BasicConstraints(ca=ca, path_length=None), True))
        if dns:
            builder = builder.add_extension(x509.SubjectAlternativeName([x509.DNSName(dns)]), False)
        return builder.sign(signing_key, hashes.SHA256())

    def write_chain(path, chain):
        path.write_bytes(b"".join(c.public_bytes(serialization.Encoding.PEM) for c in chain))

    def write_bundle(path, roots):
        entries = sorted((c.subject.public_bytes(), c.public_key().public_bytes(
            serialization.Encoding.DER, serialization.PublicFormat.SubjectPublicKeyInfo)) for c in roots)
        path.write_bytes(len(entries).to_bytes(2, "big") + b"".join(
            len(n).to_bytes(2, "big") + len(k).to_bytes(2, "big") + n + k for n, k in entries))

    for family in ("rsa", "ec"):
        make_key = (lambda: rsa.generate_private_key(65537, 2048)) if family == "rsa" else (
            lambda: ec.generate_private_key(ec.SECP384R1()))
        anchor_key, legacy_key, intermediate_key, leaf_key, rogue_key = [make_key() for _ in range(5)]
        anchor_name, legacy_name, inter_name = name("Trusted RSS Root"), name("Untrusted Old Root"), name("RSS Intermediate")
        anchor = certificate(anchor_name, anchor_name, anchor_key.public_key(), anchor_key, True)
        cross = certificate(anchor_name, legacy_name, anchor_key.public_key(), legacy_key, True)
        intermediate = certificate(inter_name, anchor_name, intermediate_key.public_key(), anchor_key, True)
        leaf = certificate(name("reader.test"), inter_name, leaf_key.public_key(), intermediate_key, False, dns="reader.test")
        prefix = directory / family
        write_bundle(Path(str(prefix) + "-roots.bin"), [anchor])
        rogue_anchor = certificate(anchor_name, anchor_name, rogue_key.public_key(), rogue_key, True)
        write_bundle(Path(str(prefix) + "-duplicate-dn.bin"), [rogue_anchor, anchor])
        write_chain(Path(str(prefix) + "-short.pem"), [leaf, intermediate])
        write_chain(Path(str(prefix) + "-cross.pem"), [leaf, intermediate, cross])
        bad_leaf = certificate(name("reader.test"), inter_name, leaf_key.public_key(), intermediate_key,
                               False, expired, "reader.test")
        write_chain(Path(str(prefix) + "-expired.pem"), [bad_leaf, intermediate, cross])
        bad_intermediate = certificate(inter_name, anchor_name, intermediate_key.public_key(), anchor_key, True, expired)
        write_chain(Path(str(prefix) + "-expired-intermediate.pem"), [leaf, bad_intermediate, cross])
        # Same subject as a trusted root, different key and a fully valid rogue chain.
        rogue_cross = certificate(anchor_name, legacy_name, rogue_key.public_key(), legacy_key, True)
        rogue_intermediate = certificate(inter_name, anchor_name, intermediate_key.public_key(), rogue_key, True)
        write_chain(Path(str(prefix) + "-same-name-wrong-key.pem"), [leaf, rogue_intermediate, rogue_cross])
        unknown = certificate(name("Unknown Root"), name("Unknown Root"), legacy_key.public_key(), legacy_key, True)
        unknown_leaf = certificate(name("reader.test"), unknown.subject, leaf_key.public_key(), legacy_key, False, dns="reader.test")
        write_chain(Path(str(prefix) + "-unknown.pem"), [unknown_leaf, unknown])
        write_chain(Path(str(prefix) + "-missing-intermediate.pem"), [leaf, cross])
        tampered = bytearray(leaf.public_bytes(serialization.Encoding.DER))
        tampered[-1] ^= 1
        write_chain(Path(str(prefix) + "-tampered.pem"),
                    [x509.load_der_x509_certificate(bytes(tampered)), intermediate, cross])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cache", type=Path, default=Path(os.environ.get("RSS_TLS_NATIVE_CACHE", ROOT / ".pio/rss-tls-native")))
    parser.add_argument("--no-download", action="store_true")
    parser.add_argument("--sanitize", action="store_true")
    parser.add_argument("--chains-dir", type=Path, help="Optional captured public server chains + chains.json")
    parser.add_argument("--live-bundled-feeds", action="store_true", help="Optional live TLS 1.2 handshakes for every bundled feed host")
    args = parser.parse_args()
    source, libraries = prepare(args.cache.resolve(), args.no_download)
    with tempfile.TemporaryDirectory(prefix="rss-tls-test-") as temp:
        directory = Path(temp)
        fixtures(directory)
        binary = directory / "rss-tls-test"
        command = [shutil.which("c++") or "c++", "-std=c++11", "-Wall", "-Wextra", "-Werror",
                   "-I" + str(source / "include"), "-I" + str(ROOT / "apps/rss-reader/src")]
        if args.sanitize:
            command += ["-fsanitize=address,undefined", "-fno-omit-frame-pointer"]
        command += [str(ROOT / path) for path in ("tests/test_rss_tls_native.cpp",
                    "apps/rss-reader/src/TlsRootBundle.cpp", "apps/rss-reader/src/RssTlsVerifier.cpp")]
        subprocess.run(command + [str(path) for path in libraries] + ["-o", str(binary)], check=True)
        subprocess.run([str(binary), str(directory)], check=True)
        if args.chains_dir:
            rows = json.loads((args.chains_dir / "chains.json").read_text())
            for row in rows:
                host = row["host"]
                subprocess.run([str(binary), "--verify", str(ROOT / "data/cert/x509_crt_bundle.bin"),
                                str(args.chains_dir / (host + "-chain.pem")), host], check=True)
            print(f"Public feed certificate chains verified: {len(rows)}")
        if args.live_bundled_feeds:
            hosts = sorted({urllib.parse.urlsplit(outline.attrib["xmlUrl"]).hostname
                for outline in ET.parse(ROOT / "apps/rss-reader/curated_feeds.opml").iter("outline")
                if "xmlUrl" in outline.attrib})

            def connect(host):
                completed = subprocess.run([str(binary), "--connect",
                    str(ROOT / "data/cert/x509_crt_bundle.bin"), host],
                    text=True, capture_output=True, timeout=25)
                return host, completed

            failures = []
            with concurrent.futures.ThreadPoolExecutor(max_workers=4) as pool:
                for host, completed in pool.map(connect, hosts):
                    print(completed.stdout.strip(), flush=True)
                    if completed.returncode:
                        failures.append(host)
            print(f"Live native TLS handshakes: {len(hosts) - len(failures)}/{len(hosts)}")
            if failures:
                raise RuntimeError(f"Native TLS failed for: {failures}")


if __name__ == "__main__":
    main()
