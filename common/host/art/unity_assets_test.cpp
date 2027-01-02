// ArkeyanUnityAssetsTest: a Unity game's data (unity_assets.h) on synthetic files: a zip, a serialized file with a texture
// and a sound, PVRTC blocks. With CLOUDPATROL_OBB set (read only), Cloud Patrol's logo, sky and title theme are found in it
// as games/cloud-patrol/cloudpatrol/art.json names them; nothing is written.
//   ./ArkeyanUnityAssetsTest
#include "host/art/unity_assets.h"
#include <cstdio>
#include <cstdlib>
#include <algorithm>
#include <fstream>
#include <memory>
#include <string>
#include <tuple>
#include <vector>

namespace
{
    int g_failures = 0;
#define CHECK(condition)                                                                                               \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(condition))                                                                                              \
        {                                                                                                              \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition);                                       \
            g_failures++;                                                                                              \
        }                                                                                                              \
    } while (false)

    using Bytes = std::vector<uint8_t>;

    void Le(Bytes& out, uint32_t v, int bytes = 4)
    {
        for (int i = 0; i < bytes; i++)
            out.push_back(uint8_t(v >> (8 * i)));
    }
    void Be(Bytes& out, uint32_t v)
    {
        for (int i = 3; i >= 0; i--)
            out.push_back(uint8_t(v >> (8 * i)));
    }
    void Text(Bytes& out, const std::string& text, bool terminated)
    {
        out.insert(out.end(), text.begin(), text.end());
        if (terminated)
            out.push_back(0);
    }
    void Name(Bytes& out, const std::string& name) // a serialized string: length, bytes, padding to 4
    {
        Le(out, uint32_t(name.size()));
        Text(out, name, false);
        while (out.size() % 4 != 0)
            out.push_back(0);
    }

    // A zip of `files`; the deflated ones as one stored deflate block (what a raw inflater reads like any other).
    Bytes Zip(const std::vector<std::pair<std::string, Bytes>>& files, bool deflate)
    {
        Bytes out, directory;
        for (const auto& [name, data] : files)
        {
            Bytes packed;
            if (deflate)
            {
                packed.push_back(1); // the last block, stored
                Le(packed, uint32_t(data.size()), 2);
                Le(packed, uint32_t(~data.size()) & 0xFFFF, 2);
            }
            packed.insert(packed.end(), data.begin(), data.end());
            const uint32_t at = uint32_t(out.size());
            Le(out, 0x04034b50);
            Le(out, 20, 2), Le(out, 0, 2), Le(out, deflate ? 8 : 0, 2), Le(out, 0), Le(out, 0);
            Le(out, uint32_t(packed.size())), Le(out, uint32_t(data.size()));
            Le(out, uint32_t(name.size()), 2), Le(out, 0, 2);
            Text(out, name, false);
            out.insert(out.end(), packed.begin(), packed.end());
            Le(directory, 0x02014b50);
            Le(directory, 20, 2), Le(directory, 20, 2), Le(directory, 0, 2), Le(directory, deflate ? 8 : 0, 2);
            Le(directory, 0), Le(directory, 0), Le(directory, uint32_t(packed.size())),
                Le(directory, uint32_t(data.size()));
            Le(directory, uint32_t(name.size()), 2), Le(directory, 0, 2), Le(directory, 0, 2), Le(directory, 0, 2);
            Le(directory, 0, 2), Le(directory, 0), Le(directory, at);
            Text(directory, name, false);
        }
        const uint32_t start = uint32_t(out.size());
        out.insert(out.end(), directory.begin(), directory.end());
        Le(out, 0x06054b50), Le(out, 0), Le(out, uint32_t(files.size()), 2), Le(out, uint32_t(files.size()), 2);
        Le(out, uint32_t(directory.size())), Le(out, start), Le(out, 0, 2);
        return out;
    }

    art::Disc Open(const Bytes& zip)
    {
        auto copy = std::make_shared<Bytes>(zip);
        return art::unity::ZipDisc(
            [copy](uint64_t offset, size_t size, uint8_t* out) {
                if (offset > copy->size() || size > copy->size() - offset)
                    return false;
                std::copy_n(copy->begin() + std::ptrdiff_t(offset), size, out);
                return true;
            },
            copy->size());
    }

    // A format 9 serialized file holding a 2x2 RGBA4444 texture "Tex" and an MPEG sound "Song".
    Bytes Serialized()
    {
        Bytes meta;
        Text(meta, "4.3.3f1", true);
        Le(meta, 11); // the platform
        Le(meta, 1); // one type: a node with no child
        Le(meta, 28);
        Text(meta, "Texture2D", true), Text(meta, "Base", true);
        for (uint32_t v : { uint32_t(-1), 0u, 0u, 1u, 0u, 0u })
            Le(meta, v);
        Le(meta, 0); // reserved
        Bytes texture, sound;
        Name(texture, "Tex");
        for (uint32_t v : { 2u, 2u, 8u, 13u, 0u })
            Le(texture, v);
        for (int i = 0; i < 8; i++) // the image count, dimension, sampler, lightmap and colour space
            Le(texture, 0);
        Le(texture, 8);
        for (uint32_t pixel :
            { 0xF00Fu, 0x0F0Fu, 0x00FFu, 0xFFF0u }) // red, green (bottom row); blue, white clear (top)
            Le(texture, pixel, 2);
        Name(sound, "Song");
        for (uint32_t v : { 2u, 13u, 0u, 1u, 3u })
            Le(sound, v);
        Text(sound, "mp3", false);
        Le(meta, 2);
        const uint32_t soundAt = uint32_t((texture.size() + 7) & ~size_t(7));
        for (auto [at, size, classId] :
            { std::tuple{ 0u, uint32_t(texture.size()), 28u }, std::tuple{ soundAt, uint32_t(sound.size()), 83u } })
        {
            Le(meta, at == 0 ? 1 : 2), Le(meta, at), Le(meta, size), Le(meta, 0), Le(meta, classId, 2), Le(meta, 0, 2);
        }
        const uint32_t dataOffset = uint32_t((20 + meta.size() + 15) & ~size_t(15));
        Bytes file;
        Be(file, uint32_t(meta.size())), Be(file, dataOffset + soundAt + uint32_t(sound.size())), Be(file, 9);
        Be(file, dataOffset), Le(file, 0);
        file.insert(file.end(), meta.begin(), meta.end());
        file.resize(dataOffset);
        file.insert(file.end(), texture.begin(), texture.end());
        file.resize(dataOffset + soundAt);
        file.insert(file.end(), sound.begin(), sound.end());
        return file;
    }

    void Synthetic()
    {
        for (bool deflate : { false, true })
        {
            const Bytes file = Serialized();
            const Bytes first(file.begin(), file.begin() + 40), rest(file.begin() + 40, file.end());
            const art::Disc disc =
                Open(Zip({ { "data/one", file }, { "data/two.split0", first }, { "data/two.split1", rest } }, deflate));
            CHECK(disc.size("data/one") == file.size());
            CHECK(art::unity::ReadFile(disc, "data/one") == file);
            CHECK(art::unity::ReadFile(disc, "data/two") == file); // its parts joined
            CHECK(art::unity::ReadFile(disc, "data/none").empty());
            bool little = false;
            CHECK(art::unity::Objects(file, little).size() == 2 && little);
            art::Image image;
            CHECK(art::unity::Picture(disc, "data/two", "Tex", image));
            CHECK(image.width == 2 && image.height == 2 && image.rgba.size() == 4);
            if (image.rgba.size() == 4)
            {
                CHECK(image.rgba[0] == 0xFFFF0000u); // blue, the top row first
                CHECK(image.rgba[1] == 0x00FFFFFFu); // white, clear
                CHECK(image.rgba[2] == 0xFF0000FFu); // red
                CHECK(image.rgba[3] == 0xFF00FF00u); // green
            }
            CHECK(!art::unity::Picture(disc, "data/one", "Other", image));
            const auto sound = art::unity::FindSound(disc, "data/one", "Song");
            CHECK(sound && sound->type == 13 && sound->bytes == Bytes({ 'm', 'p', '3' }));
            CHECK(!art::unity::FindSound(disc, "data/one", "Tex")); // a texture, not a sound
        }
        CHECK(Open(Bytes(100, 0)).size("data/one") == 0); // not a zip
        Bytes damaged = Serialized();
        damaged.resize(damaged.size() - 1);
        bool little = false;
        CHECK(art::unity::Objects(damaged, little).empty()); // its length is not the header's
    }

    void Pvrtc()
    {
        // Four blocks with colour A opaque red and colour B opaque blue: modulation 0 gives A, 3 gives B, everywhere.
        for (uint32_t modulation : { 0u, 0xFFFFFFFFu })
        {
            Bytes blocks;
            for (int i = 0; i < 4; i++)
                Le(blocks, modulation), Le(blocks, (0x8000u | 0x7C00u) | (0x8000u | 0x001Fu) << 16);
            const std::vector<uint8_t> rgba = art::unity::DecodePvrtc4(blocks.data(), blocks.size(), 8, 8);
            CHECK(rgba.size() == 8 * 8 * 4);
            bool all = rgba.size() == 8 * 8 * 4;
            for (size_t i = 0; all && i < rgba.size(); i += 4)
                all = modulation == 0 ? (rgba[i] == 255 && rgba[i + 1] == 0 && rgba[i + 2] == 0 && rgba[i + 3] == 255)
                                      : (rgba[i] == 0 && rgba[i + 1] == 0 && rgba[i + 2] == 255 && rgba[i + 3] == 255);
            CHECK(all);
        }
        CHECK(art::unity::DecodePvrtc4(nullptr, 0, 8, 8).empty());
        Bytes some(64);
        CHECK(art::unity::DecodePvrtc4(some.data(), some.size(), 8, 4).empty()); // not square
    }

    void CloudPatrol(const char* obb)
    {
        std::ifstream in(obb, std::ios::binary);
        CHECK(bool(in));
        in.seekg(0, std::ios::end);
        const uint64_t size = uint64_t(in.tellg());
        auto file = std::make_shared<std::ifstream>(std::move(in));
        const art::Disc disc = art::unity::ZipDisc(
            [file](uint64_t offset, size_t count, uint8_t* out) {
                file->clear();
                file->seekg(std::streamoff(offset));
                return bool(file->read(reinterpret_cast<char*>(out), std::streamsize(count)));
            },
            size);
        art::Image logo, sky;
        CHECK(art::unity::Picture(
            disc, "assets/bin/Data/714689294234e448f8a78cd61409f04c", "SkylandersLogo_Green_Med", logo));
        CHECK(logo.width == 1024 && logo.height == 1024);
        CHECK(art::unity::Picture(disc, "assets/bin/Data/sharedassets76.assets", "Sky-Cloudy", sky));
        CHECK(sky.width == 1024 && sky.height == 512);
        const auto theme =
            art::unity::FindSound(disc, "assets/bin/Data/sharedassets76.assets", "MU_AMB_PirateHunters_Title_01");
        CHECK(theme && theme->type == 13 && theme->bytes.size() > 10000);
        printf("Cloud Patrol: logo %ux%u, sky %ux%u, theme %zu bytes\n", logo.width, logo.height, sky.width, sky.height,
            theme ? theme->bytes.size() : size_t(0));
    }
}

int main()
{
    Synthetic();
    Pvrtc();
    if (const char* obb = std::getenv("CLOUDPATROL_OBB"); obb != nullptr && *obb != 0)
        CloudPatrol(obb);
    printf(g_failures == 0 ? "OK\n" : "%d failure(s)\n", g_failures);
    return g_failures == 0 ? 0 : 1;
}
