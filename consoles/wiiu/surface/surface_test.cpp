// The console GPU's surfaces: sizes, tiling, formats, and the texture cache on a stand-in for gpu/ (no game data).
#include "gpu/draw.h"
#include "host/texture_pack.h"
#include "host/atlas_glyphs.h"
#include "wiiu/gx2/state.h"
#include "wiiu/surface/formats.h"
#include "wiiu/surface/surface.h"
#include "wiiu/surface/texture_cache.h"
#include "wiiu/guest.h"
#include "write_watch.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <vector>

using namespace wiiu::surface;

namespace
{
    int g_failures = 0;
#define CHECK(...)                                                                                                     \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(__VA_ARGS__))                                                                                            \
        {                                                                                                              \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #__VA_ARGS__);                                          \
            g_failures++;                                                                                              \
        }                                                                                                              \
    } while (0)
}

// The host's GPU, as far as the cache uses it: textures are the bytes uploaded to them.
struct gpu::Texture
{
    gpu::TextureDesc desc;
    std::map<std::pair<uint32_t, uint32_t>, std::vector<uint8_t>> levels; // by level and slice
    uint32_t uploads = 0, copies = 0;
    const gpu::Texture* copiedFrom = nullptr;
};
namespace
{
    // Owned here: the cache keeps its textures to the end of the program, as in a game.
    std::map<gpu::Texture*, std::unique_ptr<gpu::Texture>> g_liveTextures;
}
gpu::Texture* gpu::CreateTexture(const TextureDesc& desc)
{
    auto texture = std::make_unique<Texture>();
    texture->desc = desc;
    Texture* key = texture.get();
    g_liveTextures[key] = std::move(texture);
    return key;
}
void gpu::DestroyTexture(Texture* texture) { g_liveTextures.erase(texture); }
const gpu::TextureDesc& gpu::Desc(const Texture* texture) { return texture->desc; }
void gpu::UploadTextureAsync(
    // NOLINTNEXTLINE(performance-unnecessary-value-param)
    Texture* texture, uint32_t mipLevel, uint32_t arraySlice, std::function<void(uint8_t*, uint32_t)> fill)
{
    const uint32_t block = RenderFormatBlockWidth(texture->desc.format), bytes = RenderFormatSize(texture->desc.format);
    const uint32_t columns = (std::max(texture->desc.width >> mipLevel, 1u) + block - 1) / block;
    const uint32_t rows = (std::max(texture->desc.height >> mipLevel, 1u) + block - 1) / block;
    std::vector<uint8_t>& data = texture->levels[{ mipLevel, arraySlice }];
    data.resize(size_t(columns) * bytes * rows);
    fill(data.data(), columns * bytes);
    texture->uploads++;
}
void gpu::ClearColor(Texture*, const float*, const plume::RenderRect*) {}
void gpu::ClearDepthStencil(Texture*, bool, bool, float, uint8_t, const plume::RenderRect*) {}
gpu::Settings gpu::g_settings;
void gpu::CopyTexture(Texture* destination, uint32_t, uint32_t, Texture* source, const plume::RenderRect&, uint32_t)
{
    destination->copies++;
    destination->copiedFrom = source;
}
void gpu::ResolveDepth(Texture* destination, uint32_t, uint32_t, Texture* source, const plume::RenderRect&)
{
    destination->copiedFrom = source;
}
bool gpu::ReadbackTexture(const Texture*, std::vector<uint32_t>&, uint32_t&, uint32_t&, bool, uint32_t)
{
    return false;
}

// One atlas of button pictures, 24 x 24, redrawn as the style's number.
namespace
{
    uint32_t g_style = 1;
}
bool wii::glyphs::Candidate(uint32_t width, uint32_t height) { return width == 24 && height == 24; }
uint32_t wii::glyphs::Generation() { return g_style; }
bool wii::glyphs::Redraw(uint64_t, uint32_t width, uint32_t height, uint8_t* rgba)
{
    memset(rgba, int(g_style), size_t(width) * height * 4);
    return g_style != 3;
}

// No texture pack.
bool texpack::Active() { return false; }
uint64_t texpack::ContentHash(uint32_t, uint32_t, uint32_t, const void*, size_t) { return 0; }
const texpack::Replacement* texpack::Find(uint64_t) { return nullptr; }
void texpack::NoteLookup(bool) {}
bool texpack::ShouldDump(uint64_t) { return false; }
void texpack::Dump(uint64_t, dds::Format, uint32_t, uint32_t, std::vector<uint8_t>&&) {}
bool texpack::ReadLevel(const Replacement&, uint32_t, std::vector<uint8_t>&) { return false; }
dds::LevelSize dds::SizeOfLevel(Format, uint32_t, uint32_t, uint32_t) { return {}; }

namespace
{
    Surface Make(uint32_t dim, uint32_t width, uint32_t height, uint32_t depth, uint32_t mips, uint32_t format,
        uint32_t mode, uint32_t use = UseTexture, uint32_t swizzle = 0)
    {
        Surface surface{};
        surface.dim = dim;
        surface.width = width;
        surface.height = height;
        surface.depth = depth;
        surface.mipLevels = mips;
        surface.format = format;
        surface.use = use;
        surface.tileMode = mode;
        surface.swizzle = swizzle;
        Calculate(surface);
        return surface;
    }

    void TestSizes()
    {
        Surface s = Make(Dim2D, 512, 512, 1, 8, 0x31, TileDefault);
        CHECK(s.tileMode == Tile2DThin1 && s.imageSize == 131072 && s.mipmapSize == 45056 && s.pitch == 128);
        CHECK(s.alignment == 4096 && s.mipOffset[0] == 131072 && s.mipOffset[1] == 32768 && s.mipOffset[2] == 40960);
        CHECK(s.swizzle >> 16 == 3); // level 3, 16 x 16 blocks, is the first in micro tiles
        s = Make(Dim2D, 1024, 1024, 1, 9, 0x35, TileDefault);
        CHECK(s.imageSize + s.mipmapSize == 1400832 && s.alignment == 8192);
        s = Make(Dim2D, 88, 88, 1, 1, 0x33, Tile1DThin);
        CHECK(s.imageSize == 9216 && s.pitch == 24 && s.alignment == 256 && s.mipmapSize == 0);
        s = Make(DimCube, 128, 128, 6, 8, 0x31, TileDefault);
        CHECK(s.imageSize + s.mipmapSize == 90112);
        s = Make(DimCube, 1024, 1024, 6, 11, 0x31, TileDefault);
        CHECK(s.imageSize + s.mipmapSize == 4562944);
        s = Make(Dim2D, 1280, 720, 1, 1, 0x1A, TileDefault, UseTexture | UseColorBuffer);
        CHECK(s.imageSize == 1280 * 720 * 4 && s.pitch == 1280 && s.alignment == 2048);
        s = Make(Dim2D, 854, 480, 1, 1, 0x1A, TileDefault, UseTexture | UseColorBuffer);
        CHECK(s.pitch == 864 && s.imageSize == 864 * 480 * 4);
        s = Make(Dim2D, 100, 30, 1, 1, 0x01, TileLinearAligned);
        CHECK(s.pitch == 256 && s.imageSize == 256 * 30 && s.alignment == 256);
        s = Make(Dim2D, 100, 30, 1, 1, 0x1A, TileLinearSpecial);
        CHECK(s.pitch == 100 && s.imageSize == 100 * 30 * 4);
        s = Make(Dim2D, 100, 30, 1, 1, 0x01, Tile2DThin1);
        CHECK(s.pitch == 128 && s.imageSize == 128 * 32 && s.alignment == 2048);
        s = Make(Dim3D, 32, 32, 32, 1, 0x1A, TileDefault);
        CHECK(s.tileMode == Tile2DThick && s.imageSize == 32 * 32 * 32 * 4);
        // The first micro-tiled level leaves room for the swizzle that the mipmaps' address carries.
        const Surface plain = Make(Dim2D, 512, 512, 1, 8, 0x31, TileDefault);
        s = Make(Dim2D, 512, 512, 1, 8, 0x31, TileDefault, UseTexture, 3 << 8);
        CHECK(s.mipOffset[1] == plain.mipOffset[1] && s.mipOffset[2] == plain.mipOffset[2] + 0x300);
        CHECK(s.mipmapSize == plain.mipmapSize + 0x300);
    }

    void TestTiling()
    {
        // A macro tile of 32-bit texels is 32 x 16: its micro tiles of 256 bytes go to 8 pairs of pipe and bank.
        const Surface s = Make(Dim2D, 64, 32, 1, 1, 0x1A, Tile2DThin1);
        const Level level = LevelLayout(s, 0);
        std::vector<uint32_t> stored(level.bytes / 4), rows(size_t(64) * 32);
        for (uint32_t i = 0; i < stored.size(); i++)
            stored[i] = i * 4;
        Untile(level, 0, reinterpret_cast<const uint8_t*>(stored.data()), reinterpret_cast<uint8_t*>(rows.data()), 256);
        auto at = [&rows](uint32_t x, uint32_t y) { return rows[size_t(y) * 64 + x]; };
        CHECK(at(0, 0) == 0 && at(3, 0) == 12 && at(0, 1) == 16 && at(4, 0) == 32 && at(0, 2) == 64 && at(7, 7) == 252);
        CHECK(at(8, 0) == 0x300 && at(16, 0) == 0x400 && at(24, 0) == 0x700 && at(0, 8) == 0x100);
        CHECK(at(32, 0) == 0x800 && at(0, 16) == 0x1400);

        // Every mode and size there and back; nothing written outside the level.
        const uint32_t formats[] = { 0x01, 0x07, 0x1A, 0x1F, 0x23, 0x31, 0x33 };
        const uint32_t modes[] = { TileLinearAligned, Tile1DThin, Tile1DThick, Tile2DThin1, Tile2DThin2, Tile2DThin4,
            Tile2DThick, Tile3DThin1, Tile3DThick, TileLinearSpecial };
        const uint32_t sizes[][2] = { { 128, 64 }, { 100, 52 }, { 4, 4 }, { 257, 33 } };
        for (uint32_t format : formats)
            for (uint32_t mode : modes)
                for (const auto& size : sizes)
                    for (uint32_t use : { uint32_t(UseTexture), uint32_t(UseTexture | UseDepthBuffer) })
                    {
                        const uint32_t depth = mode == Tile2DThin1 || Tile2DThick == mode ? 6 : 5;
                        const Surface surface =
                            Make(Dim2DArray, size[0], size[1], depth, 3, format, mode, use, (size[0] & 7) << 8);
                        for (uint32_t index = 0; index < 3; index++)
                        {
                            const Level layout = LevelLayout(surface, index);
                            const size_t pitch = size_t(layout.width) * layout.elementBytes;
                            std::vector<uint8_t> tiled(size_t(layout.bytes) + 64, 0xEE);
                            std::vector<std::vector<uint8_t>> slices(depth);
                            uint32_t value = 1;
                            for (uint32_t slice = 0; slice < depth; slice++)
                            {
                                slices[slice].resize(pitch * layout.height);
                                for (uint8_t& byte : slices[slice])
                                    byte = uint8_t((value = value * 1664525 + 1013904223) >> 24);
                                Tile(layout, slice, tiled.data(), slices[slice].data(), pitch);
                            }
                            bool same = std::all_of(tiled.end() - 64, tiled.end(), [](uint8_t b) { return b == 0xEE; });
                            std::vector<uint8_t> back(pitch * layout.height);
                            for (uint32_t slice = 0; slice < depth; slice++)
                            {
                                Untile(layout, slice, tiled.data(), back.data(), pitch);
                                same = same && back == slices[slice];
                            }
                            if (!same)
                            {
                                fprintf(stderr, "round trip: format %X, mode %u, %ux%u, level %u, use %u\n", format,
                                    mode, size[0], size[1], index, use);
                                g_failures++;
                            }
                        }
                    }
    }

    void TestFormats()
    {
        uint32_t rgba = 0;
        const uint8_t red565[2] = { 0x1F, 0x00 }, blue565[2] = { 0x00, 0xF8 };
        ConvertRow(0x08, red565, reinterpret_cast<uint8_t*>(&rgba), 1);
        CHECK(rgba == 0xFF0000FF);
        ConvertRow(0x08, blue565, reinterpret_cast<uint8_t*>(&rgba), 1);
        CHECK(rgba == 0xFFFF0000);
        const uint8_t red4444[2] = { 0x0F, 0xF0 };
        ConvertRow(0x0B, red4444, reinterpret_cast<uint8_t*>(&rgba), 1);
        CHECK(rgba == 0xFF0000FF);
        const uint8_t one[4] = { 0x3F, 0x80, 0, 0 };
        float value = 0;
        ConvertRow(0x80E, one, reinterpret_cast<uint8_t*>(&value), 1);
        CHECK(value == 1.0f);
        uint16_t halves[4] = {};
        const uint8_t packed[4] = { 0x78, 0x1E, 0x03, 0xC0 }; // 1.0 in each of 11, 11 and 10 bits
        ConvertRow(0x816, packed, reinterpret_cast<uint8_t*>(halves), 1);
        CHECK(halves[0] == 0x3C00 && halves[1] == 0x3C00 && halves[2] == 0x3C00 && halves[3] == 0x3C00);
        CHECK(FormatOf(0x431, false).format == gpu::Format::BC1_UNORM_SRGB);
        CHECK(FormatOf(0x41A, true).srgbInShader && !FormatOf(0x41A, false).srgbInShader);
        CHECK(FormatOf(0x3E, false).format == gpu::Format::UNKNOWN);
        CHECK(Swizzle(0x00010203).r == plume::RenderSwizzle::IDENTITY);
        CHECK(
            Swizzle(0x00040405).g == plume::RenderSwizzle::ZERO && Swizzle(0x00040405).a == plume::RenderSwizzle::ONE);
    }

    void TestCache()
    {
        g_memory.Reserve();
        writewatch::Init(g_memory.base, uint64_t(1) << 32);

        // A texture is uploaded once, then again when its memory changes.
        TextureView view{};
        view.surface = Make(Dim2D, 64, 64, 1, 3, 0x1A, TileDefault);
        view.surface.image = 0x20000000;
        view.surface.mipmaps = view.surface.image + view.surface.mipOffset[0];
        view.numMips = 3;
        view.numSlices = 1;
        view.compMap = 0x00010203;
        auto memory = static_cast<uint8_t*>(g_memory.Translate(view.surface.image));
        memset(memory, 0x11, view.surface.imageSize + view.surface.mipmapSize);
        Binding binding = Lookup(view);
        CHECK(binding.texture != nullptr && binding.texture->uploads == 3 && binding.texture->desc.mipLevels == 3);
        // NOLINTNEXTLINE(clang-analyzer-core.CallAndMessage)
        CHECK(binding.texture->levels[{ 1, 0 }].size() == 32 * 32 * 4 && binding.texture->levels[{ 1, 0 }][5] == 0x11);
        CHECK(Lookup(view).texture == binding.texture && binding.texture->uploads == 3);
        FrameDone();
        CHECK(Lookup(view).texture->uploads == 3);
        memory[0] = 0x22;
        FrameDone();
        CHECK(Lookup(view).texture->uploads == 6 && binding.texture->levels[{ 0, 0 }][0] == 0x22);
        // Twice in a frame: only the game's invalidation tells.
        memory[0] = 0x33;
        Invalidate(0x40, view.surface.image, 4);
        CHECK(Lookup(view).texture->levels[{ 0, 0 }][0] == 0x33);

        // A render target answers for its memory until the CPU writes it, and again once it is drawn.
        TextureView scene{};
        scene.surface = Make(Dim2D, 1280, 720, 1, 1, 0x1A, TileDefault, UseTexture | UseColorBuffer);
        scene.surface.image = 0xF4000000;
        scene.numMips = scene.numSlices = 1;
        scene.compMap = 0x00010203;
        gpu::Texture* target =
            gpu::CreateTexture({ .width = 2560, .height = 1440, .format = gpu::Format::R8G8B8A8_UNORM });
        RegisterTarget(scene.surface, 0, 0, target, false);
        CHECK(Lookup(scene).target && Lookup(scene).texture == target && TargetAt(0xF4000000) == target);
        memset(g_memory.Translate(0xF4000000), 0x44, scene.surface.imageSize);
        FrameDone();
        binding = Lookup(scene);
        CHECK(!binding.target && binding.texture != target && binding.texture->levels[{ 0, 0 }][0] == 0x44);
        RegisterTarget(scene.surface, 0, 0, target, false);
        CHECK(Lookup(scene).texture == target);

        // A copy of a target is made on the GPU, at its size; a copy of memory in memory.
        TextureView copy = scene;
        copy.surface.image = 0x21000000;
        CopySurface(scene.surface, 0, 0, copy.surface, 0, 0);
        binding = Lookup(copy);
        CHECK(binding.target && binding.texture->copiedFrom == target && binding.texture->desc.width == 2560);
        Surface to = Make(Dim2D, 64, 64, 1, 1, 0x1A, TileLinearSpecial);
        to.image = 0x22000000;
        const wiiu::surface::CopyRect rect{ 0, 0, 8, 8 };
        const int32_t point[1][2] = { { 16, 4 } };
        CopySurfaceEx(view.surface, 0, 0, to, 0, 0, 1, &rect, point);
        auto copied = static_cast<const uint8_t*>(g_memory.Translate(to.image));
        CHECK(copied[(4 * 64 + 16) * 4] == 0x33 && copied[(4 * 64 + 16) * 4 + 1] == 0x11 && copied[0] == 0);
        CHECK(copied[(11 * 64 + 23) * 4] == 0x11 && copied[(12 * 64 + 23) * 4] == 0);

        // Button pictures follow the pad; the game's own come back.
        TextureView atlas = view;
        atlas.surface = Make(Dim2D, 24, 24, 1, 1, 0x1A, Tile1DThin);
        atlas.surface.image = 0x23000000;
        atlas.numMips = 1;
        memset(g_memory.Translate(0x23000000), 0x55, atlas.surface.imageSize);
        for (g_style = 1; g_style <= 3; g_style++)
        {
            CHECK(Lookup(atlas).texture->levels[{ 0, 0 }][0] == (g_style == 3 ? 0x55 : g_style));
            FrameDone();
        }

        UnregisterTarget(target);
        CHECK(!Lookup(scene).target);
        const size_t live = g_liveTextures.size();
        for (int i = 0; i < 2000; i++)
            FrameDone();
        CHECK(g_liveTextures.size() < live); // what nothing samples is dropped, and comes back
        CHECK(Lookup(view).texture != nullptr && Lookup(view).texture->levels[{ 0, 0 }][0] == 0x33);
    }
}

// What gx2/targets.cpp takes from the rest of GX2.
wiiu::gx2::Tables& wiiu::gx2::TheTables()
{
    static Tables tables;
    return tables;
}
void wiiu::gx2::CaptureTarget(HostTarget*, bool) {}

namespace
{
    // A game of 50 levels, each with a target and a copy of it in its own heap: what a level leaves is freed, what
    // memory still holds stays.
    void TestLevels()
    {
        using namespace wiiu::gx2;
        auto play = [](uint32_t frames) {
            for (uint32_t i = 0; i < frames; i++)
            {
                FrameDone();
                TargetsFrameDone();
            }
        };
        TargetView view{};
        view.surface = Make(Dim2D, 256, 144, 1, 1, 0x1A, Tile1DThin, UseColorBuffer);
        view.sliceCount = 1;
        view.surface.image = 0x30000000;
        const uint32_t kept = TheTables().targets.Add(view);
        const gpu::Texture* keptTexture = TargetFor(kept)->texture;
        const size_t live = g_liveTextures.size();
        for (uint32_t level = 0; level < 50; level++)
        {
            view.surface.image = 0x31000000 + level * 0x1000;
            const uint32_t number = TheTables().targets.Add(view);
            CHECK(TargetFor(number) != nullptr);
            Surface copy = view.surface;
            copy.image += 0x1000000;
            CopySurface(view.surface, 0, 0, copy, 0, 0);
            memset(g_memory.Translate(view.surface.image), int(level + 1), view.surface.imageSize);
            memset(g_memory.Translate(copy.image), int(level + 1), copy.imageSize);
            play(2000);
        }
        CHECK(g_liveTextures.size() <= live);
        CHECK(TargetAtRest(kept)->texture == keptTexture && FindTarget(keptTexture) != nullptr);
        CHECK(TargetFor(2) != nullptr && TargetAt(0x31000000) == TargetFor(2)->texture); // drawn again: made again
    }
}

int main()
{
    TestSizes();
    TestTiling();
    TestFormats();
    TestCache();
    TestLevels();
    if (g_failures == 0)
        printf("surface: ok\n");
    return g_failures == 0 ? 0 : 1;
}
