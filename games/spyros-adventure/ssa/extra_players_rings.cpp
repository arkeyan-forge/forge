// Spyro's Adventure: Players 3 and 4's rings at their feet (extra_players.h).
#include "extra_players.h"
#include "player_ring.h"
#include "d3d/xenos.h"
#include "host/glyph_draw.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <vector>

#if defined(GAME_HOOK_Portal_Frame) && defined(GAME_HOOK_Portal_ExtraFigure) && defined(GAME_HOOK_Pad_Locks)
PPC_EXTERN_FUNC(GAME_FUNC_LevelManager_Get);

using namespace ssaextra;

// Players 3 and 4's rings at their feet. The game's rings are prefab instances of the global effects
// library ("PlayerIdentifier_<n>_Instance", n 0 or 1, made by sub_827F15F8 at level setup), placed every frame by
// sub_827F0540 (flat on the ground under the character, facing the camera) and destroyed by sub_827EBB38. Two more
// are made with them and placed the same way.
PPC_EXTERN_FUNC(GAME_FUNC_Transform_Default);
PPC_EXTERN_FUNC(GAME_FUNC_Crc_OfString);
PPC_EXTERN_FUNC(GAME_FUNC_Library_Instantiate);
PPC_EXTERN_FUNC(GAME_FUNC_Handle_Assign);
PPC_EXTERN_FUNC(GAME_FUNC_Entity_SetHidden);
PPC_EXTERN_FUNC(GAME_FUNC_Entity_SetVisible);
PPC_EXTERN_FUNC(GAME_FUNC_Entity_UpdateTransform);
PPC_EXTERN_FUNC(GAME_FUNC_Entity_Destroy);
PPC_EXTERN_FUNC(GAME_FUNC_Render_View);
namespace
{
    constexpr uint32_t GameRings = 0x82C4D8C4, RingsOn = 0x82BB49E7;

    uint32_t g_rings = 0; // two 8-byte handles {object, holder} in guest memory
    bool g_ringShown[2] = {};

    // Where each extra ring was placed lately: the draws come from another thread, a few frames behind the placing.
    struct RingPlaces
    {
        float at[8][3] = {};
        uint32_t next = 0, count = 0;
    };
    std::mutex g_placesMutex;
    RingPlaces g_places[2];

    void RememberPlace(int k, const float* p)
    {
        std::lock_guard lock(g_placesMutex);
        RingPlaces& places = g_places[k];
        std::memcpy(places.at[places.next], p, sizeof(places.at[0]));
        places.next = (places.next + 1) % 8;
        places.count = std::min(places.count + 1, 8u);
    }

    // How many placings ago ring `k` was at `p` (0 the last), or -1.
    int PlacedAt(int k, const float* p)
    {
        std::lock_guard lock(g_placesMutex);
        const RingPlaces& places = g_places[k];
        for (uint32_t back = 0; back < places.count; back++)
        {
            const float* q = places.at[(places.next + 7 - back) % 8];
            if (std::fabs(q[0] - p[0]) < 1e-3f && std::fabs(q[1] - p[1]) < 1e-3f && std::fabs(q[2] - p[2]) < 1e-3f)
                return int(back);
        }
        return -1;
    }

    float Fl(uint32_t a) { return F(a); }
    void SetF(uint32_t a, float v)
    {
        uint32_t w;
        std::memcpy(&w, &v, 4);
        g_memory.Write<uint32_t>(a, w);
    }

    void ShowRing(PPCContext& ctx, uint8_t* base, uint32_t object, bool on)
    {
        const uint32_t flags = g_memory.Read<uint32_t>(object + 96);
        g_memory.Write<uint32_t>(object + 96, on ? flags & ~1u : flags | 1u);
        GuestCall(ctx, base, GAME_FUNC_Entity_SetHidden, object, on ? 0 : 1);
        GuestCall(ctx, base, GAME_FUNC_Entity_SetVisible, object, on ? 1 : 0);
    }

    void MakeRings(PPCContext& ctx, uint8_t* base)
    {
        if (g_rings == 0)
            g_rings = g_memory.SystemAlloc(16);
        const uint32_t library = g_memory.Read<uint32_t>(GuestCall(ctx, base, GAME_FUNC_LevelManager_Get, 0, 0) + 188);
        if (library == 0)
            return;
        const PPCContext saved = ctx;
        ctx.r1.u64 -= 512;
        const uint32_t sp = ctx.r1.u32;
        for (uint32_t k = 0; k < 2; k++)
        {
            const uint32_t handle = g_rings + 8 * k;
            g_memory.Write<uint32_t>(handle, 0);
            g_memory.Write<uint32_t>(handle + 4, 0);
            // The game's transform for a new ring (sub_827F15F8): its default, moved to its constants' place.
            ctx.r3.u64 = sp + 112;
            ctx.r4.u64 = sp + 80;
            GAME_FUNC_Transform_Default(ctx, base);
            g_memory.Write<uint32_t>(sp + 148, g_memory.Read<uint32_t>(Constants + 52));
            g_memory.Write<uint32_t>(sp + 152, g_memory.Read<uint32_t>(Constants + 52));
            g_memory.Write<uint32_t>(sp + 156, g_memory.Read<uint32_t>(Constants + 548));
            char name[40];
            snprintf(name, sizeof(name), "PlayerIdentifier_%u_Instance", k);
            for (uint32_t i = 0; i <= std::strlen(name); i++)
                g_memory.Write<uint8_t>(sp + 160 + i, uint8_t(name[i]));
            ctx.r3.u64 = sp + 160;
            ctx.r4.u64 = 0;
            GAME_FUNC_Crc_OfString(ctx, base);
            const uint32_t crc = ctx.r3.u32;
            g_memory.Write<uint32_t>(sp + 96, 0);
            g_memory.Write<uint32_t>(sp + 100, 0);
            ctx.r3.u64 = sp + 96;
            ctx.r4.u64 = library;
            ctx.r5.u64 = crc;
            ctx.r6.u64 = sp + 112;
            GAME_FUNC_Library_Instantiate(ctx, base);
            ctx.r4.u64 = ctx.r3.u64;
            ctx.r3.u64 = handle;
            GAME_FUNC_Handle_Assign(ctx, base);
            if (const uint32_t holder = g_memory.Read<uint32_t>(sp + 100); holder != 0)
            {
                ctx.r3.u64 = holder;
                GAME_FUNC_Ref_Release(ctx, base);
            }
            const uint32_t object = g_memory.Read<uint32_t>(handle);
            if (object != 0)
                ShowRing(ctx, base, object, false);
            g_ringShown[k] = false;
        }
        ctx = saved;
    }

    void DestroyRings(PPCContext& ctx, uint8_t* base)
    {
        for (uint32_t k = 0; k < 2 && g_rings != 0; k++)
        {
            const uint32_t handle = g_rings + 8 * k, object = g_memory.Read<uint32_t>(handle);
            if (object == 0)
                continue;
            GuestCall(ctx, base, GAME_FUNC_Entity_Destroy, object, 0);
            const uint32_t holder = g_memory.Read<uint32_t>(handle + 4);
            g_memory.Write<uint32_t>(handle, 0);
            g_memory.Write<uint32_t>(handle + 4, 0);
            if (holder != 0)
                GuestCall(ctx, base, GAME_FUNC_Ref_Release, holder, 0);
            g_ringShown[k] = false;
        }
    }

    // The ring flat under the character, its x axis across the camera's view (sub_827F0540's loop over players).
    void PlaceRing(PPCContext& ctx, uint8_t* base, int k, uint32_t object, uint32_t character)
    {
        const uint32_t node = g_memory.Read<uint32_t>(character + 12) + 16;
        float up[3] = { Fl(node + 24), Fl(node + 28), Fl(node + 32) };
        const float pos[3] = { Fl(node + 36), Fl(node + 40), Fl(node + 44) };
        const float eps = Fl(Constants + 320), one = Fl(Constants + 56), lift = Fl(Constants + 136);
        auto normalize = [&](float* v) {
            const float length = float(std::sqrt(double(v[0] * v[0] + v[1] * v[1] + v[2] * v[2])));
            if (length > eps)
                for (int i = 0; i < 3; i++)
                    v[i] *= one / length;
        };
        normalize(up);
        const uint32_t view = GuestCall(ctx, base, GAME_FUNC_Render_View, 0, 0) + 1108;
        const uint32_t camera = g_memory.Read<uint32_t>(view);
        if (int32_t(g_memory.Read<uint32_t>(view + 20)) <= 0 || (g_memory.Read<uint32_t>(view + 16) & 1) == 0 ||
            camera == 0)
            return;
        float a[3] = { -Fl(camera + 16), -Fl(camera + 20), -Fl(camera + 24) };
        const float b[3] = { -Fl(camera + 28), -Fl(camera + 32), -Fl(camera + 36) };
        const float dot = a[0] * up[0] + a[1] * up[1] + a[2] * up[2];
        const float* v = std::fabs(dot) > Fl(Constants + 1644) ? b : a;
        float x[3] = { v[1] * up[2] - v[2] * up[1], v[2] * up[0] - v[0] * up[2], v[0] * up[1] - v[1] * up[0] };
        normalize(x);
        float y[3] = { up[1] * x[2] - up[2] * x[1], up[2] * x[0] - up[0] * x[2], up[0] * x[1] - up[1] * x[0] };
        normalize(y);
        for (uint32_t i = 0; i < 3; i++)
        {
            SetF(object + 16 + 4 * i, x[i]);
            SetF(object + 28 + 4 * i, y[i]);
            SetF(object + 40 + 4 * i, up[i]);
            SetF(object + 52 + 4 * i, pos[i] + up[i] * lift);
        }
        g_memory.Write<uint32_t>(object + 96, g_memory.Read<uint32_t>(object + 96) | 0x100);
        GuestCall(ctx, base, GAME_FUNC_Entity_UpdateTransform, object, 0xFFFFFFFF);
        const float placed[3] = { F(object + 52), F(object + 56), F(object + 60) };
        RememberPlace(k, placed);
    }

    void StepRings(PPCContext& ctx, uint8_t* base)
    {
        if (g_rings == 0 || g_memory.Read<uint8_t>(RingsOn) == 0)
            return;
        const uint32_t game = g_memory.Read<uint32_t>(GameRings);
        const bool gameShown = game != 0 && (g_memory.Read<uint32_t>(game + 96) & 1) == 0;
        for (uint32_t k = 0; k < 2; k++)
        {
            const uint32_t object = g_memory.Read<uint32_t>(g_rings + 8 * k);
            if (object == 0)
                continue;
            const uint32_t character = g_extra[k].character;
            const bool show = gameShown && character != 0 && g_join.index == 0 &&
                              PlayerCharacter(ctx, base, int(k) + 2) == character &&
                              (g_memory.Read<uint32_t>(character + 420) & 0x200) == 0;
            if (show != g_ringShown[k])
            {
                ShowRing(ctx, base, object, show);
                g_ringShown[k] = show;
            }
            if (show)
                PlaceRing(ctx, base, int(k), object, character);
        }
    }
}

// Players 3 and 4's ring pictures. The four rings share two materials (P3's is Player 1's, P4's Player 2's) whose one
// texture record (hash RingPicture) holds the ring's picture. Each extra ring gets its own texture object (a copy of the
// game's with its own pixels: green 3, purple 4), bound in place of the game's only while that ring is drawn.
PPC_EXTERN_FUNC(GAME_FUNC_Entity_RenderInstance);
namespace
{
    constexpr uint32_t RingPicture = 0xC5D22A50; // the ring material's picture record
    constexpr uint32_t PreviousNode =
        0x82BB4F58; // the draw before (a draw with its state skips the material's binding)
    constexpr float RingHue[2] = { 120.0f, 55.0f }; // P3 green, P4 yellow

    struct RingLook
    {
        uint32_t material = 0, picture = 0; // the game's (Player 1's or Player 2's)
        uint32_t texture = 0; // ours
    };
    RingLook g_ringLook[2];

    uint32_t RingMaterial(PPCContext& ctx, uint8_t* base, uint32_t object)
    {
        if (object == 0)
            return 0;
        const PPCContext saved = ctx;
        ctx.r1.u64 -= 256;
        const uint32_t out = ctx.r1.u32 + 96;
        g_memory.Write<uint32_t>(out, 0);
        g_memory.Write<uint32_t>(out + 4, 0);
        ctx.r3.u64 = out;
        ctx.r4.u64 = object;
        GAME_FUNC_Entity_RenderInstance(ctx, base);
        const uint32_t instance = g_memory.Read<uint32_t>(out), holder = g_memory.Read<uint32_t>(out + 4);
        uint32_t material = 0;
        if (instance != 0)
            if (const uint32_t mesh = g_memory.Read<uint32_t>(instance + 44);
                mesh != 0 && g_memory.Read<uint32_t>(mesh + 12) == 1)
                if (const uint32_t section = g_memory.Read<uint32_t>(g_memory.Read<uint32_t>(mesh + 16) + 4);
                    section != 0)
                    material = g_memory.Read<uint32_t>(section + 48);
        if (holder != 0)
        {
            ctx.r3.u64 = holder;
            GAME_FUNC_Ref_Release(ctx, base);
        }
        ctx = saved;
        return material;
    }

    // The texture object of the material's picture record, in its first pass that has one.
    uint32_t MaterialPicture(uint32_t material)
    {
        const uint32_t tables = material != 0 ? g_memory.Read<uint32_t>(material + 52) : 0;
        for (uint32_t pass = 0; pass < 13 && tables != 0; pass++)
        {
            const uint32_t table = tables + 520 * pass, count = g_memory.Read<uint32_t>(table);
            const uint32_t records = g_memory.Read<uint32_t>(table + 4);
            for (uint32_t r = 0; r < count && r < 16 && records != 0; r++)
                if (g_memory.Read<uint32_t>(records + 16 * r) == RingPicture)
                    return g_memory.Read<uint32_t>(records + 16 * r + 12);
        }
        return 0;
    }

    d3d::xenos::TextureFetch Fetch(uint32_t texture)
    {
        d3d::xenos::TextureFetch fetch{};
        for (uint32_t i = 0; i < 6; i++)
            fetch.dword[i] = g_memory.Read<uint32_t>(texture + 48 + 4 * i);
        return fetch;
    }

    // A tiled DXT5 2D texture's base level, or an empty picture when it is not one.
    ssarings::Picture ReadPicture(uint32_t texture)
    {
        const d3d::xenos::TextureFetch fetch = Fetch(texture);
        const uint32_t w = fetch.Width(), h = fetch.Height();
        const uint32_t guest = PhysicalToGuest(fetch.BaseAddress());
        if (fetch.Type() != 2 || fetch.Dimension() != 1 || fetch.Format() != 0x14 || !fetch.Tiled() || w % 4 != 0 ||
            h % 4 != 0 || guest == 0)
            return {};
        const uint32_t pitch = ((fetch.Pitch() / 4) + 31) & ~31u;
        std::vector<uint8_t> blocks(size_t(w / 4) * (h / 4) * 16);
        for (uint32_t y = 0; y < h / 4; y++)
            for (uint32_t x = 0; x < w / 4; x++)
            {
                uint8_t* block = blocks.data() + (size_t(y) * (w / 4) + x) * 16;
                std::memcpy(block, g_memory.Translate(guest + d3d::xenos::Tiled2D(x, y, pitch, 4)), 16);
                d3d::xenos::SwapEndian(block, 16, fetch.Endian());
            }
        return ssarings::DecodeDxt5(blocks.data(), w, h);
    }

    // Our texture object for an extra ring: the game's picture object copied, with its own pixels in its own memory.
    uint32_t MakeRingTexture(uint32_t picture, const ssarings::Picture& pixels)
    {
        d3d::xenos::TextureFetch fetch = Fetch(picture);
        const uint32_t pitch = ((fetch.Pitch() / 4) + 31) & ~31u;
        const uint32_t rows = ((pixels.height / 4) + 31) & ~31u;
        const uint32_t guest = PhysicalAlloc(pitch * rows * 16, 4096, 0xA0000000);
        const uint32_t texture = g_memory.SystemAlloc(0x80, 0x10);
        if (guest == 0 || texture == 0)
            return 0;
        const std::vector<uint8_t> blocks = ssarings::EncodeDxt5(pixels);
        for (uint32_t y = 0; y < pixels.height / 4; y++)
            for (uint32_t x = 0; x < pixels.width / 4; x++)
            {
                uint8_t block[16];
                std::memcpy(block, blocks.data() + (size_t(y) * (pixels.width / 4) + x) * 16, 16);
                d3d::xenos::SwapEndian(block, 16, fetch.Endian());
                std::memcpy(g_memory.Translate(guest + d3d::xenos::Tiled2D(x, y, pitch, 4)), block, 16);
            }
        std::memcpy(g_memory.Translate(texture), g_memory.Translate(picture), 0x48);
        g_memory.Write<uint32_t>(texture + 16, g_memory.Read<uint32_t>(texture + 16) & ~1u); // one picture, not a list
        fetch.dword[1] = (guest & 0xFFFFF000) | (fetch.dword[1] & 0xFFF);
        fetch.dword[4] &= ~(0xFu << 6); // the base level only
        fetch.dword[5] &= 0xFFF;
        for (uint32_t i = 0; i < 6; i++)
            g_memory.Write<uint32_t>(texture + 48 + 4 * i, fetch.dword[i]);
        return texture;
    }

    // Players 3 and 4's ring textures, made once from Player 1's and Player 2's pictures (again if those move).
    void MakeRingLooks(PPCContext& ctx, uint8_t* base)
    {
        const uint32_t material[2] = { RingMaterial(ctx, base, g_memory.Read<uint32_t>(GameRings)),
            RingMaterial(ctx, base, g_memory.Read<uint32_t>(GameRings + 8)) };
        const uint32_t picture[2] = { MaterialPicture(material[0]), MaterialPicture(material[1]) };
        if (picture[0] == 0 || picture[1] == 0)
        {
            fprintf(stderr, "[players] ring pictures not found (materials %08X %08X)\n", material[0], material[1]);
            return;
        }
        if (g_ringLook[0].picture == picture[0] && g_ringLook[1].picture == picture[1] && g_ringLook[0].texture != 0 &&
            g_ringLook[1].texture != 0)
        {
            g_ringLook[0].material = material[0], g_ringLook[1].material = material[1];
            return;
        }
        const ssarings::Picture one = ReadPicture(picture[0]), two = ReadPicture(picture[1]);
        const ssarings::Box box = ssarings::NumberBox(one, two);
        if (one.rgba.empty() || two.rgba.empty() || box.width == 0)
        {
            fprintf(stderr, "[players] ring pictures not read (%ux%u, %ux%u, number box %ux%u)\n", one.width,
                one.height, two.width, two.height, box.width, box.height);
            return;
        }
        const float outline = std::max(1.0f, float(box.height) / 14.0f);
        for (int k = 0; k < 2; k++)
        {
            const std::vector<float> digit = glyphs::draw::TextCoverage(box.width, box.height, k == 0 ? "3" : "4",
                float(box.width) / 2.0f, float(box.height) / 2.0f, float(box.width) - 2.0f * outline - 2.0f,
                float(box.height) - 2.0f * outline - 2.0f);
            const ssarings::Picture ring = ssarings::PlayerRing(one, two, RingHue[k], box, digit, outline);
            g_ringLook[k] = { material[k], picture[k], MakeRingTexture(picture[k], ring) };
        }
        fprintf(stderr, "[players] ring pictures for Players 3 and 4: %08X %08X (number box %u,%u %ux%u, font %d)\n",
            g_ringLook[0].texture, g_ringLook[1].texture, box.x, box.y, box.width, box.height,
            int(glyphs::draw::FontLoaded()));
    }

    // While one of our rings is drawn (render thread): its draw object and which ring.
    thread_local uint32_t t_ringObject = 0;
    thread_local int t_ring = -1;
}

PPC_FUNC_IMPL(
    GAME_IMP(Render_ShaderNode)); // a mesh section drawn (r3 its node: +12 the draw's object, +24 its material)
PPC_FUNC(GAME_HOOK(Render_ShaderNode))
{
    const uint32_t node = ctx.r3.u32, object = g_memory.Read<uint32_t>(node + 12);
    const uint32_t material = g_memory.Read<uint32_t>(node + 24);
    int k = -1;
    for (int i = 0; i < 2; i++)
        if (material != 0 && material == g_ringLook[i].material && g_ringLook[i].texture != 0)
            k = i;
    if (k < 0)
    {
        GAME_IMP(Render_ShaderNode)(ctx, base);
        return;
    }
    // Every ring draw binds its material's textures (the uncached path, none taking the state of the draw before):
    // ours bind our picture, and the game's theirs again after ours.
    g_memory.Write<uint32_t>(PreviousNode, 0);
    g_memory.Write<uint8_t>(object + 356, 1);
    const float at[3] = { F(object + 48), F(object + 52), F(object + 56) };
    if (PlacedAt(k, at) >= 0)
    {
        t_ringObject = object;
        t_ring = k;
    }
    GAME_IMP(Render_ShaderNode)(ctx, base);
    t_ringObject = 0;
    t_ring = -1;
}

PPC_FUNC_IMPL(
    GAME_IMP(Render_BindTextures)); // a material's textures bound (r3 its pass's records, r4 the draw's object)
PPC_FUNC(GAME_HOOK(Render_BindTextures))
{
    if (t_ring < 0 || ctx.r4.u32 != t_ringObject)
    {
        GAME_IMP(Render_BindTextures)(ctx, base);
        return;
    }
    // Our ring: its picture record holds our texture for the call.
    const RingLook& look = g_ringLook[t_ring];
    const uint32_t table = ctx.r3.u32, count = g_memory.Read<uint32_t>(table),
                   records = g_memory.Read<uint32_t>(table + 4);
    uint32_t swapped[16];
    uint32_t n = 0;
    for (uint32_t r = 0; r < count && r < 16; r++)
        if (const uint32_t at = records + 16 * r + 12; g_memory.Read<uint32_t>(at) == look.picture)
        {
            g_memory.Write<uint32_t>(at, look.texture);
            swapped[n++] = at;
        }
    GAME_IMP(Render_BindTextures)(ctx, base);
    for (uint32_t i = 0; i < n; i++)
        g_memory.Write<uint32_t>(swapped[i], look.picture);
}

PPC_FUNC_IMPL(GAME_IMP(Rings_Make)); // the game's rings made at level setup
PPC_FUNC(GAME_HOOK(Rings_Make))
{
    GAME_IMP(Rings_Make)(ctx, base);
    if (Enabled() && g_memory.Read<uint8_t>(RingsOn) != 0)
    {
        MakeRings(ctx, base);
        MakeRingLooks(ctx, base);
    }
}

PPC_FUNC_IMPL(GAME_IMP(Rings_Place)); // the game's rings placed
PPC_FUNC(GAME_HOOK(Rings_Place))
{
    GAME_IMP(Rings_Place)(ctx, base);
    if (Enabled())
        StepRings(ctx, base);
}

PPC_FUNC_IMPL(GAME_IMP(Rings_Destroy)); // the game's rings destroyed
PPC_FUNC(GAME_HOOK(Rings_Destroy))
{
    if (Enabled())
        DestroyRings(ctx, base);
    GAME_IMP(Rings_Destroy)(ctx, base);
}

#endif
