// The signing key of the games' APKs: ECDSA on NIST P-256 with SHA-256 (FIPS 186-5, SEC 1), deterministic nonces
// (RFC 6979), a self-signed X.509 certificate (RFC 5280) and the key file the launcher keeps on the device.
#pragma once

#include "sha256.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace apk
{
    using Bytes = std::vector<uint8_t>;
    using Scalar = std::array<uint8_t, 32>;     // big-endian
    using PublicKey = std::array<uint8_t, 65>;  // SEC 1 uncompressed point: 0x04, x, y
    using Signature = std::array<uint8_t, 64>;  // r, s (big-endian)

    Sha256Digest HmacSha256(const Bytes& key, const Bytes& message);

    // False when the scalar is not a private key (0, or not below the group order).
    bool P256PublicKey(const Scalar& privateKey, PublicKey& publicKey);
    Signature P256Sign(const Scalar& privateKey, const Sha256Digest& hash);
    bool P256Verify(const PublicKey& publicKey, const Sha256Digest& hash, const Signature& signature);

    // DER: the signature as an ECDSA-Sig-Value, the key as a SubjectPublicKeyInfo.
    Bytes SignatureDer(const Signature& signature);
    Bytes PublicKeyDer(const PublicKey& publicKey);
    // A self-signed certificate of the key; the same key always gives the same bytes.
    Bytes SelfSignedCertificate(const Scalar& privateKey);

    struct SigningKey
    {
        Scalar privateKey{};
        PublicKey publicKey{};
        Bytes certificate; // DER
    };

    // The key in this file, or a new one written there first. Installed games are updated only by an APK with the same
    // certificate, so the file keeps the certificate too. Throws std::runtime_error.
    SigningKey LoadOrCreateKey(const std::filesystem::path& file);
}
