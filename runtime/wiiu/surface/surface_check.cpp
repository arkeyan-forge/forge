// Checks surface.h against a game's own archives (not a test of the suite: it needs the game's files):
//     ArkeyanWiiuSurfaceCheck <list of .pak files, one a line> [read the pixels of one texture in N, default 20]
// Every texture's stored size must be the one computed. For the textures read, each mip level must look like the level
// above it at half its size, and must stop doing so when read with another swizzle or order.
#include "host/art/alchemy_archive.h"
#include "wiiu/surface/surface.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <string>

using namespace wiiu::surface;

namespace
{
    uint32_t FormatOfName(uint32_t hash)
    {
        // FNV-1a of the engine's format names.
        static const std::map<uint32_t, uint32_t> formats = [] {
            std::map<uint32_t, uint32_t> out;
            for (auto [name, format] :
                { std::pair("dxt1_tile_cafe", 0x31u), { "dxt3_tile_cafe", 0x32u }, { "dxt5_tile_cafe", 0x33u },
                    { "dxn_tile_cafe", 0x35u }, { "r8g8b8a8_tile_cafe", 0x1Au }, { "l8a8_tile_cafe", 0x07u },
                    { "l8_tile_cafe", 0x01u }, { "a8_tile_cafe", 0x01u }, { "r5g6b5_tile_cafe", 0x08u } })
            {
                uint32_t value = 0x811C9DC5;
                for (const char* c = name; *c != 0; c++)
                    value = (value ^ uint8_t(*c)) * 0x01000193;
                out[value] = format;
            }
            return out;
        }();
        auto found = formats.find(hash);
        return found != formats.end() ? found->second : 0;
    }

    // The mean of an element's first channel (of a BC block's 16 texels), 0-255.
    float Mean(const uint8_t* element, uint32_t format)
    {
        switch (format)
        {
        case 0x33: element += 8; [[fallthrough]];
        case 0x31:
        {
            const uint32_t c0 = element[0] | element[1] << 8, c1 = element[2] | element[3] << 8;
            const float g0 = float(c0 >> 5 & 63) * 255 / 63, g1 = float(c1 >> 5 & 63) * 255 / 63;
            const bool four = c0 > c1 || format == 0x33;
            const float table[4] = { g0, g1, four ? (2 * g0 + g1) / 3 : (g0 + g1) / 2, four ? (g0 + 2 * g1) / 3 : 0 };
            float sum = 0;
            for (uint32_t i = 0; i < 16; i++)
                sum += table[element[4 + i / 4] >> (i % 4 * 2) & 3];
            return sum / 16;
        }
        case 0x35:
        {
            const float a = element[0], b = element[1];
            uint64_t bits = 0;
            memcpy(&bits, element + 2, 6);
            float sum = 0;
            for (uint32_t i = 0; i < 16; i++, bits >>= 3)
            {
                const uint32_t code = bits & 7;
                if (code < 2)
                    sum += code == 0 ? a : b;
                else if (a > b)
                    sum += (a * float(8 - code) + b * float(code - 1)) / 7;
                else
                    sum += code == 6 ? 0 : code == 7 ? 255 : (a * float(6 - code) + b * float(code - 1)) / 5;
            }
            return sum / 16;
        }
        default: return element[0];
        }
    }

    using Picture = std::vector<float>;
    Picture Means(const Surface& surface, uint32_t index, uint32_t slice, const uint8_t* data, uint32_t xorSwizzle)
    {
        Level level = LevelLayout(surface, index);
        level.swizzle ^= xorSwizzle;
        std::vector<uint8_t> rows(size_t(level.width) * level.height * level.elementBytes);
        Untile(level, slice, data + (index == 0 ? 0 : surface.mipOffset[0] + LevelOffset(surface, index)), rows.data(),
            size_t(level.width) * level.elementBytes);
        Picture out(size_t(level.width) * level.height);
        for (size_t i = 0; i < out.size(); i++)
            out[i] = Mean(&rows[i * level.elementBytes], surface.format);
        return out;
    }

    // Mean difference between a level and the one above it, halved. `spread`: how much the level itself varies.
    float Difference(
        const Picture& large, uint32_t largeWidth, const Picture& small, uint32_t width, uint32_t height, float& spread)
    {
        float sum = 0, mean = 0;
        for (float value : small)
            mean += value / float(small.size());
        spread = 0;
        for (uint32_t y = 0; y < height; y++)
            for (uint32_t x = 0; x < width; x++)
            {
                const float* at = &large[size_t(y) * 2 * largeWidth + x * 2];
                const float value = small[size_t(y) * width + x];
                sum += std::abs((at[0] + at[1] + at[largeWidth] + at[largeWidth + 1]) / 4 - value);
                spread += std::abs(value - mean);
            }
        spread /= float(small.size());
        return sum / float(small.size());
    }
}

int main(int argc, char** argv)
{
    if (argc < 2)
        return 2;
    const size_t every = argc > 2 ? std::max(atoi(argv[2]), 1) : 20;
    size_t images = 0, wrongSize = 0, unknown = 0, unread = 0;
    struct Tally
    {
        size_t levels = 0, flat = 0, coherent = 0, wrongCoherent = 0, wrongLevels = 0;
    };
    std::map<std::pair<uint32_t, uint32_t>, Tally> tallies; // by format and tile mode of the level
    size_t untiledBytes = 0;
    double untileSeconds = 0;
    std::ifstream list(argv[1]);
    for (std::string path; std::getline(list, path);)
    {
        std::ifstream file(path, std::ios::binary | std::ios::ate);
        const uint64_t length = uint64_t(file.tellg());
        auto archive = art::alchemy::IgaArchive::Open(
            [&file](uint64_t offset, size_t size, uint8_t* out) {
                file.clear();
                file.seekg(std::streamoff(offset));
                return bool(file.read(reinterpret_cast<char*>(out), std::streamsize(size)));
            },
            length);
        if (!archive)
            continue;
        for (size_t entry = 0; entry < archive->Count(); entry++)
        {
            const std::string& name = archive->Name(entry);
            if (name.size() < 4 || name.compare(name.size() - 4, 4, ".igz") != 0)
                continue;
            const bool picture = name.find("textures/") != std::string::npos;
            const bool whole = picture && images % every == 0;
            auto igz = art::alchemy::IgzFile::Parse(archive->Read(entry, whole ? 0 : 0x10000));
            if (!igz)
            {
                unread += picture;
                continue;
            }
            const std::vector<uint32_t> handles = igz->RecordWords("TMHN");
            for (const auto& image : igz->Pictures())
            {
                images++;
                const uint32_t handle = igz->Word(image.object, 19), counts = igz->Word(image.object, 14);
                const uint32_t stored = handle * 2 < handles.size() ? handles[handle * 2] & 0xFFFFFF : 0;
                const uint32_t faces = igz->Word(image.object, 15) >> 16;
                Surface surface{};
                surface.dim = faces == 6 ? DimCube : Dim2D;
                surface.width = image.width;
                surface.height = image.height;
                surface.depth = faces;
                surface.mipLevels = counts & 0xFFFF;
                surface.format = FormatOfName(image.format);
                surface.use = UseTexture;
                if (surface.format == 0)
                {
                    unknown++;
                    continue;
                }
                // The engine keeps micro tiles when they are smaller.
                Surface micro = surface;
                micro.tileMode = Tile1DThin;
                Calculate(surface);
                Calculate(micro);
                if (micro.imageSize < surface.imageSize)
                    surface = micro;
                if (surface.imageSize + surface.mipmapSize != stored)
                {
                    if (wrongSize++ < 20)
                        printf("size: %ux%u format %X, %u levels, %u faces: stored %u, computed %u\n", image.width,
                            image.height, surface.format, surface.mipLevels, faces, stored,
                            surface.imageSize + surface.mipmapSize);
                    continue;
                }
                const std::vector<uint8_t> data = whole ? igz->Pixels(image) : std::vector<uint8_t>();
                if (data.size() != stored)
                    continue;
                {
                    const Level level = LevelLayout(surface, 0);
                    std::vector<uint8_t> rows(size_t(level.width) * level.height * level.elementBytes);
                    const auto start = std::chrono::steady_clock::now();
                    Untile(level, 0, data.data(), rows.data(), size_t(level.width) * level.elementBytes);
                    untileSeconds += std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
                    untiledBytes += rows.size();
                }
                for (uint32_t slice = 0; slice < faces; slice++)
                    for (uint32_t index = 0; index < surface.mipLevels; index++)
                    {
                        // Each level against the next smaller one (the smallest: against the one above).
                        const uint32_t large = index + 1 < surface.mipLevels ? index : index - 1;
                        if (surface.mipLevels < 2)
                            break;
                        const Level a = LevelLayout(surface, large), b = LevelLayout(surface, large + 1);
                        const Level self = LevelLayout(surface, index);
                        if (b.width < 2 || b.height < 2 || a.width != b.width * 2 || a.height != b.height * 2)
                            continue;
                        float spread, wrongSpread;
                        const Picture small = Means(surface, large + 1, slice, data.data(), 0);
                        const float right = Difference(
                            Means(surface, large, slice, data.data(), 0), a.width, small, b.width, b.height, spread);
                        Tally& tally = tallies[{ surface.format, self.tileMode }];
                        tally.levels++;
                        if (spread < 6)
                        {
                            tally.flat++;
                            continue;
                        }
                        tally.coherent += right < spread * 0.5f;
                        if (self.tileMode >= Tile2DThin1)
                        {
                            tally.wrongLevels++;
                            const float wrong =
                                Difference(Means(surface, large, slice, data.data(), 1 + uint32_t(images / every) % 7),
                                    a.width, small, b.width, b.height, wrongSpread);
                            tally.wrongCoherent += wrong < spread * 0.5f;
                        }
                    }
            }
        }
    }
    printf("%zu textures: %zu with another size, %zu of an unknown format, %zu files unread\n", images, wrongSize,
        unknown, unread);
    for (const auto& [key, tally] : tallies)
        printf("format %X, tile mode %u: %zu levels, %zu flat, %zu of the %zu others like their neighbour (%zu of %zu "
               "with "
               "a wrong swizzle)\n",
            key.first, key.second, tally.levels, tally.flat, tally.coherent, tally.levels - tally.flat,
            tally.wrongCoherent, tally.wrongLevels);
    printf("untiled %.1f MB at %.2f GB/s\n", double(untiledBytes) / 1e6,
        double(untiledBytes) / 1e9 / std::max(untileSeconds, 1e-9));
    return wrongSize == 0 ? 0 : 1;
}
