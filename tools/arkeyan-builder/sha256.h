// SHA-256 (FIPS 180-4) of a file, as lowercase hex; empty when the file cannot be read.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>

std::string Sha256File(const std::filesystem::path& path);
std::string Sha256Text(const std::string& text);
std::string Sha256Bytes(const void* data, size_t size);

using Sha256Digest = std::array<uint8_t, 32>;

// Incremental SHA-256 with the raw digest; Finish resets it for the next message.
class Sha256Hasher
{
public:
    Sha256Hasher();
    ~Sha256Hasher();
    void Update(const void* data, size_t size);
    Sha256Digest Finish();

private:
    struct State;
    std::unique_ptr<State> state;
};

Sha256Digest Sha256Raw(const void* data, size_t size);
