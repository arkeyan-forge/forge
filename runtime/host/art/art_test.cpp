// ArkeyanArtTest: the disc picture readers (docs/runtime/host/game_art.md). Without arguments it needs no game data: every
// format is checked on synthetic fixtures built here. With SSA_ISO, GIANTS_ISO and/or SWAPFORCE_ISO set (read only) it
// also reads each game's pictures into its own folder of a scratch data folder (ARKEYAN_DATA, set it to a scratch
// folder) and checks what it got.
//   ./ArkeyanArtTest [--keep]            --keep: leave the scratch pictures to look at
#include "host/art/alchemy_archive.h"
#include "host/art/disc_languages.h"
#include "host/art/game_art.h"
#include "host/art/game_text.h"
#include "host/art/ico.h"
#include "host/art/lux_images.h"
#include "host/art/pkz.h"
#include "host/art/xenos_texture.h"
#include "host/collection/catalogue.h"
#include "host/collection/datadir.h"
#include "host/collection/icons.h"
#include "host/collection/upgrades.h"
#include "host/log.h"
#include "host/settings.h"
#include "vfs.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <vector>
#include "host/env.h"

namespace
{
    int g_checks = 0, g_failures = 0;

    // For getenv too: on Windows SDL_setenv_unsafe writes only the Win32 environment, which getenv does not read.
    void SetVariable(const char* name, const std::string& value)
    {
#ifdef _WIN32
        _putenv_s(name, value.c_str());
#else
        setenv(name, value.c_str(), 1); // NOLINT(concurrency-mt-unsafe)
#endif
    }

#define CHECK(condition)                                                                                               \
    do                                                                                                                 \
    {                                                                                                                  \
        g_checks++;                                                                                                    \
        if (!(condition))                                                                                              \
        {                                                                                                              \
            g_failures++;                                                                                              \
            fprintf(stderr, "FAILED %s:%d: %s\n", __FILE__, __LINE__, #condition);                                     \
        }                                                                                                              \
    } while (0)

    void PutBe32(std::vector<uint8_t>& out, size_t at, uint32_t value)
    {
        if (out.size() < at + 4)
            out.resize(at + 4);
        out[at] = uint8_t(value >> 24), out[at + 1] = uint8_t(value >> 16), out[at + 2] = uint8_t(value >> 8),
        out[at + 3] = uint8_t(value);
    }

    void PutLe32(std::vector<uint8_t>& out, size_t at, uint32_t value)
    {
        if (out.size() < at + 4)
            out.resize(at + 4);
        out[at] = uint8_t(value), out[at + 1] = uint8_t(value >> 8), out[at + 2] = uint8_t(value >> 16),
        out[at + 3] = uint8_t(value >> 24);
    }

    uint16_t To565(uint32_t r, uint32_t g, uint32_t b) { return uint16_t((r >> 3) << 11 | (g >> 2) << 5 | (b >> 3)); }

    // A BC3 block of one colour and one alpha (indices 0), as the console stores it: 16-bit words big-endian.
    void Dxt5Block(uint8_t* at, uint16_t color, uint8_t alpha)
    {
        uint8_t block[16] = { alpha, alpha, 0, 0, 0, 0, 0, 0, uint8_t(color), uint8_t(color >> 8), uint8_t(color),
            uint8_t(color >> 8), 0, 0, 0, 0 };
        for (int i = 0; i < 16; i += 2)
            at[i] = block[i + 1], at[i + 1] = block[i];
    }

    uint32_t Expand565(uint16_t c)
    {
        uint32_t r = (c >> 11) & 31, g = (c >> 5) & 63, b = c & 31;
        return ((r << 3) | (r >> 2)) | ((g << 2) | (g >> 4)) << 8 | ((b << 3) | (b >> 2)) << 16;
    }

    // --- Textures --------------------------------------------------------------------------------------------------

    void TestTiling()
    {
        // Within one 32x32-block tile, every block has its own place; from 4 bytes per block on, inside the tile (smaller
        // elements interleave with the next tiles).
        for (uint32_t log2 : { 0u, 2u, 3u, 4u })
        {
            std::set<uint32_t> seen;
            bool inside = true;
            for (uint32_t y = 0; y < 32; y++)
                for (uint32_t x = 0; x < 32; x++)
                {
                    uint32_t offset = art::TiledOffset(x, y, 32, log2);
                    seen.insert(offset >> log2);
                    inside = inside && (log2 < 2 || offset < (32u * 32u << log2));
                }
            CHECK(seen.size() == 32 * 32 && inside);
        }
        // The second tile of a row follows the first.
        CHECK(art::TiledOffset(32, 0, 64, 4) >= 32 * 32 * 16);
    }

    void TestDxt()
    {
        // DXT5 block: alpha 255/0 with index 0 then 1, colours pure red / pure blue with index 0 then 1.
        const uint8_t Block[16] = { 0xFF, 0x00, 0x08, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xF8, 0x1F, 0x00, 0x04, 0x00,
            0x00, 0x00 };
        uint32_t texels[16];
        art::DecodeBlock(Block, art::TextureFormat::Dxt5, texels);
        CHECK(texels[0] == 0xFF0000FF); // red, opaque
        CHECK(texels[1] == 0x00FF0000); // blue, transparent
        CHECK(texels[2] == 0xFF0000FF);
        // DXT1 with c0 <= c1: index 3 is transparent black.
        const uint8_t Dxt1[8] = { 0x00, 0x00, 0xFF, 0xFF, 0x03, 0x00, 0x00, 0x00 };
        art::DecodeBlock(Dxt1, art::TextureFormat::Dxt1, texels);
        CHECK(texels[0] == 0 && texels[1] == 0xFF000000 && texels[2] == 0xFF000000);
        // DXT3: 4-bit alpha, 0xF -> 255, 0x8 -> 136.
        uint8_t dxt3[16] = { 0x8F, 0, 0, 0, 0, 0, 0, 0, 0x00, 0xF8, 0x00, 0xF8, 0, 0, 0, 0 };
        art::DecodeBlock(dxt3, art::TextureFormat::Dxt3, texels);
        CHECK(texels[0] == 0xFF0000FF && texels[1] == 0x880000FF);

        // A tiled DXT5 texture of 24x20 texels (6x5 blocks, so a partial block row is cut): each block its own colour.
        art::Texture texture{ art::TextureFormat::Dxt5, art::TextureEndian::In16, 24, 18, true, 0 };
        std::vector<uint8_t> data(32 * 32 * 16, 0);
        auto colorOf = [](uint32_t bx, uint32_t by) { return To565(bx * 40, by * 50, 200); };
        for (uint32_t by = 0; by < 5; by++)
            for (uint32_t bx = 0; bx < 6; bx++)
                Dxt5Block(&data[art::TiledOffset(bx, by, 32, 4)], colorOf(bx, by), uint8_t(10 * (bx + 6 * by)));
        art::Image image;
        CHECK(art::DecodeTexture(data.data(), data.size(), texture, image));
        bool right = image.width == 24 && image.height == 18 && image.rgba.size() == 24 * 18;
        for (uint32_t y = 0; y < 18 && right; y++)
            for (uint32_t x = 0; x < 24; x++)
                right = right && image.rgba[y * 24 + x] ==
                                     (Expand565(colorOf(x / 4, y / 4)) | uint32_t(10 * (x / 4 + 6 * (y / 4))) << 24);
        CHECK(right);
        // Too little data: refused, nothing half-decoded.
        CHECK(!art::DecodeTexture(data.data(), 100, texture, image) && image.rgba.empty());

        // Linear DXT1, 8x4 (2 blocks): rows are 256 bytes apart, words swapped.
        art::Texture linear{ art::TextureFormat::Dxt1, art::TextureEndian::In16, 8, 4, false, 0 };
        std::vector<uint8_t> rows(256, 0);
        uint16_t green = To565(0, 255, 0), blue = To565(0, 0, 255);
        for (int i = 0; i < 2; i++)
        {
            uint16_t c = i == 0 ? green : blue;
            uint8_t block[8] = { uint8_t(c), uint8_t(c >> 8), 0, 0, 0, 0, 0, 0 };
            for (int b = 0; b < 8; b += 2)
                rows[i * 8 + b] = block[b + 1], rows[i * 8 + b + 1] = block[b];
        }
        CHECK(art::DecodeTexture(rows.data(), rows.size(), linear, image));
        CHECK(image.rgba[0] == 0xFF00FF00 && image.rgba[7] == 0xFFFF0000 && image.rgba[3 * 8 + 4] == 0xFFFF0000);
    }

    void TestArgbAndL8()
    {
        // A8R8G8B8, tiled, 8-in-32: each texel 0xAARRGGBB stored big-endian (A, R, G, B in memory).
        art::Texture texture{ art::TextureFormat::Argb8, art::TextureEndian::In32, 5, 3, true, 0 };
        std::vector<uint8_t> data(32 * 32 * 4, 0);
        auto argb = [](uint32_t x, uint32_t y) { return 0x80000000u | (x * 40) << 16 | (y * 70) << 8 | 0x33; };
        for (uint32_t y = 0; y < 3; y++)
            for (uint32_t x = 0; x < 5; x++)
            {
                uint32_t at = art::TiledOffset(x, y, 32, 2), v = argb(x, y);
                data[at] = uint8_t(v >> 24), data[at + 1] = uint8_t(v >> 16), data[at + 2] = uint8_t(v >> 8),
                data[at + 3] = uint8_t(v);
            }
        art::Image image;
        CHECK(art::DecodeTexture(data.data(), data.size(), texture, image));
        bool right = image.rgba.size() == 15;
        for (uint32_t y = 0; y < 3 && right; y++)
            for (uint32_t x = 0; x < 5; x++)
            {
                uint32_t v = argb(x, y),
                         rgba = (v >> 16 & 0xFF) | (v >> 8 & 0xFF) << 8 | (v & 0xFF) << 16 | (v >> 24) << 24;
                right = right && image.rgba[y * 5 + x] == rgba;
            }
        CHECK(right);

        art::Texture grey{ art::TextureFormat::L8, art::TextureEndian::None, 4, 2, false, 0 };
        std::vector<uint8_t> bytes(256 * 2, 0);
        bytes[1] = 0x40, bytes[256 + 3] = 0xFF;
        CHECK(art::DecodeTexture(bytes.data(), bytes.size(), grey, image));
        CHECK(image.rgba[1] == 0xFF404040 && image.rgba[4 + 3] == 0xFFFFFFFF && image.rgba[0] == 0xFF000000);

        art::Image flip{ 1, 3, { 1, 2, 3 } };
        art::FlipVertically(flip);
        CHECK((flip.rgba == std::vector<uint32_t>{ 3, 2, 1 }));
    }

    // --- Alchemy ---------------------------------------------------------------------------------------------------

    const char LzmaText[] = "Skylanders Giants: Tree Rex, Jet-Vac, Pop Fizz. ";
    // LzmaText x4, raw LZMA (lc=3 lp=0 pb=2, dictionary 0x8000), from Python's lzma module.
    const uint8_t LzmaStream[] = { 0x00, 0x29, 0x9A, 0xCB, 0x26, 0xDD, 0xDB, 0x00, 0x35, 0xD5, 0x0C, 0xDC, 0x43, 0x55,
        0xC8, 0x3C, 0x25, 0x6A, 0xF8, 0x23, 0x3A, 0x33, 0xE4, 0x3C, 0x10, 0x18, 0xBA, 0x22, 0x80, 0xB4, 0x29, 0x28,
        0xA0, 0x3E, 0x58, 0xDA, 0xE9, 0x3D, 0x98, 0x2E, 0xE1, 0x4D, 0xBC, 0x08, 0x75, 0x54, 0xC2, 0x93, 0x41, 0x43,
        0x58, 0x7A, 0x48, 0x43, 0xC1, 0xFF, 0xFF, 0xFB, 0x3F, 0x20, 0x00 };

    std::string Repeated() { return std::string(LzmaText) + LzmaText + LzmaText + LzmaText; }

    // An IGZ file with one igImage2: an 8x8 DXT5 picture, top half red and bottom half blue as stored (so the right way
    // up it is blue on top), named "levels/test/portraits/eruptor.png", format hash `format`; tiled, or `linear` (rows 32
    // blocks apart). v6: Giants' layout [V]; v7: Swap Force's [V] (sections at 0x14, tags stored byte-swapped, TMHN
    // handles with a kind, the name a string index, a dependency); v8: Trap Team's [V], the same with every name in the
    // types and strings padded to 2 bytes; v9: SuperChargers' [V], v8's layout.
    std::vector<uint8_t> MakeIgz(uint32_t format, uint32_t version = 6, bool linear = false, bool little = false)
    {
        const bool tagged = version >= 7, v7 = version >= 7,
                   swapped = v7; // v8 and v9 as v7, names padded to 2 bytes
        std::vector<uint8_t> igz(0x800, 0);
        memcpy(igz.data(), little ? "\x01ZGI" : "IGZ\x01", 4);
        auto Put32 = [little](std::vector<uint8_t>& bytes, size_t at, uint32_t value) {
            little ? PutLe32(bytes, at, value) : PutBe32(bytes, at, value);
        };
        Put32(igz, 4, version);
        // Section 0 (fixups) at 0x800, section 1 (the pool) after it.
        std::vector<uint8_t> fixups(tagged ? 0 : 0x20, 0);
        if (!tagged)
            Put32(fixups, 0x0C, 0x20); // the section's own header length
        auto record = [&](uint32_t type, const char* tag, uint32_t count, const std::vector<uint8_t>& payload) {
            std::vector<uint8_t> head(tagged ? 16 : 24, 0);
            if (tagged)
            {
                for (int i = 0; i < 4; i++)
                    head[i] = uint8_t(tag[swapped && !little ? 3 - i : i]); // v7 and v8 store the tag byte-swapped
                Put32(head, 4, count), Put32(head, 8, uint32_t(16 + payload.size())), Put32(head, 12, 16);
            }
            else
                Put32(head, 0, type), Put32(head, 12, count), Put32(head, 16, uint32_t(24 + payload.size())),
                    Put32(head, 20, 24);
            fixups.insert(fixups.end(), head.begin(), head.end());
            fixups.insert(fixups.end(), payload.begin(), payload.end());
        };
        std::string types =
            version >= 8 ? std::string("igObject\0\0igImage2\0\0", 20) : std::string("igObject\0igImage2\0", 18);
        std::vector<uint8_t> typeBytes(types.begin(), types.end());
        typeBytes.resize(20, 0);
        record(0, "TMET", 2, typeBytes);
        std::vector<uint8_t> ids;
        Put32(ids, 0, format), Put32(ids, 4, 0);
        record(2, "EXID", 1, ids);
        // One object at pool 0 + 0x10: 3 * 4 + 4 (v6-v8 store the distance minus 4), v9 4 * 4.
        const bool v9 = version == 9;
        record(5, "RVTB", 1, { uint8_t(v9 ? 0x04 : 0x03), 0x00, 0x00, 0x00 });
        const char* name = "levels/test/portraits/eruptor.png";
        const uint32_t pixels =
            linear ? 2 * 32 * 16 : 0x200; // two rows of 32 blocks, or a tiled 32x32-block tile's first part
        std::vector<uint8_t> handles;
        Put32(handles, 0, pixels | (swapped || version == 5 ? 0x50u << 24 : 0)),
            Put32(handles, 4, 0x100); // at pool 0 + 0x100; v5, v7: kind 0x50
        record(0xA, swapped ? "TMHN" : "RHND", 1, handles);
        if (v7)
        {
            std::string strings = std::string(name) + '\0';
            record(0, "TSTR", 1, std::vector<uint8_t>(strings.begin(), strings.end()));
            // { name, path }; v9's name has an odd length: its dependencies' strings are not padded (SuperChargers).
            std::string dependencies = std::string(v9 ? "Shader" : "JuiceStandard_Test_10") + '\0' +
                                       "textures:/JuiceStandard_Test_10.igz" + '\0';
            record(0, "TDEP", 1, std::vector<uint8_t>(dependencies.begin(), dependencies.end()));
        }

        std::vector<uint8_t> pool(0x100 + pixels, 0);
        Put32(pool, 0x10, 1); // class igImage2
        Put32(pool, 0x10 + 0x08, v7 ? 0 : 0x80); // the name: v7 string 0, else at pool 0 + 0x80
        // v9: igImage2's size, format and handle 4 bytes later; the Wii's v5: 0x24 bytes earlier
        const int later = v9 ? 4 : version == 5 && !little ? -0x24 : 0;
        Put32(pool, 0x10 + 0x30 + later, 8 << 16 | 8); // 8 x 8
        Put32(pool, 0x10 + 0x3C + later, 0x80000000); // external id 0
        Put32(pool, 0x10 + 0x48 + later, 0); // handle 0
        if (!v7)
            memcpy(&pool[0x80], name, strlen(name));
        for (uint32_t by = 0; by < 2; by++)
            for (uint32_t bx = 0; bx < 2; bx++)
                Dxt5Block(&pool[0x100 + (linear ? (by * 32 + bx) * 16 : art::TiledOffset(bx, by, 32, 4))],
                    by == 0 ? To565(255, 0, 0) : To565(0, 0, 255), 255);

        if (little) // a phone game's: 8 x 4 plain pixels, the top row as stored green, the others blue
        {
            Put32(pool, 0x10 + 0x30 + later, 4 << 16 | 8);
            for (uint32_t i = 0; i < 32; i++)
                Put32(pool, 0x100 + 4 * i, i < 8 ? 0xFF00FF00 : 0xFFFF0000);
        }

        // Sections: tagged { id, offset, size, alignment } at 0x10, v7 { ?, offset, size, alignment } at 0x14; v6 { offset,
        // size, alignment, id } at 0x10.
        const size_t table = swapped ? 0x14 : 0x10, word = tagged ? 4 : 0;
        fixups.resize(std::max<size_t>(fixups.size(), 0x1C), 0);
        Put32(igz, table + word, 0x800), Put32(igz, table + 4 + word, uint32_t(fixups.size()));
        Put32(igz, table + 0x10 + word, uint32_t(0x800 + fixups.size())),
            Put32(igz, table + 0x14 + word, uint32_t(pool.size()));
        igz.insert(igz.end(), fixups.begin(), fixups.end());
        igz.insert(igz.end(), pool.begin(), pool.end());
        return igz;
    }

    // An IGA archive: entry 0 stored ("plain.txt"), entry 1 one LZMA chunk ("packed.txt"), entry 2 a stored IGZ. v8:
    // Giants' layout [V]; v10: Swap Force's [V] (big-endian, 16-byte entries { ?, offset, size, mode }, chunks
    // 0x800-aligned); v11: Trap Team's [V] (name table at 0x28, 64-bit; 16-byte entries { offset, ?, size, mode }); v11
    // big-endian: SuperChargers' [V] (the name table's position high word first; v10's entries and chunks); v10
    // little-endian: Battlegrounds' [V] (v11's layout, chunks 0x20-aligned); v4: the Wii's and the 3DS games' [V].
    std::vector<uint8_t> MakeIga(const std::vector<uint8_t>& igz, uint32_t version = 8, bool bigEndian = false)
    {
        const bool big = bigEndian;
        const bool entriesAsV10 = version >= 10 && big;
        const uint32_t count = 3,
                       header = version == 4   ? 0x30
                                : version == 8 ? 0x34
                                               : 0x38,
                       entrySize = version <= 8 ? 12 : 16;
        const size_t align = big || version == 4 ? 0x800 : version == 10 ? 0x20 : 0x100;
        auto Put32 = [big](std::vector<uint8_t>& bytes, size_t at, uint32_t value) {
            big ? PutBe32(bytes, at, value) : PutLe32(bytes, at, value);
        };
        std::vector<uint8_t> archive(0x400, 0);
        memcpy(archive.data(),
            big ? "\x1a"
                  "AGI"
                : "IGA\x1a",
            4);
        Put32(archive, 4, version);
        Put32(archive, 0x0C, count);
        // Names: offsets, then the strings, at 0x100.
        std::vector<std::string> names = { "C:/tfb/plain.txt", "C:/tfb/packed.txt",
            "C:/tfb/levels/ui_levelfullscreen/MainMenu.png/0x1.png.igb.tex.igz" };
        std::vector<uint8_t> table(4 * count);
        for (uint32_t i = 0; i < count; i++)
        {
            Put32(table, 4 * i, uint32_t(table.size()));
            table.insert(table.end(), names[i].begin(), names[i].end());
            table.push_back(0);
        }
        if (version == 4)
            Put32(archive, 0x18, 0x100), Put32(archive, 0x1C, uint32_t(table.size()));
        else if (version == 8)
            Put32(archive, 0x1C, 0x100), Put32(archive, 0x20, uint32_t(table.size()));
        else if (version == 10 && big)
            Put32(archive, 0x2C, 0x100), Put32(archive, 0x30, uint32_t(table.size()));
        else if (big)
            Put32(archive, 0x28, 0), Put32(archive, 0x2C, 0x100), Put32(archive, 0x30, uint32_t(table.size()));
        else
            Put32(archive, 0x28, 0x100), Put32(archive, 0x2C, 0), Put32(archive, 0x30, uint32_t(table.size()));
        memcpy(&archive[0x100], table.data(), table.size());

        std::string plain = "Stored as is";
        size_t at = 0x400;
        auto entry = [&](uint32_t i, uint32_t offset, uint32_t size, uint32_t flags) {
            // The word that is no offset, size or mode is filled with a value that would break a reader taking it for one.
            size_t slot = header + 4 * count + entrySize * i;
            if (version >= 10 && !entriesAsV10)
                Put32(archive, slot, offset), Put32(archive, slot + 4, 0xFFFFFF00), Put32(archive, slot + 8, size),
                    Put32(archive, slot + 12, flags);
            else
            {
                slot += entrySize - 12;
                Put32(archive, slot, offset), Put32(archive, slot + 4, size), Put32(archive, slot + 8, flags);
                if (entriesAsV10)
                    Put32(archive, slot - 4, 0xFFFFFF00);
            }
        };
        entry(0, uint32_t(at), uint32_t(plain.size()), 0xFFFFFFFF);
        archive.insert(archive.end(), plain.begin(), plain.end());
        at = (archive.size() + align - 1) & ~(align - 1);
        archive.resize(at, 0);
        entry(1, uint32_t(at), uint32_t(Repeated().size()), version == 4 ? 0x10000000 : 0x20000000);
        // The chunk's size: big-endian in v4 alone.
        archive.push_back(version == 4 ? 0 : uint8_t(sizeof(LzmaStream)));
        archive.push_back(version == 4 ? uint8_t(sizeof(LzmaStream)) : 0);
        for (uint8_t b : { 0x5D, 0x00, 0x80, 0x00, 0x00 })
            archive.push_back(b);
        archive.insert(archive.end(), LzmaStream, LzmaStream + sizeof(LzmaStream));
        at = (archive.size() + align - 1) & ~(align - 1);
        archive.resize(at, 0);
        entry(2, uint32_t(at), uint32_t(igz.size()), 0xFFFFFFFF);
        archive.insert(archive.end(), igz.begin(), igz.end());
        return archive;
    }

    // An entry of two chunks: the second starts at the multiple the archive's header gives (0x10), which is not the same in
    // every v8 archive: 0x100 for Giants, 0x800 for Spyro's Adventure on the Wii U.
    void TestChunkAlignment()
    {
        // 0x8000 times "A", raw LZMA as LzmaStream.
        const uint8_t Chunk[] = { 0x00, 0x20, 0xEF, 0xFB, 0xBF, 0xFE, 0xA3, 0xB1, 0x5E, 0xE5, 0xF8, 0x3F, 0xB2, 0xAA,
            0x26, 0x55, 0xF8, 0x68, 0x70, 0x41, 0x70, 0x15, 0x0F, 0x8D, 0xFD, 0x1E, 0x4C, 0x1B, 0x8A, 0x42, 0xB7, 0x19,
            0xF4, 0x69, 0x18, 0x71, 0xAE, 0x66, 0x23, 0x8A, 0x8A, 0x4D, 0x2F, 0xA3, 0x0D, 0xD9, 0x7F, 0xA6, 0xE3, 0x8C,
            0x23, 0x11, 0x53, 0xE0, 0x59, 0x18, 0xC5, 0x75, 0x8A, 0xE2, 0x77, 0xF7, 0x45, 0x1C, 0xB5, 0x03, 0x7F, 0xFF,
            0xFC, 0x84, 0x10, 0x00 };
        for (const uint32_t align : { 0x100u, 0x800u })
        {
            std::vector<uint8_t> bytes(0x1000 + 2 * align, 0);
            memcpy(bytes.data(), "IGA\x1a", 4);
            PutLe32(bytes, 4, 8), PutLe32(bytes, 0x0C, 1), PutLe32(bytes, 0x10, align);
            PutLe32(bytes, 0x1C, 0x100), PutLe32(bytes, 0x20, 6);
            PutLe32(bytes, 0x38, 0x1000), PutLe32(bytes, 0x3C, 0x10000), PutLe32(bytes, 0x40, 0x20000000);
            PutLe32(bytes, 0x100, 4), bytes[0x104] = 'a';
            for (const size_t at : { size_t(0x1000), size_t(0x1000 + align) })
            {
                bytes[at] = uint8_t(sizeof(Chunk));
                memcpy(&bytes[at + 2], "\x5D\x00\x80\x00\x00", 5);
                memcpy(&bytes[at + 7], Chunk, sizeof(Chunk));
            }
            auto archive = art::alchemy::IgaArchive::Open(
                [&bytes](uint64_t offset, size_t size, uint8_t* to) {
                    if (offset + size > bytes.size())
                        return false;
                    memcpy(to, bytes.data() + offset, size);
                    return true;
                },
                bytes.size());
            CHECK(archive && archive->Count() == 1 && archive->Read(0) == std::vector<uint8_t>(0x10000, 'A'));
        }
    }

    // A real IGA archive given at run time (TRAPTEAM_ARC: any .arc or .bld of Trap Team's disc, IGA v11): it opens as
    // a verified v11, every entry has a name and unpacks to its size, and an IGZ or FSB5 starts what it holds.
    void TestRealIga(const char* path)
    {
        std::vector<uint8_t> bytes;
        if (FILE* f = fopen(path, "rb"))
        {
            fseek(f, 0, SEEK_END);
            bytes.resize(size_t(ftell(f)));
            fseek(f, 0, SEEK_SET);
            bytes.resize(fread(bytes.data(), 1, bytes.size(), f));
            fclose(f);
        }
        auto reader = [&bytes](uint64_t offset, size_t size, uint8_t* to) {
            if (offset + size > bytes.size())
                return false;
            memcpy(to, bytes.data() + offset, size);
            return true;
        };
        auto archive = art::alchemy::IgaArchive::Open(reader, bytes.size());
        CHECK(archive && archive->Version() == 11 && archive->Verified() && archive->Count() > 0);
        if (!archive)
            return;
        size_t good = 0;
        for (size_t i = 0; i < archive->Count(); i++)
        {
            std::vector<uint8_t> data = archive->Read(i);
            bool known =
                data.size() >= 4 && (memcmp(data.data(), "IGZ\x01", 4) == 0 || memcmp(data.data(), "FSB5", 4) == 0);
            good += !archive->Name(i).empty() && data.size() == archive->Size(i) && known;
        }
        CHECK(good == archive->Count());
    }

    void TestWithoutGlow()
    {
        // A white glow around two opaque texels: they stay as they are, cropped to them.
        const art::Image glowing{ 4, 2, { 0x10FFFFFF, 0xFF592803, 0x60FFFFFF, 0xFFFFFFFF, 0, 0x60FFFFFF, 0, 0 } };
        const art::Image cut = art::WithoutGlow(glowing);
        CHECK(cut.width == 3 && cut.height == 1 && (cut.rgba == std::vector<uint32_t>{ 0xFF592803, 0, 0xFFFFFFFF }));
        CHECK(art::WithoutGlow(art::Image{ 1, 1, { 0x60FFFFFF } }).rgba.empty());
    }

    // The 3DS GPU's textures (DecodeCtrTexture): 8x8 tiles, the texels of a tile in Morton order.
    void TestCtrTextures()
    {
        // RGBA8 (bytes A, B, G, R), red the texel's place in its tile: (x, y) is x's bits at the even places, y's at the odd.
        std::vector<uint8_t> rgba(8 * 8 * 4);
        for (uint32_t i = 0; i < 64; i++)
            rgba[4 * i] = 255, rgba[4 * i + 3] = uint8_t(i);
        art::Image image;
        CHECK(art::DecodeCtrTexture(rgba.data(), rgba.size(), 0, 8, 8, image));
        CHECK(image.rgba[1] == 0xFF000001 && image.rgba[8] == 0xFF000002 && image.rgba[5 * 8 + 3] == 0xFF000027);
        // RGB565, two tiles side by side: the second's first texel blue.
        std::vector<uint8_t> rgb565(16 * 8 * 2);
        rgb565[128] = 0x1F;
        CHECK(art::DecodeCtrTexture(rgb565.data(), rgb565.size(), 3, 16, 8, image) && image.rgba[8] == 0xFFFF0000 &&
              image.rgba[0] == 0xFF000000 && image.rgba[7] == 0xFF000000);
        // ETC1A4: each block's 4-bit alphas (down each column) before it, the block a little-endian word. One colour
        // (individual mode, 0x88 0x44 0x22, table 0, every selector +2); the second texel down is opaque, the first clear.
        std::vector<uint8_t> etc(4 * 16);
        for (int block = 0; block < 4; block++)
        {
            etc[size_t(block) * 16] = 0xF0;
            etc[size_t(block) * 16 + 8 + 5] = 0x22, etc[size_t(block) * 16 + 8 + 6] = 0x44,
                                         etc[size_t(block) * 16 + 8 + 7] = 0x88;
        }
        CHECK(art::DecodeCtrTexture(etc.data(), etc.size(), 13, 8, 8, image));
        CHECK(image.rgba[0] == 0x0024468A && image.rgba[8] == 0xFF24468A && image.rgba[4] == 0x0024468A &&
              image.rgba[1] == 0x0024468A);
        // Not whole tiles, too short, or no such format: refused.
        CHECK(!art::DecodeCtrTexture(rgba.data(), rgba.size(), 0, 12, 8, image) && image.rgba.empty());
        CHECK(!art::DecodeCtrTexture(rgba.data(), rgba.size() - 1, 0, 8, 8, image));
        CHECK(!art::DecodeCtrTexture(rgba.data(), rgba.size(), 14, 8, 8, image));
    }

    void TestWithoutBackdrop()
    {
        // White around a dark texel and a near-white one joined to the edge: only the dark one stays, fully opaque.
        const uint32_t white = 0xFFFFFFFF, dark = 0xFF301008;
        const art::Image onWhite{ 4, 3,
            { white, white, white, white, white, dark, 0xFFFAFAFA, white, white, white, white, white } };
        art::Image cut = art::WithoutBackdrop(onWhite);
        CHECK(cut.width == 1 && cut.height == 1 && cut.rgba == std::vector<uint32_t>{ dark });
        // On black, a faint grey texel is the logo's rim: as opaque as it differs from the backdrop.
        const uint32_t black = 0xFF000000;
        cut = art::WithoutBackdrop(
            art::Image{ 3, 3, { black, black, black, black, 0xFF202020, black, black, black, black } });
        CHECK(cut.width == 1 && cut.rgba == std::vector<uint32_t>{ 0x40202020 });
        CHECK(art::WithoutBackdrop(art::Image{ 2, 1, { white, white } }).rgba.empty());
    }

    // A 3DS game's title icon, the SMDH's large icon named by its manifest ("exefs/icon": host/art/ctr_disc.h).
    void TestCtrTitleIcon()
    {
        std::vector<uint8_t> smdh(0x36C0, 0);
        memcpy(smdh.data(), "SMDH", 4);
        for (size_t i = 0; i < 48 * 48; i++)
            smdh[0x24C0 + 2 * i] = 0x1F; // blue
        const art::Disc disc{ [&smdh](const std::string& path) -> uint64_t {
                                 return path == "exefs/icon" ? smdh.size() : 0;
                             },
            [&smdh](const std::string& path, uint64_t offset, size_t size, uint8_t* out) {
                if (path != "exefs/icon" || offset + size > smdh.size())
                    return false;
                memcpy(out, smdh.data() + offset, size);
                return true;
            },
            {} };
        const art::Extraction got = art::Extract("ssa_3ds", disc, {}, art::Pictures);
        CHECK(got.titleIcon && !got.logo);
        SDL_Surface* icon = SDL_LoadPNG(art::CachedPath("ssa_3ds", art::Role::TitleIcon).c_str());
        CHECK(icon != nullptr && icon->w == 48 && icon->h == 48);
        SDL_DestroySurface(icon);
    }

    void TestAlchemy()
    {
        TestChunkAlignment();
        std::string text = Repeated();
        std::vector<uint8_t> out(text.size());
        CHECK(art::alchemy::LzmaDecodeRaw(LzmaStream, sizeof(LzmaStream), out.data(), out.size()) == out.size());
        CHECK(std::string(out.begin(), out.end()) == text);

        std::vector<uint8_t> igz = MakeIgz(0xB9BCDC57), bytes = MakeIga(igz);
        auto reader = [&bytes](uint64_t offset, size_t size, uint8_t* to) {
            if (offset + size > bytes.size())
                return false;
            memcpy(to, bytes.data() + offset, size);
            return true;
        };
        auto archive = art::alchemy::IgaArchive::Open(reader, bytes.size());
        CHECK(archive && archive->Count() == 3);
        if (!archive)
            return;
        CHECK(archive->Name(1) == "C:/tfb/packed.txt");
        std::vector<uint8_t> plain = archive->Read(0), packed = archive->Read(1), first = archive->Read(1, 10);
        CHECK(std::string(plain.begin(), plain.end()) == "Stored as is");
        CHECK(std::string(packed.begin(), packed.end()) == text);
        CHECK(first.size() == 10 && std::string(first.begin(), first.end()) == text.substr(0, 10));
        CHECK(archive->Find("ui_levelfullscreen/mainmenu.png") == size_t(2) && !archive->Find("nothing"));
        // Either separator finds the entry: a '\\' lookup (game_art.cpp's "textures\\<name>") finds SuperChargers' '/' names.
        CHECK(archive->Find("UI_LEVELFULLSCREEN\\MainMenu.png") == size_t(2) &&
              archive->Find("tfb\\levels") == size_t(2));
        CHECK(!art::alchemy::IgaArchive::Open(reader, 0x20));

        auto file = art::alchemy::IgzFile::Parse(archive->Read(2));
        CHECK(file.has_value());
        if (!file)
            return;
        std::vector<art::alchemy::IgzFile::Picture> pictures = file->Pictures();
        CHECK(pictures.size() == 1);
        if (pictures.size() != 1)
            return;
        CHECK(pictures[0].name == "levels/test/portraits/eruptor.png" && pictures[0].width == 8 &&
              pictures[0].height == 8);
        CHECK(pictures[0].format == 0xB9BCDC57);
        art::Image image;
        CHECK(art::alchemy::DecodePicture(*file, pictures[0], image));
        // Stored red on top: the right way up, blue is on top.
        CHECK(image.rgba.size() == 64 && image.rgba[0] == 0xFFFF0000 && image.rgba[63] == 0xFF0000FF);

        // An unknown format hash is refused.
        auto unknown = art::alchemy::IgzFile::Parse(MakeIgz(0x12345678));
        CHECK(unknown && unknown->Pictures().size() == 1 &&
              !art::alchemy::DecodePicture(*unknown, unknown->Pictures()[0], image));
        CHECK(!art::alchemy::IgzFile::Parse(std::vector<uint8_t>(0x900, 0)));
        CHECK(archive->Version() == 8 && archive->Verified() && file->Version() == 6 && file->Verified());

        // Every version of the reader's tables reads its own fixture: IGA v8 [V], v10 [V] and v11 [V] in both byte orders;
        // IGZ v6 [V], v7 [V], v8 [V], v9 [V], v5 [V].
        // The [?] versions only check that the reader follows its table: the table itself is from public descriptions.
        const auto versions = art::alchemy::IgaVersions();
        CHECK(versions.size() == 6 && versions[5].version == 4 && versions[5].verified && versions[0].version == 8 &&
              versions[0].verified && versions[1].version == 10 && versions[1].verified && versions[1].bigEndian &&
              versions[2].version == 10 && versions[2].verified && !versions[2].bigEndian &&
              versions[3].version == 11 && versions[3].verified && !versions[3].bigEndian &&
              versions[4].version == 11 && versions[4].verified && versions[4].bigEndian);
        for (const art::alchemy::FormatVersion& igaVersion : versions)
            for (const art::alchemy::FormatVersion& igzVersion : art::alchemy::IgzVersions())
            {
                std::vector<uint8_t> other =
                    MakeIga(MakeIgz(0xB9BCDC57, igzVersion.version), igaVersion.version, igaVersion.bigEndian);
                auto read = [&other](uint64_t offset, size_t size, uint8_t* to) {
                    if (offset + size > other.size())
                        return false;
                    memcpy(to, other.data() + offset, size);
                    return true;
                };
                auto a = art::alchemy::IgaArchive::Open(read, other.size());
                CHECK(a && a->Version() == igaVersion.version && a->Verified() == igaVersion.verified);
                if (!a)
                    continue;
                std::vector<uint8_t> unpacked = a->Read(1);
                CHECK(a->Name(2).ends_with(".igz") && std::string(unpacked.begin(), unpacked.end()) == text);
                // The table's row of an entry, as another tool patches it.
                const uint32_t second = igaVersion.version <= 8 ? 0 : igaVersion.bigEndian ? 1 : 0;
                CHECK(memcmp(&other[size_t(a->EntryAt(2)) + 4 * second], &other[size_t(a->EntryAt(0)) + 4 * second],
                          4) != 0 &&
                      a->StoredAt(2).has_value());
                auto z = art::alchemy::IgzFile::Parse(a->Read(2));
                CHECK(z && z->Version() == igzVersion.version && z->Verified() == igzVersion.verified);
                art::Image decoded;
                CHECK(z && z->Pictures().size() == 1 && art::alchemy::DecodePicture(*z, z->Pictures()[0], decoded) &&
                      decoded.rgba[0] == 0xFFFF0000);
            }
        CHECK(art::alchemy::IgzVersions().size() == 6); // v5 twice, by its byte order
        std::vector<uint8_t> v12 = MakeIgz(0xB9BCDC57, 12);
        CHECK(!art::alchemy::IgzFile::Parse(v12)); // a version the table lacks is refused, not guessed

        // Swap Force's 32-bit pictures (250C4EF0: the title's logo): A8R8G8B8, tiled, 8-in-32.
        art::Texture argb;
        CHECK(art::alchemy::TextureFormatOf(0x250C4EF0, argb) && argb.format == art::TextureFormat::Argb8 &&
              argb.tiled && argb.endian == art::TextureEndian::In32);

        // IGZ v7 [V]: the picture's name from the strings, the material's dependency, and Swap Force's linear DXT5
        // (049D7FAA), its rows 32 blocks apart.
        auto v7 = art::alchemy::IgzFile::Parse(MakeIgz(0x049D7FAA, 7, true));
        CHECK(v7 && v7->Verified() && v7->Pictures().size() == 1);
        if (v7 && v7->Pictures().size() == 1)
        {
            art::Image decoded;
            CHECK(v7->Pictures()[0].name == "levels/test/portraits/eruptor.png" &&
                  v7->Pictures()[0].format == 0x049D7FAA);
            CHECK(art::alchemy::DecodePicture(*v7, v7->Pictures()[0], decoded) && decoded.rgba[0] == 0xFFFF0000 &&
                  decoded.rgba[63] == 0xFF0000FF);
            CHECK(v7->Dependencies() == std::vector<std::string>{ "textures:/JuiceStandard_Test_10.igz" });
        }
        {
            // Spyro's Adventure on the Wii U: a v7 picture named by a pointer, as v6's (pool 0 + 0x80).
            std::vector<uint8_t> named = MakeIgz(0x049D7FAA, 7, true);
            const size_t pool = named.size() - (0x100 + 2 * 32 * 16);
            PutBe32(named, pool + 0x10 + 0x08, 0x80);
            memcpy(&named[pool + 0x80], "ui/title.png", 12);
            auto pointed = art::alchemy::IgzFile::Parse(named);
            CHECK(pointed && pointed->Pictures().size() == 1 && pointed->Pictures()[0].name == "ui/title.png");
        }
        {
            // Battlegrounds' IGZ v7 [V]: little-endian, plain R8G8B8A8, its width in the low half.
            auto phone = art::alchemy::IgzFile::Parse(MakeIgz(0x47257313, 7, false, true));
            CHECK(phone && phone->Pictures().size() == 1);
            art::Image decoded;
            CHECK(phone && phone->Pictures().size() == 1 && phone->Pictures()[0].width == 8 &&
                  phone->Pictures()[0].height == 4 &&
                  phone->Pictures()[0].name == "levels/test/portraits/eruptor.png" &&
                  art::alchemy::DecodePicture(*phone, phone->Pictures()[0], decoded) && decoded.rgba.size() == 32 &&
                  decoded.rgba[0] == 0xFFFF0000 && decoded.rgba[31] == 0xFF00FF00);
        }
        {
            // The 3DS games' IGZ v5 [V]: little-endian with v6's igImage2, where the Wii's has a shorter one.
            auto hand = art::alchemy::IgzFile::Parse(MakeIgz(0x47257313, 5, false, true));
            CHECK(hand && hand->Pictures().size() == 1);
            CHECK(hand && hand->Pictures().size() == 1 && hand->Pictures()[0].width == 8 &&
                  hand->Pictures()[0].height == 4 && hand->Pixels(hand->Pictures()[0]).size() == 0x200);
        }
        {
            auto v9 = art::alchemy::IgzFile::Parse(MakeIgz(0xB9BCDC57, 9));
            CHECK(v9 && v9->Dependencies() == std::vector<std::string>{ "textures:/JuiceStandard_Test_10.igz" });
        }

        // A picture kept square and drawn twice as wide: its two halves stay halves, its transparency too.
        {
            const art::Image wide = art::Resized({ 2, 2, { 0xFF0000FF, 0x00FF0000, 0xFF0000FF, 0x00FF0000 } }, 4, 2);
            CHECK(wide.width == 4 && wide.height == 2 && wide.rgba.size() == 8);
            CHECK(wide.rgba.size() == 8 && wide.rgba[0] == 0xFF0000FF && wide.rgba[3] == 0x00FF0000 &&
                  wide.rgba[4] == 0xFF0000FF);
            CHECK(art::Resized({}, 4, 2).rgba.empty());
        }

        // The games' manifests (games/*/<id>/art.json, built in): a game whose manifest exists is known.
        CHECK(art::Known("ssa") && art::Known("giants") && art::Known("swapforce") && art::Known("trapteam") &&
              art::Known("battlegrounds") && art::Known("lostislands") && art::Known("cloudpatrol"));

        // A malformed archive: entry sizes and offsets past its end are refused before anything is allocated (they
        // allocated up to 4 GB, then read zeros), and a compressed entry can't claim more than its chunks can hold.
        auto corrupt = [&](uint32_t entry, uint32_t word, uint32_t value) {
            std::vector<uint8_t> bad = MakeIga(igz);
            PutLe32(bad, 0x34 + 4 * 3 + 12 * entry + 4 * word, value);
            auto readBad = [bad](uint64_t offset, size_t size, uint8_t* to) {
                if (offset + size > bad.size())
                    return false;
                memcpy(to, bad.data() + offset, size);
                return true;
            };
            auto opened = art::alchemy::IgaArchive::Open(readBad, bad.size());
            return opened ? opened->Read(entry) : std::vector<uint8_t>{ 1 };
        };
        CHECK(corrupt(0, 1, 0x7FFFFFF0).empty()); // stored, 2 GB
        CHECK(corrupt(0, 1, 0x100000).empty()); // stored, 1 MB: past the end
        CHECK(corrupt(0, 0, 0x7FFFFFF0).empty()); // offset past the end
        CHECK(corrupt(1, 1, 0x10000000).empty()); // LZMA, 256 MB out of a 2 KB archive
        CHECK(corrupt(1, 1, uint32_t(text.size())).size() == text.size()); // the real size still reads
    }

    // --- Lux -------------------------------------------------------------------------------------------------------

    void TestLux()
    {
        // Fixed-Huffman zlib stream (Python zlib.compress, level 1) and a hand-made stored one.
        static const uint8_t Fixed[] = { 0x78, 0x01, 0x0B, 0xC9, 0xAF, 0x54, 0x70, 0xCA, 0xAF, 0xB0, 0x52, 0x70, 0xCF,
            0xCC, 0xC9, 0x51, 0x70, 0x2F, 0x2A, 0xCD, 0x2B, 0xD1, 0x51, 0x08, 0x2E, 0xA8, 0x2C, 0xCA, 0xD7, 0x51, 0x08,
            0x29, 0xCA, 0x4C, 0x4F, 0x4F, 0x2D, 0x52, 0xF0, 0x48, 0x2C, 0x28, 0xA8, 0xD4, 0x51, 0x70, 0x4A, 0x2C, 0xCE,
            0xD0, 0x51, 0x70, 0xCE, 0xC8, 0x2F, 0x00, 0x13, 0x7A, 0x23, 0x5D, 0x0B, 0x00, 0xEA, 0xC1, 0x68, 0xC2 };
        std::string expected = "Toy Box: ";
        for (int i = 0; i < 6; i++)
            expected += "Gill Grunt, Spyro, Trigger Happy, Bash, Chop Chop. ";
        std::vector<uint8_t> out;
        CHECK(art::lux::Inflate(Fixed, sizeof(Fixed), out) && std::string(out.begin(), out.end()) == expected);
        const uint8_t Stored[] = { 0x78, 0x01, 0x01, 0x03, 0x00, 0xFC, 0xFF, 'S', 'k', 'y' };
        out.clear();
        CHECK(art::lux::Inflate(Stored, sizeof(Stored), out) && std::string(out.begin(), out.end()) == "Sky");
        out.clear();
        CHECK(!art::lux::Inflate(Fixed, 20, out)); // cut short
        const uint8_t NotZlib[] = { 0x1F, 0x8B, 0x08, 0x00 };
        CHECK(!art::lux::Inflate(NotZlib, sizeof(NotZlib), out));
        // The output is bounded (a crafted stream unpacks to 1000 times its size): literals, copies and stored blocks.
        out.clear();
        CHECK(art::lux::Inflate(Fixed, sizeof(Fixed), out, expected.size()));
        out.clear();
        CHECK(!art::lux::Inflate(Fixed, sizeof(Fixed), out, expected.size() - 1));
        out.clear();
        CHECK(!art::lux::Inflate(Fixed, sizeof(Fixed), out, 5));
        out.clear();
        CHECK(!art::lux::Inflate(Stored, sizeof(Stored), out, 2));

        // An unpacked UI image stream with one record: an APKF package holding an 8x4 DXT5 picture, tiled, its
        // fetch constant after the BaseFlush/MipFlush words, its pixels where the SYHP chunk says.
        std::vector<uint8_t> body(0x400, 0);
        memcpy(body.data(), "APKF", 4);
        memcpy(&body[0x20], "\0XET", 4);
        memcpy(&body[0x20 + 0x30], "toy_test_hud", 12);
        const uint8_t Flushes[8] = { 0xFF, 0xFF, 0x00, 0x00, 0xFF, 0xFF, 0x00, 0x00 };
        memcpy(&body[0x80], Flushes, 8);
        PutBe32(body, 0x88, 0x80000002); // tiled, texture
        PutBe32(body, 0x8C, 20 | 1 << 6); // DXT4_5, 8-in-16
        PutBe32(body, 0x90, (8 - 1) | (4 - 1) << 13); // 8 x 4
        PutBe32(body, 0x9C, 1 << 9); // 2D
        memcpy(&body[0xC0], "SYHP", 4);
        PutBe32(body, 0xC8, 0x100), PutBe32(body, 0xD0, 0x200); // pixels at +0x100, 0x200 bytes
        Dxt5Block(&body[0x100 + art::TiledOffset(0, 0, 32, 4)], To565(255, 255, 0), 128);
        Dxt5Block(&body[0x100 + art::TiledOffset(1, 0, 32, 4)], To565(0, 255, 255), 255);
        std::vector<uint8_t> stream(8, 0);
        std::vector<uint8_t> head(16, 0);
        PutBe32(head, 12, uint32_t(body.size()));
        stream.insert(stream.end(), head.begin(), head.end());
        stream.insert(stream.end(), body.begin(), body.end());
        int found = 0;
        art::lux::DecodeImages(
            stream, [](const std::string& name) { return name == "toy_test_hud"; },
            [&](const std::string& name, const art::Image& image) {
                found++;
                CHECK(image.width == 8 && image.height == 4 && image.rgba[0] == 0x8000FFFFu);
                CHECK(image.rgba[4] == 0xFFFFFF00);
            });
        CHECK(found == 1);
        art::lux::DecodeImages(
            stream, [](const std::string&) { return false; }, [&](const std::string&, const art::Image&) { found++; });
        CHECK(found == 1);
        // A package whose SYHP chunk is cut by the end of its body (offset and size would read past it): skipped. The bytes after the record are what an old reader
        // took for the chunk's fields.
        {
            std::vector<uint8_t> shortBody(0x100, 0);
            memcpy(shortBody.data(), "APKF", 4);
            memcpy(&shortBody[0x20], "\0XET", 4);
            memcpy(&shortBody[0x20 + 0x30], "toy_short_hud", 13);
            memcpy(&shortBody[0x60], Flushes, 8);
            PutBe32(shortBody, 0x68, 0x80000002);
            PutBe32(shortBody, 0x6C, 20 | 1 << 6);
            PutBe32(shortBody, 0x70, (8 - 1) | (4 - 1) << 13);
            PutBe32(shortBody, 0x7C, 1 << 9);
            memcpy(&shortBody[0xF0], "SYHP", 4);
            std::vector<uint8_t> cut(8, 0);
            std::vector<uint8_t> cutHead(16, 0);
            PutBe32(cutHead, 12, uint32_t(shortBody.size()));
            cut.insert(cut.end(), cutHead.begin(), cutHead.end());
            cut.insert(cut.end(), shortBody.begin(), shortBody.end());
            PutBe32(cut, cut.size(), 0x80); // where the size field of the chunk would be
            int cutFound = 0;
            art::lux::DecodeImages(
                cut, [](const std::string&) { return true; },
                [&](const std::string&, const art::Image&) { cutFound++; });
            CHECK(cutFound == 0);
            // The same package with the chunk whole is read: the test is about the cut, not the package.
            std::vector<uint8_t> whole = shortBody;
            whole.resize(0x110, 0);
            PutBe32(whole, 0xF0 + 8, 0), PutBe32(whole, 0xF0 + 16, 0x80);
            std::vector<uint8_t> full(8, 0);
            PutBe32(cutHead, 12, uint32_t(whole.size()));
            full.insert(full.end(), cutHead.begin(), cutHead.end());
            full.insert(full.end(), whole.begin(), whole.end());
            art::lux::DecodeImages(
                full, [](const std::string&) { return true; },
                [&](const std::string&, const art::Image&) { cutFound++; });
            CHECK(cutFound == 1);
        }
        // A strm file around a stored zlib block of the same stream.
        std::vector<uint8_t> strm = { 's', 't', 'r', 'm' };
        strm.resize(0x14, 0);
        strm.push_back(0x78), strm.push_back(0x01), strm.push_back(0x01);
        uint16_t length = uint16_t(stream.size());
        strm.push_back(uint8_t(length)), strm.push_back(uint8_t(length >> 8)), strm.push_back(uint8_t(~length)),
            strm.push_back(uint8_t(~length >> 8));
        strm.insert(strm.end(), stream.begin(), stream.end());
        std::vector<uint8_t> unpacked;
        CHECK(art::lux::UnpackStream(strm, unpacked) && unpacked == stream);
    }

    // --- The rule: the figure's original game first, independent of the viewed game ---------------------------------------------

    void TestPortraitRule(const std::filesystem::path& scratch)
    {
        std::filesystem::path folder = scratch / "rule";
        std::filesystem::create_directories(folder);
        SetVariable("ARKEYAN_PORTRAITS", datadir::Text(folder));
        collection::Image square{ 4, 4, std::vector<uint32_t>(16, 0xFF336699) };
        for (const char* name : { "toy_eruptor_hud", "eruptor", "eruptor_lightcore", "eagle" })
            CHECK(collection::SavePng(square, datadir::Text(folder / (std::string(name) + ".png"))));
        const collection::Catalogue& catalogue = collection::Catalogue::Get();
        const collection::Toy* eruptor = catalogue.Find(9);
        const collection::Toy* jetVac = catalogue.Find(100);
        CHECK(eruptor != nullptr && jetVac != nullptr);
        if (eruptor == nullptr || jetVac == nullptr)
            return;
        auto file = [](const std::string& path) { return std::filesystem::path(path).filename().string(); };
        // One folder for every game (ARKEYAN_PORTRAITS): Spyro's Adventure's name for Eruptor first, its game.
        CHECK(file(collection::PortraitPath("giants", *eruptor)) == "toy_eruptor_hud.png");
        CHECK(file(collection::PortraitPath("ssa", *eruptor)) == "toy_eruptor_hud.png");
        CHECK(file(collection::PortraitPath("giants", *eruptor, 0x1206)) == "eruptor_lightcore.png");
        CHECK(
            file(collection::PortraitPath("ssa", *eruptor, 0x1206)) == "eruptor_lightcore.png"); // variant before plain
        CHECK(file(collection::PortraitPath("ssa", *jetVac)) == "eagle.png"); // else the other's
        bool fromDisc = false;
        collection::Image lightcore =
            collection::Portrait("giants", eruptor, collection::VariantKind::LightCore, 8, 0, &fromDisc);
        CHECK(fromDisc && lightcore.width == 8);
        // A toy no game has a picture of takes its family's picture (SSA's magic item icon), a toy's own first.
        const collection::Toy* anvil = catalogue.Find(200);
        const collection::Toy* peak = catalogue.Find(300);
        CHECK(anvil != nullptr && peak != nullptr);
        if (anvil != nullptr && peak != nullptr)
        {
            CHECK(collection::PortraitPath("ssa", *anvil).empty() && collection::PortraitPath("giants", *peak).empty());
            for (const char* name : { "elementiconmagicitem", "elementiconlocation" })
                CHECK(collection::SavePng(square, datadir::Text(folder / (std::string(name) + ".png"))));
            CHECK(file(collection::PortraitPath("ssa", *anvil)) == "elementiconmagicitem.png");
            CHECK(file(collection::PortraitPath("giants", *peak)) ==
                  "elementiconlocation.png"); // another game's family picture
            CHECK(collection::GameKindPicturePath("giants", collection::Category::Adventure).empty());
            CHECK(collection::SavePng(square, datadir::Text(folder / "magicitem_anvilrain.png")));
            CHECK(file(collection::PortraitPath("ssa", *anvil)) ==
                  "magicitem_anvilrain.png"); // the toy's own, from Giants
            collection::Portrait("ssa", peak, collection::VariantKind::Base, 8, 0, &fromDisc);
            CHECK(fromDisc);
            for (const char* name : { "elementiconmagicitem", "elementiconlocation", "magicitem_anvilrain" })
                std::filesystem::remove(folder / (std::string(name) + ".png"));
        }
        std::filesystem::remove(folder / "eagle.png");
        CHECK(collection::PortraitPath("ssa", *jetVac).empty());
        collection::Portrait("ssa", jetVac, collection::VariantKind::Base, 8, 0, &fromDisc);
        CHECK(!fromDisc); // drawn
        // Every portrait the catalogue gives Giants names a toy and variant it has.
        const collection::Game* giants = catalogue.FindGame("giants");
        CHECK(giants != nullptr && giants->portraits.size() >= 90);
        bool named = giants != nullptr;
        for (const auto& [key, name] : giants != nullptr ? giants->portraits : std::map<uint32_t, std::string>{})
        {
            const collection::Toy* toy = catalogue.Find(uint16_t(key >> 16));
            bool variant = (key & 0xFFFF) == 0;
            for (const collection::Variant& v : toy != nullptr ? toy->variants : std::vector<collection::Variant>{})
                variant = variant || v.id == (key & 0xFFFF);
            named = named && toy != nullptr && variant && !name.empty();
        }
        CHECK(named);
        SDL_unsetenv_unsafe("ARKEYAN_PORTRAITS");
    }

    // --- The discs (optional) --------------------------------------------------------------------------------------

    // [SwapForce] The catalogue names no artwork of it, only the swappers' halves: once they are all cached, the disc is
    // not read again; with one missing it is.
    void TestHalvesAlone(const std::filesystem::path& scratch)
    {
        const std::filesystem::path folder = scratch / "halves";
        SetVariable("ARKEYAN_PORTRAITS", datadir::Text(folder));
        std::filesystem::create_directories(art::ArtworkFolder("swapforce"));
        const collection::Game* game = collection::Catalogue::Get().FindGame("swapforce");
        CHECK(game != nullptr && game->artworks.empty() && !game->halves.empty());
        if (game == nullptr)
            return;
        const collection::Image picture{ 4, 4, std::vector<uint32_t>(16, 0xFF336699) };
        std::filesystem::path last;
        for (const auto& [key, name] : game->halves)
        {
            last = art::ArtworkFolder("swapforce") / (name + ".png");
            CHECK(collection::SavePng(picture, datadir::Text(last)));
        }
        int asked = 0;
        art::Disc disc{ [&](const std::string&) -> uint64_t { return asked++, 0; },
            [](const std::string&, uint64_t, size_t, uint8_t*) { return false; }, {} };
        CHECK(art::Extract("swapforce", disc, {}, art::Artworks).artworks == int(game->halves.size()) && asked == 0);
        std::filesystem::remove(last);
        art::Extract("swapforce", disc, {}, art::Artworks);
        CHECK(asked > 0);
        std::filesystem::remove_all(folder);
    }

    // Giants' logo is composed from the title's sprite sheet: the arch, "GIANTS", the 8 element medallions and the TM, on
    // the dark blue plate (games/giants/giants/docs/art.md). Layout checked against the press logo, by proportions.
    void TestGiantsLogo(const std::string& path)
    {
        SDL_Surface* loaded = SDL_LoadPNG(path.c_str());
        CHECK(loaded != nullptr);
        if (loaded == nullptr)
            return;
        SDL_Surface* logo = SDL_ConvertSurface(loaded, SDL_PIXELFORMAT_RGBA32);
        SDL_DestroySurface(loaded);
        const int w = logo->w, h = logo->h;
        auto pixel = [&](int x, int y) {
            return reinterpret_cast<const uint32_t*>(
                static_cast<const uint8_t*>(logo->pixels) + size_t(y) * logo->pitch)[x];
        };
        // Sizes: the press logo is 810x411 (1.97); the sheet's pieces give about 1020x540.
        CHECK(w >= 1000 && h >= 500);
        CHECK(double(w) / h > 1.85 && double(w) / h < 2.1);
        long opaque = 0, plate = 0, icy = 0, bandTotal = 0, bandPlate = 0, tail = 0;
        int icyLeft = w, icyRight = 0;
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++)
            {
                uint32_t p = pixel(x, y);
                int r = p & 0xFF, g = (p >> 8) & 0xFF, b = (p >> 16) & 0xFF, a = p >> 24;
                bool dark = a > 200 && b > r * 2 + 30 && r + g + b < 330; // the plate's blue
                opaque += a > 16, plate += dark;
                if (y >= h * 0.78 && y < h * 0.96 && x > w * 0.05 && x < w * 0.92)
                {
                    bandTotal++, bandPlate += dark;
                    if (a > 200 && b > 170 && b > r + 30) // the medallions' icy blue
                        icy++, icyLeft = std::min(icyLeft, x), icyRight = std::max(icyRight, x);
                }
                tail += x >= w * 0.97 && y >= h * 0.7 && a > 200;
            }
        CHECK(double(opaque) / (w * h) > 0.75 && double(opaque) / (w * h) < 0.9); // press logo: 0.84
        CHECK(double(plate) / (w * h) > 0.15); // the plate, behind the pieces
        CHECK(double(bandPlate) / bandTotal > 0.1); // the plate between and around the medallions
        CHECK(double(icy) / bandTotal > 0.2); // the medallion row
        CHECK(icyLeft < w * 0.15 && icyRight > w * 0.85); // 8 medallions across ~80% of the width
        CHECK(tail > 20); // the TM, past the plate
        CHECK((pixel(0, 0) >> 24) == 0 && (pixel(w - 1, 0) >> 24) == 0 &&
              (pixel(0, h - 1) >> 24) == 0); // transparent corners
        // Under the medallions the plate reaches the bottom edge's margin: an opaque dark blue texel in the last 4% of rows.
        bool footer = false;
        for (int x = int(w * 0.3); x < w * 0.7 && !footer; x++)
            for (int y = int(h * 0.97); y < h; y++)
            {
                uint32_t p = pixel(x, y);
                footer |= (p >> 24) > 128 && ((p >> 16) & 0xFF) > (p & 0xFF);
            }
        CHECK(footer);
        printf("  giants logo: plate %.2f, medallions %.2f, TM %ld texels\n", double(plate) / (w * h),
            double(icy) / bandTotal, tail);
        SDL_DestroySurface(logo);
    }

    // [Imaginators] A Sensei's class icon is the badge's glyph alone: nothing of the badge's lit rim past the dark ring
    // around the glyph, nor of the frame's grey highlight inside it (an arc at the top left). [SwapForce] A swapper's
    // movement icon as the HUD shows it: the black symbol on the yellow hexagon.
    void TestIconLooks(const char* game)
    {
        auto load = [game](const char* name) {
            return collection::LoadPng(datadir::Text(art::IconFolder(game) / (std::string(name) + ".png")));
        };
        if (strncmp(game, "imaginators", 11) == 0)
            for (const char* name : { "class_ninja", "class_knight", "class_sorcerer", "class_quickshot" })
            {
                const collection::Image icon = load(name);
                size_t rim = 0, glyph = 0, arc = 0;
                for (int y = 0; y < icon.height; y++)
                    for (int x = 0; x < icon.width; x++)
                    {
                        if ((icon.rgba[size_t(y) * size_t(icon.width) + size_t(x)] >> 24) <= 32)
                            continue;
                        const float dx = float(x) + 0.5f - float(icon.width) / 2,
                                    dy = float(y) + 0.5f - float(icon.height) / 2;
                        const float distance = std::sqrt(dx * dx + dy * dy) / (float(icon.width) / 2);
                        (distance > 0.64f ? rim : glyph)++;
                        arc += distance >= 0.49f && dx < 0 && dy < 0 && std::fabs(dx - dy) < float(icon.width) / 5;
                    }
                printf("  %s: %zu glyph, %zu rim and %zu arc pixels\n", name, glyph, rim, arc);
                CHECK(!icon.Empty() && glyph > 100 && rim == 0 && arc < 60);
            }
        if (strncmp(game, "swapforce", 9) == 0)
            for (const char* name : { "swap_climber", "swap_bouncer", "swap_teleporter" })
            {
                const collection::Image icon = load(name);
                size_t opaque = 0, yellow = 0, black = 0;
                for (uint32_t pixel : icon.rgba)
                {
                    if ((pixel >> 24) < 128)
                        continue;
                    const uint32_t r = pixel & 0xFF, g = pixel >> 8 & 0xFF, b = pixel >> 16 & 0xFF;
                    opaque++;
                    yellow += r > 140 && g > 120 && b < 120;
                    black += r < 64 && g < 64 && b < 64;
                }
                printf("  %s: %zu opaque, %zu yellow, %zu black\n", name, opaque, yellow, black);
                CHECK(!icon.Empty() && opaque * 10 >= icon.rgba.size() * 4 && yellow * 10 >= opaque * 3 &&
                      black * 20 >= opaque);
            }
    }

    // [SwapForce] [TrapTeam] [SuperChargers] [Imaginators] The upgrades read from a later game's disc (game_text.cpp):
    // every Skylander and swapper half of the game listed with names in each of the disc's languages, the groups where
    // the figure keeps them; prints one toy's list.
    int CheckLaterUpgrades(const char* game, bool extracted, uint16_t sample, int sampleVariant)
    {
        CHECK(extracted);
        const collection::Catalogue& catalogue = collection::Catalogue::Get();
        int listed = 0, named = 0, characters = 0;
        for (const collection::Toy* toy : catalogue.Accepted(game))
        {
            using collection::Category;
            bool character = toy->category == Category::Core || toy->category == Category::Giant ||
                             toy->category == Category::SwapTop || toy->category == Category::SwapBottom;
            if (!character || figures::IsVehicleType(toy->type))
                continue;
            characters++;
            collection::UpgradeTable fr = collection::Upgrades(*toy, game, "fr");
            if (!fr.fromDisc)
            {
                printf("  no upgrades: %u %s\n", toy->type, toy->name.c_str());
                continue;
            }
            listed++;
            bool half = toy->category == Category::SwapTop || toy->category == Category::SwapBottom;
            size_t basic = 0, first = 0, second = 0, soul = 0;
            bool texts = true;
            for (const collection::Upgrade& upgrade : fr.upgrades)
            {
                using collection::UpgradePath;
                basic += upgrade.path == UpgradePath::Basic;
                first += upgrade.path == UpgradePath::First;
                second += upgrade.path == UpgradePath::Second;
                soul += upgrade.path == UpgradePath::SoulGem;
                texts = texts && !upgrade.name.empty();
            }
            CHECK(basic == (half ? 3u : 4u) && first == (half ? 2u : 3u) && second == first && soul >= 1);
            bool all = texts && !fr.pathNames[0].empty() && !fr.pathNames[1].empty();
            if (!all)
                printf("  a name missing: %u %s\n", toy->type, toy->name.c_str());
            named += all;
        }
        printf("  upgrades of %d of %d Skylanders and halves, %d with every name\n", listed, characters, named);
        if (const collection::Toy* toy = catalogue.Find(sample))
        {
            collection::UpgradeTable table = collection::Upgrades(*toy, game, "fr", sampleVariant);
            printf("  %s (%s): %s / %s / %s\n", toy->name.c_str(), game, table.groupNames[0].c_str(),
                table.pathNames[0].c_str(), table.pathNames[1].c_str());
            for (const collection::Upgrade& upgrade : table.upgrades)
                printf("    bit %d group %d %d gold year %d: %s -- %s\n", upgrade.bit, int(upgrade.path), upgrade.price,
                    upgrade.year, upgrade.name.c_str(), upgrade.description.c_str());
        }
        return listed;
    }

    void TestDisc(const char* game, const char* iso, int minimumPortraits, int icons)
    {
        DiscFileSystem disc;
        CHECK(std::filesystem::is_directory(iso) ? disc.OpenWiiU(iso, "") : disc.Open(iso));
        uint64_t start = SDL_GetTicksNS();
        art::Extraction got = art::Extract(game, art::ReadFrom(disc), { 0x89, 'P', 'N', 'G' });
        double first = (SDL_GetTicksNS() - start) / 1e9;
        start = SDL_GetTicksNS();
        art::Extraction again = art::Extract(game, art::ReadFrom(disc));
        double cached = (SDL_GetTicksNS() - start) / 1e9;
        printf("%s: logo %d, background %d, title icon %d, %d portraits in %s (%.2f s; cached: %.2f s)\n", game,
            got.logo, got.background, got.titleIcon, got.portraits, datadir::Text(art::PortraitFolder(game)).c_str(),
            first, cached);
        CHECK(got.logo && got.background && got.titleIcon && got.portraits >= minimumPortraits);
        if (std::string_view(game) == "ssa_wiiu") // its titles, whose English names are the texts' keys
        {
            const auto awards = art::ReadAwardNames(game, art::ReadFrom(disc));
            CHECK(awards.size() == 19 && awards.at(2).at("en") == "Captain" && !awards.at(2).at("ja").empty());
            CHECK(awards.at(12).at("en") == "Savior of Skyland");
            CHECK(art::ReadLevelNames(game, art::ReadFrom(disc))["level_001_castle"]["ja"].IsString());
        }
        CHECK(again.portraits == got.portraits && again.logo && cached < first);
        // Every icon of the manifest, each a small square picture (the cards' corners).
        printf("  %d icons in %s\n", got.icons, datadir::Text(art::IconFolder(game)).c_str());
        CHECK(got.icons == icons && again.icons == icons);
        std::error_code none;
        for (const auto& entry : std::filesystem::directory_iterator(art::IconFolder(game), none))
        {
            SDL_Surface* surface = SDL_LoadPNG(datadir::Text(entry.path()).c_str());
            CHECK(surface != nullptr && surface->w >= 16 && surface->w <= 512 && surface->h >= 16 && surface->h <= 512);
            SDL_DestroySurface(surface);
        }
        TestIconLooks(game);
        // [SwapForce] [SuperChargers] Every hat the game has its icon now, a square picture, which HatIconPath finds.
        const collection::Catalogue& hats = collection::Catalogue::Get();
        const collection::Game* hatGame = hats.FindGame(game);
        const bool hasHatIcons = strncmp(game, "swapforce", 9) == 0 || strcmp(game, "superchargers") == 0;
        int withIcon = 0;
        for (const auto& [hat, name] : hatGame != nullptr ? hatGame->hats : std::map<uint16_t, std::string>{})
            if (!hats.HatIcon(hat).empty() &&
                std::filesystem::exists(art::HatFolder(game) / (hats.HatIcon(hat) + ".png")))
                withIcon++;
        printf("  %d of %zu hats with an icon in %s\n", withIcon, hatGame != nullptr ? hatGame->hats.size() : size_t(0),
            datadir::Text(art::HatFolder(game)).c_str());
        CHECK(!hasHatIcons || (hatGame != nullptr && withIcon == int(hatGame->hats.size()) && got.hats >= withIcon &&
                                  again.hats == got.hats));
        if (hasHatIcons)
        {
            std::string pirate = collection::HatIconPath(6);
            SDL_Surface* surface = pirate.empty() ? nullptr : SDL_LoadPNG(pirate.c_str());
            CHECK(surface != nullptr && surface->w == surface->h && surface->w >= 32 && surface->w <= 512);
            SDL_DestroySurface(surface);
        }
        // The upgrades' pictures: every upgrade of Eruptor's has its picture (Swap Force and later: the tree's landscape
        // preview, about 1.4:1; SSA, Giants, Trap Team: the upgrade's pose), which UpgradeIconPath finds; read once.
        const bool imaginators = strncmp(game, "imaginators", 11) == 0; // either edition
        const bool later = strncmp(game, "swapforce", 9) == 0 || strcmp(game, "superchargers") == 0 || imaginators;
        const int minimumIcons = later ? 900 : strcmp(game, "ssa") == 0 ? 350 : 600;
        const bool ownUpgrades = strcmp(game, "ssa_wiiu") != 0; // its texts, in Japanese alone, are not read
        if (ownUpgrades)
        {
            int pictured = 0, upgrades = 0;
            for (const collection::Upgrade& upgrade :
                collection::Upgrades(*collection::Catalogue::Get().Find(9), game, "en").upgrades)
            {
                std::string path = collection::UpgradeIconPath(game, upgrade.icon);
                SDL_Surface* surface = path.empty() ? nullptr : SDL_LoadPNG(path.c_str());
                pictured +=
                    surface != nullptr && (later ? surface->w > surface->h : surface->w >= 64) && surface->h >= 64;
                upgrades++;
                SDL_DestroySurface(surface);
            }
            printf("  %d upgrade pictures in %s; %d of Eruptor's %d upgrades have theirs\n", got.upgradeIcons,
                datadir::Text(art::UpgradeIconFolder(game)).c_str(), pictured, upgrades);
            CHECK(upgrades >= 11 && pictured == upgrades && got.upgradeIcons >= minimumIcons &&
                  again.upgradeIcons == got.upgradeIcons);
            // [Imaginators] A creation crystal's: Quickshot's primary, specialist and Soul Gem, and a fire crystal's
            // elemental attack.
            if (imaginators)
            {
                int crystal = 0;
                for (int bit : { 0, 3, 4, 5, 6, 9, 11 })
                    crystal += !collection::UpgradeIconPath(
                        game, collection::CrystalUpgradeIcon(3, collection::Element::Fire, bit))
                                    .empty();
                printf("  %d of 7 crystal upgrades with a picture\n", crystal);
                CHECK(crystal == 7);
            }
            // A file of an older reader (no "version": no pictures named) is read again.
            const std::string old = R"({"format": 1, "game": "x", "toys": {}})";
            SDL_SaveFile(datadir::Text(collection::UpgradeFile(game)).c_str(), old.data(), old.size());
            CHECK(art::Extract(game, art::ReadFrom(disc), {}, art::Upgrades).upgrades &&
                  !collection::UpgradeIconPath(
                      game, collection::Upgrades(*collection::Catalogue::Get().Find(9), game, "en").upgrades[0].icon)
                      .empty());
        }
        auto size = [](const std::string& path, int& w, int& h) {
            SDL_Surface* surface = path.empty() ? nullptr : SDL_LoadPNG(path.c_str());
            w = surface != nullptr ? surface->w : 0, h = surface != nullptr ? surface->h : 0;
            SDL_DestroySurface(surface);
        };
        int w, h;
        size(art::CachedPath(game, art::Role::Logo), w, h);
        printf("  logo %dx%d", w, h);
        // [Imaginators] the title screen's, cut along its letters (games/imaginators/imaginators/docs/art.md).
        CHECK(imaginators ? (w == 458 && (h == 243 || h == 242)) : (w >= 512 && h >= 200 && w > h));
        // [SwapForce] No picture of the logo on the disc is larger than 872x400: the title screen's lossless 32-bit one
        // (juicestandard_title_00) is the sharpest, the DXT5 copy of it (title_10) the same size.
        CHECK(strncmp(game, "swapforce", 9) != 0 || (w == 872 && h == 400));
        size(art::CachedPath(game, art::Role::Background), w, h);
        printf(", background %dx%d\n", w, h);
        // [Imaginators, SuperChargers] the dashboard's 1920x1080 backdrop (nxeart) or a menu picture.
        CHECK(w >= 512 && h >= 512 && (strcmp(game, "imaginators") != 0 || (w == 1920 && h == 1080)));
        // [Imaginators] the Wii U's has no dashboard: the rays behind a level's card, without their transparent middle.
        if (strcmp(game, "imaginators_wiiu") == 0)
        {
            SDL_Surface* loaded = SDL_LoadPNG(art::CachedPath(game, art::Role::Background).c_str());
            SDL_Surface* rays = loaded != nullptr ? SDL_ConvertSurface(loaded, SDL_PIXELFORMAT_RGBA32) : nullptr;
            CHECK(rays != nullptr && w == 1024 && h == 724);
            bool opaque = rays != nullptr;
            for (int y = 0; opaque && y < rays->h; y++)
                for (int x = 0; opaque && x < rays->w; x++)
                    opaque =
                        static_cast<const uint8_t*>(rays->pixels)[size_t(y) * rays->pitch + size_t(x) * 4 + 3] == 255;
            CHECK(opaque);
            SDL_DestroySurface(rays);
            SDL_DestroySurface(loaded);
        }
        if (strcmp(game, "giants") == 0)
            TestGiantsLogo(art::CachedPath(game, art::Role::Logo));
        // Every toy the game accepts that the catalogue gives a picture has one now.
        int missing = 0;
        const collection::Catalogue& catalogue = collection::Catalogue::Get();
        for (const collection::Toy* toy : catalogue.Accepted(game))
        {
            const collection::Game* entry = catalogue.FindGame(game);
            bool listed = entry->names.contains(toy->type) || entry->images.contains(toy->type) ||
                          entry->portraits.contains(uint32_t(toy->type) << 16);
            if (listed && collection::GamePortraitPath(game, *toy).empty())
                missing++, fprintf(stderr, "  no picture for %s\n", toy->name.c_str());
        }
        CHECK(missing == 0);
        // With this disc alone, every toy the game reads has a picture: its own, else its family's (SSA's magic items
        // and adventure packs it draws no picture of).
        int drawn = 0;
        for (const collection::Toy* toy : catalogue.Accepted(game))
        {
            bool own = !collection::GamePortraitPath(game, *toy).empty();
            if (!own && collection::GameKindPicturePath(game, toy->category).empty())
                drawn++, fprintf(stderr, "  only a drawn icon for %s\n", toy->name.c_str());
        }
        // [TrapTeam] 28 toys have only a drawn icon from this disc: the 8 Giants and 2 items whose only picture here is a
        // later repose, the 16 swappers' bottoms (the collection shows tops), Fiery Forge and Arkeyan Crossbow (one
        // alternate each): their own game's disc gives them a picture (docs/runtime/host/game_art.md).
        // [SuperChargers] 2: the UFO Hat (only its variant's) and Threat Rocket (a racing villain's vehicle, no badge);
        // [Imaginators] Threat Rocket and its Mystery Chest (no badge); its UFO Hat has one (tools/catalogue_tables.py).
        CHECK(drawn == (strncmp(game, "trapteam", 8) == 0       ? 28
                           : strcmp(game, "superchargers") == 0 ? 2
                           : imaginators                        ? 2
                                                                : 0));

        // Every picture of a variant the catalogue maps (portraits, artworks) is on the disc; the best picture of each
        // toy and variant is its own artwork when the game has one (Giants: 99, about 1000x960).
        const collection::Game* entry = catalogue.FindGame(game);
        int ownPortraits = 0, ownArtworks = 0, absent = 0;
        for (const auto* pictures : { &entry->portraits, &entry->artworks, &entry->halves })
            for (const auto& [key, name] : *pictures)
            {
                bool art = pictures != &entry->portraits; // the artworks folder holds the halves too
                std::filesystem::path path =
                    (art ? art::ArtworkFolder(game) : art::PortraitFolder(game)) / (name + ".png");
                std::error_code error;
                if (!std::filesystem::is_regular_file(path, error))
                    absent++, fprintf(stderr, "  missing %s\n", datadir::Text(path).c_str());
                (art ? ownArtworks : ownPortraits) += (key & 0xFFFF) != 0 && pictures != &entry->halves;
            }
        CHECK(absent == 0);
        printf("  %d artworks; variants with their own portrait %d, with their own artwork %d\n", got.artworks,
            ownPortraits, ownArtworks);
        if (strncmp(game, "swapforce", 9) == 0)
        {
            // [SwapForce] The swap screen's pictures of the swappers' halves (50 named by the catalogue's "halves", and the
            // belt picture that the game names "altdecocowboytop", not mapped). The disc's face-off portraits are cut at the
            // waist and not read: Series 2 Zook's best picture is his own collection icon.
            CHECK(got.artworks == 51 && again.artworks == 51);
            CHECK(entry->halves.size() == 50);
            // Every swapper half has a picture (the plain toy's, and each variant's own), cut out on transparency, to be stacked.
            int halves = 0;
            for (const collection::Toy* toy : catalogue.Accepted(game))
                if (toy->category == collection::Category::SwapTop || toy->category == collection::Category::SwapBottom)
                {
                    std::string path = collection::HalfPicturePath(*toy, 0);
                    size(path, w, h);
                    CHECK(!path.empty() && w >= 256 && h >= 256);
                    halves += !path.empty();
                }
            CHECK(halves == 32);
            // Boom Jet's two halves stack: top above bottom at the wider's width; Dark Blast Zone's own pictures.
            const collection::Toy* boomTop = catalogue.Find(2000);
            const collection::Toy* boomBottom = catalogue.Find(1000);
            collection::Image boom = boomTop != nullptr && boomBottom != nullptr
                                         ? collection::SwapperPicture(*boomTop, 0x2000, *boomBottom, 0x2000)
                                         : collection::Image{};
            CHECK(!boom.Empty() && boom.width > 200 && boom.height > boom.width / 2 && boom.height < boom.width * 2);
            // SWAPPER_PICTURES=<folder> writes every matched swapper's picture, the variants and a few mixed ones, to look at.
            const char* sheet = getenv("SWAPPER_PICTURES"); // NOLINT(concurrency-mt-unsafe)
            if (sheet != nullptr && *sheet)
            {
                std::filesystem::create_directories(sheet);
                auto write = [&](uint16_t top, uint16_t topVariant, uint16_t bottom, uint16_t bottomVariant,
                                 const std::string& name) {
                    collection::Image image = collection::SwapperPicture(
                        *catalogue.Find(top), topVariant, *catalogue.Find(bottom), bottomVariant);
                    CHECK(!image.Empty() && collection::SavePng(image, std::string(sheet) + "/" + name + ".png"));
                };
                for (uint16_t i = 0; i < 16; i++)
                    write(2000 + i, 0, 1000 + i, 0,
                        "matched-" + std::to_string(100 + i).substr(1) + "-" + catalogue.Find(2000 + i)->name);
                for (uint16_t i = 0; i < 16; i++)
                    for (const collection::Variant& variant : catalogue.Find(2000 + i)->variants)
                        if (variant.id != 0 && variant.id != 0x2000)
                            write(2000 + i, variant.id, 1000 + i, variant.id,
                                "variant-" + std::to_string(100 + i).substr(1) + "-" + std::to_string(variant.id));
                for (auto [top, bottom] : { std::pair{ 2012, 1010 }, std::pair{ 2000, 1015 }, std::pair{ 2007, 1002 },
                         std::pair{ 2004, 1001 }, std::pair{ 2010, 1006 } })
                    write(uint16_t(top), 0, uint16_t(bottom), 0,
                        "mixed-" + std::to_string(top) + "-" + std::to_string(bottom));
            }
            CHECK(collection::HalfPicturePath(*catalogue.Find(2004), 0x2402)
                    .ends_with("artworks/darkblasttop_wii_material.png"));
            CHECK(collection::HalfPicturePath(*catalogue.Find(1013), 0x2402)
                    .ends_with("artworks/altdecocowboylegs_wii_material.png"));
            CHECK(collection::HalfPicturePath(*catalogue.Find(2013), 0x2402)
                    .ends_with("artworks/altdecocowboybelt_wii_material.png"));
            const collection::Toy* zook = catalogue.Find(25);
            std::string best = zook != nullptr ? collection::BestPicturePath(game, *zook, 0x1801) : std::string();
            size(best, w, h);
            CHECK(best.ends_with("portraits/" + entry->portraits.at(25u << 16 | 0x1801) + ".png") && w == 192 &&
                  h == 192);
            // Bash as the game's menu shows him [V] (run of 2026-11-29: a Series 2 Bash with 0x0257 and the Wow Pow shows
            // Tennis Tail, Stone Projection, Pulver Roll, the Soul Gem and the Wow Pow bought, the first path locked).
            CHECK(CheckLaterUpgrades(game, got.upgrades && again.upgrades, 4, 0x1801) == 101);
            collection::UpgradeTable bash = collection::Upgrades(*catalogue.Find(4), game, "fr", 0x1801);
            CHECK(bash.upgrades.size() == 12 && bash.upgrades[0].name == "Retour à l'envoyeur" &&
                  bash.upgrades[0].price == 500 && bash.upgrades[7].name == "Roulade terrestre" &&
                  bash.upgrades[7].bit == 6 && bash.upgrades[7].path == collection::UpgradePath::Second &&
                  bash.upgrades[10].bit == 9 && bash.upgrades[11].bit == 10 && bash.upgrades[11].year == 1 &&
                  !bash.keepsOtherPath);
            CHECK(bash.groupNames[0] == "Améliorations de base" && bash.pathNames[0] == "Dragon de granit" &&
                  collection::Upgrades(*catalogue.Find(4), game, "nl").upgrades[0].name != bash.upgrades[0].name);
            CHECK(collection::Upgrades(*catalogue.Find(4), game, "fr", 0x0000).upgrades.size() == 11);
            // A swapper half: 3 basic upgrades, 2 per path, the Soul Gem, at their own prices.
            collection::UpgradeTable half = collection::Upgrades(*catalogue.Find(2004), game, "fr");
            CHECK(half.upgrades.size() == 8 && half.upgrades[0].price == 300 && half.upgrades[2].bit == 4 &&
                  half.upgrades[3].bit == 5 && half.upgrades[6].bit == 6 && half.upgrades[7].bit == 7 &&
                  half.upgrades[7].price == 3500);
            return;
        }
        if (strcmp(game, "trapteam") == 0)
        {
            // [TrapTeam] 347 toy and trap pictures (128 px), 92 villain pictures; a trap has a picture whatever its shape.
            CHECK(got.portraits == 441);
            const collection::Toy* trap = catalogue.Find(210);
            size(collection::PortraitPath(game, *trap, 0x3008), w, h);
            CHECK(trap != nullptr && w == 128 && h == 128);
            for (const collection::Villain& villain : catalogue.FindGame(game)->villains)
                CHECK(!collection::VillainPicturePath(game, villain).empty() &&
                      !collection::VillainPicturePath(game, villain, false).empty());
            CHECK(CheckLaterUpgrades(game, got.upgrades && again.upgrades, 14, 0x3809) == 119);
            collection::UpgradeTable gill = collection::Upgrades(*catalogue.Find(14), game, "fr", 0x3809);
            CHECK(gill.upgrades.size() == 12 && gill.upgrades[0].name == "Harpons à barbe" &&
                  gill.upgrades[11].bit == 10 && gill.pathNames[1] == "Tisseur aquatique");
            CHECK(collection::Upgrades(*catalogue.Find(14), game, "fr", 0x0000).upgrades.size() == 11);
            CHECK(collection::Upgrades(*catalogue.Find(1004), game, "fr").upgrades.size() == 8); // the legs
            return;
        }
        if (imaginators)
        {
            // [Imaginators] 565 badges, 172 px: a Sensei's, a variant's, a crystal's (one per element).
            for (uint16_t type : { 601, 627, 682, 3227 })
            {
                size(collection::PortraitPath(game, *catalogue.Find(type), 0), w, h);
                CHECK(w == 172 && h == 172);
            }
            CHECK(collection::GamePortraitPath(game, *catalogue.Find(602), 0x5403)
                    .ends_with("collection_macetriceratops_legendary.png"));
            // The creation parts' names (game_text.cpp), in the disc's French and Dutch: a head, a weapon, a primary power;
            // English, which the Xbox 360's disc does not have, gets its first language.
            CHECK(got.partNames && again.partNames);
            CHECK(collection::PartName(game, 6, "fr") == "Tête d'oiseau" &&
                  collection::PartName(game, 6, "nl") == "Veertastisch" &&
                  collection::PartName(game, 6, "en") ==
                      (strcmp(game, "imaginators") == 0 ? "Tête d'oiseau" : "Cawesome"));
            CHECK(collection::PartName(game, 30100, "fr") == "Arc elfique" &&
                  collection::PartName(game, 22001, "nl") == "Multischot");
            CHECK(collection::PartName(game, 999, "fr").empty()); // no such part
            CHECK(CheckLaterUpgrades(game, got.upgrades && again.upgrades, 601, 0) == 119);
            // A Sensei: the Soul Gem's group holds the Sky-Chi power too, not sold (bit 10 [?]).
            collection::UpgradeTable sensei = collection::Upgrades(*catalogue.Find(601), game, "fr", 0);
            CHECK(sensei.keepsOtherPath && sensei.upgrades.size() == 12 && sensei.upgrades[11].bit == 10 &&
                  sensei.upgrades[11].path == collection::UpgradePath::SoulGem && sensei.upgrades[11].price == 0 &&
                  sensei.groupNames[0] == "Améliorations de base");
            return;
        }
        if (strcmp(game, "superchargers") == 0)
        {
            // [SuperChargers] 469 round badges (88 px) of every toy of the five games; a vehicle's and a trophy's own.
            for (uint16_t type : { 3227, 3224, 3500, 3400 })
            {
                size(collection::PortraitPath(game, *catalogue.Find(type), 0), w, h);
                CHECK(w == 88 && h == 88);
            }
            CHECK(collection::GamePortraitPath(game, *catalogue.Find(3224), 0x441E)
                    .ends_with("collection_vehiclefirecar_gold.png"));
            CHECK(CheckLaterUpgrades(game, got.upgrades && again.upgrades, 3400, 0) == 119);
            collection::UpgradeTable fiesta = collection::Upgrades(*catalogue.Find(3400), game, "fr", 0);
            CHECK(fiesta.keepsOtherPath && fiesta.upgrades.size() == 11 && fiesta.upgrades[0].name == "Dissimulation" &&
                  !fiesta.upgrades[0].description.empty() && fiesta.groupNames[0] == "Base" &&
                  fiesta.pathNames[1] == "Superstar !");
            CHECK(collection::Upgrades(*catalogue.Find(3227), game, "fr").vehicle); // a vehicle: its two gauges
            return;
        }
        if (!ownUpgrades)
        {
            CHECK(!got.upgrades && got.portraits == 37 && got.artworks == 0);
            return;
        }
        // The upgrades (game_text.cpp): every Skylander's list, read once; Spyro's as both games show it [V] (runs of
        // 2026-10-26: the figure with bits 2 and 6 and 9 shows Long Range Raze, the second path's first upgrade and the
        // Soul Gem's bought).
        CHECK(got.upgrades && again.upgrades);
        const collection::Toy* spyro = catalogue.Find(16);
        collection::UpgradeTable spyroUp = collection::Upgrades(*spyro, game, "en"),
                                 spyroFr = collection::Upgrades(*spyro, game, "fr");
        bool giants = strcmp(game, "giants") == 0;
        // Trap Team's Wii U edition lists Spyro's as Giants does.
        const bool asGiants = giants || strcmp(game, "trapteam_wiiu") == 0;
        CHECK(spyroUp.fromDisc && spyroUp.upgrades.size() == (asGiants ? 12u : 11u));
        if (spyroUp.upgrades.size() >= 11)
        {
            const auto& u = spyroUp.upgrades;
            CHECK(
                u[0].bit == 2 && u[0].price == 500 && u[0].name == (asGiants ? "Long Range Raze" : "Longe Range Raze"));
            CHECK(u[7].bit == 6 && u[7].path == collection::UpgradePath::Second && u[7].name == "Stun Charge" &&
                  u[7].price == 1700);
            CHECK(u[10].bit == 9 && u[10].path == collection::UpgradePath::SoulGem &&
                  u[10].name == "Spyro's Earth Pound" && u[10].price == 4000);
            CHECK(spyroUp.pathNames[0] == "Sheep Burner Spyro" && spyroUp.pathNames[1] == "Blitz Spyro");
            CHECK(spyroFr.upgrades.size() == u.size() && spyroFr.upgrades[7].name == "Charge étourdissante");
        }
        int listed = 0;
        for (const collection::Toy* toy : catalogue.Accepted(game))
            listed += (toy->category == collection::Category::Core || toy->category == collection::Category::Giant) &&
                      collection::Upgrades(*toy, game).fromDisc;
        printf("  upgrades of %d Skylanders\n", listed);
        CHECK(listed >= (giants ? 53 : 37));
        if (giants)
        {
            CHECK(got.artworks == 99 && again.artworks == 99);
            const collection::Toy* eruptor = catalogue.Find(9);
            std::string best = eruptor != nullptr ? collection::BestPicturePath(game, *eruptor, 0x1801) : std::string();
            size(best, w, h);
            CHECK(best.ends_with("artworks/eruptorseries2.png") && h == 960 && w > 960);
            const collection::Toy* chill = catalogue.Find(106);
            CHECK(chill != nullptr &&
                  collection::BestPicturePath(game, *chill, 0x7777).ends_with("artworks/icevalkyrie.png"));
        }
    }
}

void TestIco()
{
    // A 64x64 PNG header (signature, IHDR chunk) is all MakeIco reads.
    std::vector<uint8_t> png = { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n', 0, 0, 0, 13, 'I', 'H', 'D', 'R', 0, 0, 0,
        64, 0, 0, 0, 64, 8, 6, 0, 0, 0 };
    png.resize(40, 0);
    std::vector<uint8_t> ico = MakeIco(png);
    CHECK(ico.size() == 22 + png.size());
    CHECK(ico[2] == 1 && ico[4] == 1); // an icon, one image
    CHECK(ico[6] == 64 && ico[7] == 64); // its size
    CHECK(ico[14] == png.size() && ico[18] == 22); // its length and offset
    CHECK(std::equal(png.begin(), png.end(), ico.begin() + 22));
    png[19] = 0; // 256 is stored as 0
    png[18] = 1;
    png[23] = 0;
    png[22] = 1;
    CHECK(MakeIco(png)[6] == 0);
    png[22] = 2; // not square
    CHECK(MakeIco(png).empty());
    CHECK(MakeIco({ 1, 2, 3 }).empty());
}

// Which languages a disc holds, from file names typed by hand (no game data).
void TestDiscLanguages()
{
    using V = std::vector<std::string>;
    // Spyro's Adventure: text folders and voice banks, per language; other folders (Japanese) and stray files are ignored.
    V lux = { "/audio/eng/voice.bnk", "/audio/fre/voice.bnk", "/audio/spa/voice.bnk", "/audio/levels/a.bnk",
        "/text/eng/global.lxb", "/text/fre/global.lxb", "/Text/GER/global.lxb", "/text/jap/global.lxb", "/text/dan",
        "/movies/eng/legal.bik" };
    art::DiscLanguages ssa = art::LanguagesOnDisc("ssa", lux);
    CHECK((ssa.text == V{ "en", "fr", "de" }));
    CHECK((ssa.voice == V{ "en", "fr", "es" })); // text and voices are decided apart
    CHECK((art::LanguagesOnDisc("ssa", { "\\audio\\ita\\voice.bnk" }).voice == V{ "it" }));
    CHECK(art::LanguagesOnDisc("ssa", { "/default.xex" }).text.empty()); // no marker: unknown

    // Swap Force: archives/<name>_<code>.pak.
    V us = { "/archives/boss_kaos_bank_lv_en.pak", "/archives/boss_kaos_bank_lv_fr.pak", "/archives/ui_en.pak",
        "/archives/shared.pak", "/archives/hat_staging.pak", "/default.xex" };
    CHECK((art::LanguagesOnDisc("swapforce", us).text == V{ "en", "fr" }));
    CHECK((art::LanguagesOnDisc("swapforce", us).voice == V{ "en", "fr" }));
    V europe = { "/archives/a_it.pak", "/archives/a_es.pak", "/archives/b_es.pak", "/other/c_en.pak" };
    CHECK((art::LanguagesOnDisc("swapforce", europe).text == V{ "es", "it" }));
    CHECK(art::LanguagesOnDisc("swapforce", { "/archives/a_xx.pak", "/archives/a.pak" }).voice.empty());
    // The other languages of the engine's list are named too, in the list's order; a code it has not got is ignored.
    V east = { "/archives/a_ru.pak", "/archives/a_pl.pak", "/archives/a_ja.pak", "/archives/a_en.pak",
        "/archives/a_qq.pak", "/archives/a_staging.pak", "/archives/_.pak" };
    CHECK((art::LanguagesOnDisc("swapforce", east).text == V{ "en", "pl", "ru", "ja" }));

    // Giants: not in file names; all twelve whatever the list.
    const art::DiscLanguages japan = art::LanguagesOnDisc("ssa_wiiu", {});
    CHECK(japan.text == V{ "ja" } && japan.voice == V{ "ja" });

    art::DiscLanguages giants = art::LanguagesOnDisc("giants", {});
    CHECK(giants.text.size() == 12 && giants.text == giants.voice && giants.text[4] == "es-419");

    // Trap Team: the file names are the same on every disc; the languages are the entries of two kinds of archive.
    V names = { "/character/Init_Setup.bld", "/character/001_a.arc", "/character/000_b.arc", "/character/002_c.arc",
        "/permanent/global.bld", "/default.xex" };
    auto line = [](const char* folder, int number) {
        return std::string("c:/tfb/build/360/levels/champion_audio/whirlwind/") + folder + "vo_whirlwind_" +
               std::to_string(number) + ".wav/0x1234.wav.hz.wav.enc";
    };
    std::map<std::string, V> archives;
    auto tt = [&](const V& files) {
        return art::LanguagesOnDisc("trapteam", files, [&](const std::string& path) {
            auto it = archives.find(path);
            return it == archives.end() ? V{} : it->second;
        });
    };
    // English and German: the packs, the English lines outside any folder next to the German ones in "german/".
    archives = { { "character/init_setup.bld", { "ENGLISH.pak", "GERMAN.pak", "level.bld" } },
        { "character/000_b.arc", { line("", 1), line("german/", 1), line("german/", 2), line("", 2),
                                     "c:/tfb/build/360/models/x.png/0x1.png.igb.tex.igz" } } };
    CHECK((tt(names).text == V{ "en", "de" }) && (tt(names).voice == V{ "en", "de" }));
    // French and Dutch: the same file names; the few lines outside a folder do not make English.
    archives = { { "character/init_setup.bld", { "FRENCH.pak", "DUTCH.pak", "level.bld" } },
        { "character/000_b.arc", { line("", 3), line("french/", 1), line("dutch/", 1), line("dutch/", 2) } } };
    CHECK((tt(names).text == V{ "fr", "nl" }) && (tt(names).voice == V{ "fr", "nl" }));
    // The archives are read in the order of their paths: the first without a language folder is passed over.
    archives["character/000_b.arc"] = { "c:/tfb/build/360/models/x.png/0x1.png.igb.tex.igz" };
    archives["character/001_a.arc"] = { line("spanish/", 1), line("spanish_mexican/", 1), line("italian/", 1) };
    CHECK((tt(names).voice == V{ "es", "es-419", "it" }));
    // A disc with one language and no folder: the unmarked lines are its voices. Packs in global.bld when Init_Setup has none.
    archives = { { "character/init_setup.bld", { "level.bld" } }, { "permanent/global.bld", { "ENGLISH.pak" } },
        { "character/000_b.arc", { line("", 1) } } };
    CHECK((tt(names).text == V{ "en" }) && (tt(names).voice == V{ "en" }));
    // An unknown pack name is ignored; no pack at all, no archive reader, or an unknown game: unknown.
    archives = { { "character/init_setup.bld", { "KLINGON.pak", "pak", ".pak" } } };
    CHECK(tt(names).text.empty() && tt(names).voice.empty());
    CHECK(art::LanguagesOnDisc("trapteam", names).text.empty());
    archives = { { "character/init_setup.bld", { "FRENCH.pak" } } };
    CHECK((tt(names).text == V{ "fr" }) && tt(names).voice.empty()); // packs but no voice line seen
    CHECK(art::LanguagesOnDisc("trapteam", us).text.empty());

    CHECK(art::JoinLanguages({ "en", "fr" }) == "en,fr" && art::JoinLanguages({}).empty());
    CHECK((art::SplitLanguages("en,,fr,") == V{ "en", "fr" }) && art::SplitLanguages("").empty());
}

#ifdef ARKEYAN_ACCENTS_TEST
int TestAccentedRuntimePaths(const std::filesystem::path& scratch);
int AccentedRuntimeCase();

void WriteLogHeader() { LogHeader(RuntimeSettings{}); }
#endif

// [Wii] A .pkz package built here (no game data): two textures as the reader expects them (pkz.h), read alone and
// through SuperChargers Racing's manifest; with RACING_ISO set (its RVZ, read only), the disc's own logo and painting.
void PutPkzName(std::vector<uint8_t>& out, const std::string& name)
{
    const size_t at = out.size();
    PutBe32(out, at, 0x8000138E);
    PutBe32(out, at + 12, 92);
    out.resize(at + 16 + 92);
    memcpy(&out[at + 16 + 28], name.data(), name.size());
}

// The index's entry (the name, then the description: height, width, 1, format, the colour's size), then the resource
// (the name, then the pixels).
void PutPkzTexture(
    std::vector<uint8_t>& out, const std::string& name, uint32_t format, const std::vector<uint8_t>& pixels)
{
    PutPkzName(out, name);
    size_t at = out.size();
    PutBe32(out, at, 0x80000191);
    PutBe32(out, at + 12, 36);
    PutBe32(out, at + 16, 0x80000197);
    PutBe32(out, at + 28, 20);
    const uint32_t description[] = { 8, 8, 1, format, 32 };
    for (uint32_t i = 0; i < 5; i++)
        PutBe32(out, at + 32 + i * 4, description[i]);
    PutPkzName(out, name);
    at = out.size();
    PutBe32(out, at, 0x80000195);
    PutBe32(out, at + 12, uint32_t(pixels.size()));
    out.insert(out.end(), pixels.begin(), pixels.end());
}

// [3DS] A Racing 3DS package built here: little-endian chunks (a size at +8), the description { u16 width, u16 height,
// u8 levels, u8 format }, the pixels in the 3DS GPU's layout, rows bottom first; stored in zlib pieces of 0x1000 bytes,
// each cut with no last block (the second one in the middle of a stored block).
void TestCtrPkz(const std::filesystem::path& scratch)
{
    std::vector<uint8_t> tree(16);
    auto name = [&tree](const std::string& text) {
        const size_t at = tree.size();
        PutLe32(tree, at, 0x8000138E), PutLe32(tree, at + 8, 92);
        tree.resize(at + 16 + 92);
        memcpy(&tree[at + 16 + 28], text.data(), text.size());
    };
    std::vector<uint8_t> pixels(8 * 8 * 2); // RGB565: the first texel stored, the bottom left one, blue
    pixels[0] = 0x1F;
    auto texture = [&](const std::string& text) {
        name(text);
        size_t at = tree.size();
        PutLe32(tree, at, 0x80000191), PutLe32(tree, at + 8, 36), PutLe32(tree, at + 16, 0x80000197),
            PutLe32(tree, at + 24, 20);
        tree.resize(at + 52);
        tree[at + 32] = 8, tree[at + 34] = 8, tree[at + 36] = 1, tree[at + 37] = 3;
        name(text);
        at = tree.size();
        PutLe32(tree, at, 0x80000195), PutLe32(tree, at + 8, uint32_t(pixels.size()));
        tree.resize(at + 16);
        tree.insert(tree.end(), pixels.begin(), pixels.end());
    };
    texture("ICON_GameTitle_DA");
    texture("ICON_Portrait_Whirlwind_S1_Large_DA"); // the catalogue's Racing portrait of Whirlwind (toy 0)

    const size_t piece = 0x1000, half = tree.size() / 2;
    std::vector<uint8_t> package(piece);
    memcpy(package.data(), "\xB0\xB1\xBE\xBA", 4);
    PutLe32(package, 4, uint32_t(piece)), PutLe32(package, 0x18, uint32_t(tree.size())), PutLe32(package, 0x20, 2);
    PutLe32(package, 0x34, 0), PutLe32(package, 0x38, 1); // the output blocks' pieces, then the ends
    PutLe32(package, 0x3C, uint32_t(half)), PutLe32(package, 0x44, uint32_t(tree.size()));
    auto stored = [&](size_t from, size_t count, size_t claimed) {
        package.insert(package.end(),
            { 0x78, 0x01, 0x00, uint8_t(claimed), uint8_t(claimed >> 8), uint8_t(~claimed), uint8_t(~claimed >> 8) });
        package.insert(package.end(), tree.begin() + ptrdiff_t(from), tree.begin() + ptrdiff_t(from + count));
    };
    stored(0, half, half);
    package.resize(2 * piece, 0); // the first piece padded
    stored(half, tree.size() - half, tree.size() - half + 40); // the package ends inside the second piece's block
    art::Image picture;
    CHECK(art::PkzPicture(package, "ICON_GameTitle_DA", picture) && picture.width == 8 && picture.height == 8 &&
          picture.rgba[56] == 0xFFFF0000u && picture.rgba[0] == 0xFF000000u);
    std::vector<uint8_t> broken = package;
    PutLe32(broken, 0x44, uint32_t(tree.size() + 1)); // the ends no longer reach the unpacked size
    CHECK(!art::PkzPicture(broken, "ICON_GameTitle_DA", picture));

    // Through Racing 3DS's manifest (games/racing/racing_3ds/art.json).
    art::Disc disc{ [&](const std::string& path) -> uint64_t {
                       return path == "Data/FrontScreen.pkz" ? package.size() : 0;
                   },
        [&](const std::string& path, uint64_t offset, size_t size, uint8_t* out) {
            if (path != "Data/FrontScreen.pkz" || offset + size > package.size())
                return false;
            memcpy(out, package.data() + offset, size);
            return true;
        },
        {} };
    art::Image logo;
    CHECK(art::ReadLogo("racing_3ds", disc, logo) && logo.rgba[56] == 0xFFFF0000u);
    // Its portraits by toy type (the collection's last resort): Whirlwind's as 0.png, nothing for the logo.
    const std::filesystem::path portraits = scratch / "racing_3ds-portraits";
    SetVariable("ARKEYAN_PORTRAITS", datadir::Text(portraits));
    CHECK(art::Extract("racing_3ds", disc, {}, art::Portraits).portraits == 1 &&
          std::filesystem::exists(portraits / "0.png"));
    SDL_unsetenv_unsafe("ARKEYAN_PORTRAITS");
    std::filesystem::remove_all(portraits);
}

void TestPkz(const std::filesystem::path& scratch)
{
    // 8x8 CMPR, white (both colours 0xFFFF), then an I8 alpha of 0x40.
    std::vector<uint8_t> white;
    for (int block = 0; block < 4; block++)
        white.insert(white.end(), { 0xFF, 0xFF, 0xFF, 0xFF, 0, 0, 0, 0 });
    std::vector<uint8_t> withAlpha = white;
    withAlpha.resize(white.size() + 64, 0x40);
    std::vector<uint8_t> package(16); // the package's own header
    PutPkzTexture(package, "ICON_GameTitle_DA", 4, withAlpha);
    PutPkzTexture(package, "FrontscreenBackground_D[Mid]", 3, white);
    PutPkzTexture(package, "Cut", 4, white); // its alpha is missing
    PutPkzTexture(package, "Unknown", 7, withAlpha);
    art::Image picture;
    CHECK(art::PkzPicture(package, "ICON_GameTitle_DA", picture) && picture.width == 8 && picture.height == 8 &&
          picture.rgba[0] == 0x40FFFFFFu && picture.rgba[63] == 0x40FFFFFFu);
    CHECK(art::PkzPicture(package, "FrontscreenBackground_D[Mid]", picture) && picture.rgba[9] == 0xFFFFFFFFu);
    CHECK(!art::PkzPicture(package, "Cut", picture));
    CHECK(!art::PkzPicture(package, "Unknown", picture));
    CHECK(!art::PkzPicture(package, "ICON_GameTitle", picture)); // a name's start is not the name
    CHECK(!art::PkzPicture({ package.begin(), package.begin() + 200 }, "ICON_GameTitle_DA", picture)); // no pixels

    // Through the manifest (games/racing/racing/art.json): the logo, and the scenes written into `scratch` (the one present).
    std::vector<uint8_t> common(16);
    PutPkzTexture(common, "MENU_LoadingRace_BoneyPit_D", 3, white);
    std::map<std::string, const std::vector<uint8_t>*> files = { { "files/Data/FrontScreen.pkz", &package },
        { "files/Data/Common.pkz", &common } };
    art::Disc disc{ [&](const std::string& path) -> uint64_t {
                       auto found = files.find(path);
                       return found != files.end() ? found->second->size() : 0;
                   },
        [&](const std::string& path, uint64_t offset, size_t size, uint8_t* out) {
            auto found = files.find(path);
            if (found == files.end() || offset + size > found->second->size())
                return false;
            memcpy(out, found->second->data() + offset, size);
            return true;
        },
        {} };
    art::Image logo;
    CHECK(art::ReadLogo("racing", disc, logo) && logo.rgba[0] == 0x40FFFFFFu);
    const std::filesystem::path scenes = scratch / "racing-scenes";
    CHECK(art::WriteScenes("racing", disc, scenes) == std::vector<std::string>{ "MENU_LoadingRace_BoneyPit_D" } &&
          std::filesystem::exists(scenes / "MENU_LoadingRace_BoneyPit_D.png"));
    CHECK(art::WriteScenes("ssa", disc, scenes).empty()); // none of its streams on this disc
    std::filesystem::remove_all(scenes);

    // The portraits the catalogue names for Racing, under their disc names; one it does not name is left out.
    PutPkzTexture(package, "ICON_Portrait_Whirlwind_S1_Large_DA", 3, white);
    PutPkzTexture(package, "ICON_Portrait_Whirlwind_EE_Large_DA", 4, withAlpha);
    PutPkzTexture(package, "ICON_Portrait_Nobody_DA", 3, white);
    const std::filesystem::path portraits = scratch / "racing-portraits";
    SetVariable("ARKEYAN_PORTRAITS", datadir::Text(portraits));
    CHECK(art::Extract("racing", disc, {}, art::Portraits).portraits == 2 &&
          std::filesystem::exists(portraits / "ICON_Portrait_Whirlwind_S1_Large_DA.png") &&
          std::filesystem::exists(portraits / "ICON_Portrait_Whirlwind_EE_Large_DA.png") &&
          !std::filesystem::exists(portraits / "ICON_Portrait_Nobody_DA.png"));
    SDL_unsetenv_unsafe("ARKEYAN_PORTRAITS");
    std::filesystem::remove_all(portraits);

    if (const char* iso = getenv("RACING_ISO"); iso != nullptr && *iso) // NOLINT(concurrency-mt-unsafe)
    {
        DiscFileSystem racing;
        art::Image real;
        CHECK(racing.Open(iso) && art::ReadLogo("racing", art::ReadFrom(racing), real) && real.width >= 256 &&
              real.height >= 128 && real.rgba[0] >> 24 == 0);
        CHECK(art::WriteScenes("racing", art::ReadFrom(racing), scenes).size() == art::SceneNames("racing").size());
        std::filesystem::remove_all(scenes);
        // Every portrait the catalogue names for Racing is on its disc.
        SetVariable("ARKEYAN_PORTRAITS", datadir::Text(portraits));
        const collection::Game* game = collection::Catalogue::Get().FindGame("racing");
        std::set<std::string> names;
        for (const auto& [key, name] : game != nullptr ? game->portraits : std::map<uint32_t, std::string>{})
            names.insert(name);
        CHECK(!names.empty() &&
              art::Extract("racing", art::ReadFrom(racing), {}, art::Portraits).portraits == int(names.size()));
        SDL_unsetenv_unsafe("ARKEYAN_PORTRAITS");
        std::filesystem::remove_all(portraits);
    }
}

// The title screen's logo as Imaginators has it (the manifest's "title_cut"): in a burst of white light, the letters' 3D
// sides as bright as it.
static void TestTitleCut()
{
    constexpr uint32_t Black = 0xFF000000, White = 0xFFFFFFFF, Letter = 0xFF801008, Side = 0xFFE0B090,
                       Pale = 0xFFEFE0DB;
    art::Image burst{ 200, 100, {} };
    for (uint32_t y = 0; y < burst.height; y++)
        for (uint32_t x = 0; x < burst.width; x++)
        {
            const bool letter = y >= 36 && y < 64 && ((x >= 80 && x < 95) || (x >= 105 && x < 120)),
                       side = y >= 36 && y < 64 && x >= 120 && x < 130;
            const bool light = x >= 50 && x < 150 && y >= 10 && y < 90, ray = y == 50 || y == 51;
            burst.rgba.push_back(letter ? Letter : side ? (y < 50 ? Side : Pale) : light || ray ? White : Black);
        }
    const art::Image cut = art::TitleCut(burst);
    // The letters, the gap between them, the side and the 6-pixel outline: 50 by 28, then 12 more each way.
    CHECK(cut.width >= 60 && cut.width <= 64 && cut.height >= 38 && cut.height <= 42);
    if (cut.rgba.empty())
        return;
    auto at = [&](uint32_t x, uint32_t y) { return cut.rgba[size_t(y) * cut.width + x]; };
    const uint32_t middle = cut.height / 2, start = (cut.width - 50) / 2;
    CHECK(at(start + 7, middle) == Letter && at(start + 45, middle - 5) == Side);
    CHECK(at(start + 45, middle + 9) == Pale); // the side fades to almost the light's colour
    CHECK(at(start + 20, middle) == White && at(start - 3, middle) == White);
    CHECK(at(0, 0) >> 24 < 0x10);
    // Two letters far apart: the outline runs straight over the gap instead of dipping into it.
    art::Image apart{ 200, 100, {} };
    for (uint32_t y = 0; y < apart.height; y++)
        for (uint32_t x = 0; x < apart.width; x++)
        {
            const bool letter = y >= 36 && y < 64 && ((x >= 70 && x < 85) || (x >= 115 && x < 130));
            const bool light = x >= 50 && x < 150 && y >= 10 && y < 90;
            apart.rgba.push_back(letter ? Letter : light ? White : Black);
        }
    const art::Image line = art::TitleCut(apart);
    auto top = [&](uint32_t x) {
        uint32_t y = 0;
        while (y < line.height && line.rgba[size_t(y) * line.width + x] >> 24 < 0x80)
            y++;
        return y;
    };
    CHECK(line.width > 60 && top(line.width / 2) <= top(line.width / 2 - 22) + 2);
    CHECK(art::TitleCut(art::Image{ 2, 1, { Black, Black } }).rgba.empty());
}

int main(int argc, char** argv)
{
#ifdef ARKEYAN_ACCENTS_TEST
    if (argc > 1 && strcmp(argv[1], "--accents-case") == 0)
        return AccentedRuntimeCase();
#endif
    bool keep = argc > 1 && strcmp(argv[1], "--keep") == 0;
    TestTiling();
    TestDxt();
    TestArgbAndL8();
    TestWithoutGlow();
    TestWithoutBackdrop();
    TestCtrTextures();
    TestTitleCut();
    TestAlchemy();
    if (const char* arc = getenv("TRAPTEAM_ARC"); arc != nullptr && *arc) // NOLINT(concurrency-mt-unsafe)
        TestRealIga(arc);
    TestLux();
    TestIco();
    TestDiscLanguages();

    // A disc whose directory claims 1 TB for every file: refused before allocating (std::bad_alloc ended the launcher).
    art::Disc huge{ [](const std::string&) -> uint64_t { return 1ull << 40; },
        [](const std::string&, uint64_t, size_t, uint8_t*) { return false; }, {} };
    art::Image noLogo;
    CHECK(!art::ReadLogo("ssa", huge, noLogo));

    // Scratch data folder: ARKEYAN_DATA if set (the harness sets one), else a temporary one.
    std::filesystem::path scratch;
    bool temporary = false;
    if (const char* data = getenv("ARKEYAN_DATA")) // NOLINT(concurrency-mt-unsafe)
        scratch = datadir::FromText(data);
    else
    {
        temporary = true;
        // Named per run: two checkouts' runs at once must not share it.
        scratch = std::filesystem::temp_directory_path() /
                  ("ArkeyanArtTest-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        SetVariable("ARKEYAN_DATA", datadir::Text(scratch));
    }
    std::filesystem::create_directories(scratch);
#ifdef ARKEYAN_ACCENTS_TEST
    g_failures += TestAccentedRuntimePaths(scratch);
    for (const auto* name : { u8"données-é", u8"データ" })
    {
        auto folder = scratch / "accented-portraits" / std::filesystem::path(name);
        TestPortraitRule(folder);
        std::filesystem::remove_all(folder);
        CHECK(!std::filesystem::exists(folder));
    }
#endif
    TestPortraitRule(scratch);
    TestHalvesAlone(scratch);
    TestPkz(scratch);
    TestCtrPkz(scratch);
    TestCtrTitleIcon();
    // Each disc in a data folder of its own: the picture rule takes a toy's art from any game whose disc was read
    // (icons.h), and these checks count what one disc gives.
    struct DiscCase
    {
        const char* game;
        const char* variable;
        int portraits, icons;
    };
    for (const DiscCase& one : { DiscCase{ "ssa", "SSA_ISO", 70, 11 }, DiscCase{ "giants", "GIANTS_ISO", 123, 12 },
             DiscCase{ "swapforce", "SWAPFORCE_ISO", 208, 16 }, DiscCase{ "trapteam", "TRAPTEAM_ISO", 347, 0 },
             DiscCase{ "superchargers", "SUPERCHARGERS_ISO", 469, 17 },
             DiscCase{ "imaginators", "IMAGINATORS_ISO", 565, 22 },
             DiscCase{ "imaginators_wiiu", "IMAGINATORS_WIIU_TITLE", 565, 22 }, // a title's decrypted folder
             DiscCase{ "swapforce_wiiu", "SWAPFORCE_WIIU_TITLE", 208, 16 },
             DiscCase{ "ssa_wiiu", "SSA_WIIU_TITLE", 37, 11 },
             DiscCase{ "trapteam_wiiu", "TRAPTEAM_WIIU_TITLE", 347, 0 } })
        if (const char* found = getenv(one.variable); found != nullptr && *found) // NOLINT(concurrency-mt-unsafe)
        {
            const std::string iso = found; // setenv below may move the environment getenv pointed into
            SetVariable("ARKEYAN_DATA", datadir::Text(scratch / one.game));
            collection::ForgetPictureFolders();
            TestDisc(one.game, iso.c_str(), one.portraits, one.icons);
        }
    SetVariable("ARKEYAN_DATA", datadir::Text(scratch));
    collection::ForgetPictureFolders();
    if (keep)
        printf("kept in %s\n", datadir::Text(scratch).c_str());
    else if (temporary)
        std::filesystem::remove_all(scratch);
    printf("art test: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
