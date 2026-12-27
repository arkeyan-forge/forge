#pragma once

// Finds a Wii U game's shaders: in its archives (Alchemy's IGA and IGZ), in its executable (the GFX2 files and the
// structures compiled into it) and in a folder of dumped ones.
#include "wiiu/latte/program.h"
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

namespace latte
{
    struct FoundShader
    {
        Stage stage = Stage::Pixel;
        std::vector<uint32_t> registers; // GX2VertexShader's or GX2PixelShader's, in the host's byte order
        std::vector<uint8_t> program;
        std::string name; // where it comes from: "Unlit.igz:27"
    };

    // Adds the shaders of an archive, an executable (.rpx) or a folder (<name>.bin, the program, beside <name>.reg, the
    // structure as the console stores it, for a vertex shader whose name starts with "vs"). What cannot be read is
    // described in `errors`.
    void FindShaders(
        const std::filesystem::path& from, std::vector<FoundShader>& out, std::vector<std::string>& errors);

    // The same from memory: one IGZ file, and the GFX2 files anywhere in `data`.
    void FindInIgz(std::span<const uint8_t> igz, const std::string& name, std::vector<FoundShader>& out,
        std::vector<std::string>& errors);
    void FindInGfx2(std::span<const uint8_t> data, const std::string& name, std::vector<FoundShader>& out);
}
