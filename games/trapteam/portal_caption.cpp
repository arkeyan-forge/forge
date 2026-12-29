#include "addresses.h"
#include "memory.h"
#include "portal_prompt.h"
#include "script_objects.h"
#include <algorithm>
#include <bit>
#include <iterator>
#include <cstdio>
#include <vector>

// The disc's portal screen text exists for Players 1 and 2 only. For Players 3 and 4 the menu script's own
// 'mmsky4 - update villain name' spells "PLAYER THREE" or "PLAYER FOUR" in the 3D letters it uses for a Skylander's
// name, placed where the caption's first line is, and that line ("PLAYER ONE") is cut out of the caption's mesh.
namespace
{
    using namespace trapteam::script;

    constexpr uint32_t ScriptPc = 0x8284E2F4, CurrentScript = 0x8284DFF8, ScriptValues = 0x8284DDC0;
    constexpr uint32_t ParameterVtable = 0x8210B0E0, VariableName = 0x1C, VariableSlot = 0x28, ActorVtable = 0x820F0430;
    constexpr uint32_t StringVtable = 0x82107D38, StringClass = 0x821D3CA0, StringFlags = 0x07004000;
    constexpr uint32_t VertexBufferVtable = 0x8214CF8C, IndexBufferVtable = 0x8214DB4C;
    // Offsets in the menu script, from its 'Handle Unjoin' op in 'mmsky4 - need toy - update'; each is checked by name.
    constexpr uint32_t UnjoinAt = 0x44870, SeqDataAt = 0x44178, SeqRefValueAt = 0x449b8, VillainNameAt = 0x64bb8;
    constexpr uint32_t SeqParamAt = 0x64c00, ToyParamAt = 0x64c80, ForceParamAt = 0x23d90, NameSetAt = 0x243e8;
    constexpr uint32_t AtActorAt = 0x258d0 + 0x38;
    // An actor's offset from its parent, scale (percent) and model.
    constexpr uint32_t ActorOffset = 0x78, ActorScale = 0xB8, ActorModel = 0xEC;
    // The letters' size (percent; the name's own is 25), spacing, and height above the caption's origin.
    constexpr float LetterScale = 40, LetterRise = 0.98f;

    struct Patch
    {
        uint32_t at, was;
    };
    Patch g_patches[6];
    int g_patchCount = 0;
    uint32_t g_base = 0;     // the menu script's 'Handle Unjoin' op less UnjoinAt
    uint32_t g_art = 0;      // the asked player's 'art' (the menu script's variable holds it only while it runs)
    bool g_making = false;   // 'update villain name' runs for us this frame
    bool g_unknown = false;  // the menu script is not the one known
    int g_shownFor = 0;      // the player (3 or 4) the 3D text was made for, 0 if none
    uint32_t g_seen[24];     // the letters placed, each one's width (the game's offset from the one before)
    float g_width[24];
    uint32_t g_wrote[24]; // the offset written to each: another one is the game's new layout

    float F(uint32_t a) { return std::bit_cast<float>(W(a)); }
    void Poke(uint32_t at, uint32_t value)
    {
        g_patches[g_patchCount++] = { at, W(at) };
        g_memory.Write<uint32_t>(at, value);
    }
    bool IsParameter(uint32_t op, std::string_view name)
    {
        return W(op) == ParameterVtable && NameAt(op, VariableName) == name;
    }
    uint32_t VariableValue(uint32_t record)
    {
        const int32_t slot = int32_t(W(record + VariableSlot));
        const uint32_t values = W(W(ScriptValues) + 0x14);
        return values != 0 && slot >= 0 ? W(values + 4 * uint32_t(slot)) : 0;
    }
    uint32_t Deref(uint32_t o) { return W(o) == ReferenceVtable ? Target(o) : o; }
    // Player 3's or 4's 'art' on the portal screen.
    uint32_t Art(uint32_t base) { return Deref(Member(Deref(VariableValue(base + SeqDataAt)), "art")); }

    uint32_t MakeString(std::string_view text)
    {
        const uint32_t object = g_memory.SystemAlloc(0x40 + 2 * uint32_t(text.size() + 1)), chars = object + 0x40;
        g_memory.Write<uint32_t>(object, StringVtable);
        g_memory.Write<uint32_t>(object + 4, StringFlags);
        g_memory.Write<uint32_t>(object + 0xC, StringClass);
        g_memory.Write<uint32_t>(object + 0x18, chars);
        for (size_t k = 0; k <= text.size(); k++)
            g_memory.Write<uint16_t>(chars + 2 * uint32_t(k), k < text.size() ? uint16_t(text[k]) : 0);
        return object;
    }

    // A mesh's index buffer, its index count and its vertices (address, count, stride), or 0.
    struct Mesh
    {
        uint32_t indices = 0, indexCount = 0, vertices = 0, vertexCount = 0, stride = 0;
    };
    Mesh ReadMesh(uint32_t mesh)
    {
        const uint32_t vb = W(mesh + 0x20), ib = W(mesh + 0x24);
        if (W(vb) != VertexBufferVtable || W(ib) != IndexBufferVtable || W(vb + 0xC) == 0 ||
            W(ib + 0x1C) / 2 < W(ib + 8) || W(ib + 0x1C) / 4 >= W(ib + 8)) // 16-bit indices, the size padded
            return {};
        return { W(ib + 0x24), W(ib + 8), W(vb + 0x30), W(vb + 0xC), W(vb + 0x28) / W(vb + 0xC) };
    }
    // The caption's meshes: its lod's parts (PartCount of them, listed at PartList, a mesh at PartMesh of each): the
    // two first lines' faces, their dark sides, then the yellow line's. The first part's heights give the cut.
    constexpr uint32_t ModelLod = 0x14, PartCount = 0xB0, PartList = 0xB8, PartMesh = 0xC, MostParts = 8;
    uint32_t CaptionMeshes(uint32_t caption, Mesh (&out)[MostParts])
    {
        const uint32_t lod = W(W(caption + ActorModel) + ModelLod);
        uint32_t n = 0;
        for (uint32_t k = 0; k < std::min(W(lod + PartCount), MostParts); k++)
            if (const Mesh m = ReadMesh(W(W(W(lod + PartList) + 4 * k) + PartMesh)); m.indices != 0)
                out[n++] = m;
        return n;
    }
    struct Cut
    {
        uint32_t indices = 0;
        std::vector<uint16_t> kept;
    };
    std::vector<Cut> g_cuts;
    void RestoreLineOne()
    {
        for (const Cut& c : g_cuts)
            for (size_t k = 0; k < c.kept.size(); k++)
                g_memory.Write<uint16_t>(c.indices + 2 * uint32_t(k), c.kept[k]);
        g_cuts.clear();
    }
    // A vertex's height: the faces' vertices are 24 bytes (x at +4, the height at +8), the sides' 28 (at +8 and +12).
    // Empty for another layout.
    std::vector<float> Heights(const Mesh& mesh)
    {
        const uint32_t at = mesh.stride == 24 ? 8 : mesh.stride == 28 ? 12 : 0;
        std::vector<float> heights(at != 0 ? mesh.vertexCount : 0);
        for (uint32_t v = 0; v < heights.size(); v++)
            heights[v] = F(mesh.vertices + v * mesh.stride + at);
        return heights;
    }
    // Collapses the caption's top-line triangles in each of its meshes (the line under it and the yellow one stay).
    void CutLineOne(uint32_t caption)
    {
        Mesh meshes[MostParts];
        const uint32_t n = CaptionMeshes(caption, meshes);
        if (n == 0 || (g_cuts.size() == n && g_cuts[0].indices == meshes[0].indices))
            return;
        RestoreLineOne();
        const float floor = trapteam::TopLineFloor(Heights(meshes[0]));
        int cut = 0, total = 0;
        for (uint32_t m = 0; m < n; m++)
        {
            const Mesh& mesh = meshes[m];
            const std::vector<float> heights = Heights(mesh);
            Cut& c = g_cuts.emplace_back();
            c.indices = mesh.indices;
            c.kept.resize(mesh.indexCount);
            for (uint32_t k = 0; k < mesh.indexCount; k++)
                c.kept[k] = g_memory.Read<uint16_t>(mesh.indices + 2 * k);
            for (uint32_t t = 0; t + 2 < mesh.indexCount; t += 3)
            {
                const uint16_t* i = &c.kept[t];
                if (i[0] < heights.size() && i[1] < heights.size() && i[2] < heights.size() && heights[i[0]] > floor &&
                    heights[i[1]] > floor && heights[i[2]] > floor)
                {
                    g_memory.Write<uint16_t>(mesh.indices + 2 * (t + 1), i[0]);
                    g_memory.Write<uint16_t>(mesh.indices + 2 * (t + 2), i[0]);
                    cut++;
                }
            }
            total += int(mesh.indexCount / 3);
        }
        fprintf(stderr, "[players] portal text: the caption's first line hidden (%d of %d triangles, %u meshes)\n", cut,
            total, n);
    }

    // Puts the name's letters on the caption's first line, centred, the space hidden. The game puts each letter its own
    // width after the one before it.
    void PlaceLetters(uint32_t art, std::string_view text)
    {
        const uint32_t letters = Member(art, "mm name text chars");
        uint32_t* seen = g_seen;
        float* width = g_width;
        uint32_t list[24];
        uint32_t n = 0;
        for (uint32_t k = 0; n < 24; k++)
        {
            const uint32_t it = Item(letters, k);
            if (it == 0)
                break;
            if (W(it) != ActorVtable || !NameOf(it).starts_with("3d Font Letter"))
                continue;
            if (seen[n] != it || W(it + ActorOffset) != g_wrote[n])
            {
                seen[n] = it;
                width[n] = n == 0 ? 0.175f : -F(it + ActorOffset);
            }
            list[n++] = it;
        }
        if (n != text.size())
            return;
        float total = 0;
        for (uint32_t k = 0; k < n; k++)
            total += width[k];
        for (uint32_t k = 0; k < n; k++)
        {
            // Each letter hangs from the one before it, by its width grown from the game's size (25) to ours: an
            // offset is not scaled with the letter. The first hangs from the caption, whose unit is as much smaller.
            constexpr float Grow = LetterScale / 25;
            const float x = k == 0 ? -total / 2 * Grow * Grow : width[k] * Grow;
            g_wrote[k] = std::bit_cast<uint32_t>(x);
            g_memory.Write<uint32_t>(list[k] + ActorOffset, g_wrote[k]);
            g_memory.Write<uint32_t>(list[k] + ActorOffset + 4, std::bit_cast<uint32_t>(k == 0 ? LetterRise : 0.0f));
            g_memory.Write<uint32_t>(list[k] + ActorOffset + 8, 0);
            const float scale = text[k] == ' ' ? 0.0f : LetterScale;
            for (uint32_t c = 0; c < 3; c++)
                g_memory.Write<uint32_t>(list[k] + ActorScale + 4 * c, std::bit_cast<uint32_t>(scale));
        }
    }

    // The game's text language (+12 of its language object, an IG_CORE_LANGUAGE value).
    std::string_view Text(int player)
    {
        const uint32_t app = W(game::LanguageAppObject);
        return trapteam::PlayerLine(app != 0 ? W(app + 12) : 0, player);
    }
}

uint32_t trapteam::CaptionNameOp(uint32_t op)
{
    const uint32_t path = W(op + 0x1C), macro = W(W(path + ListItems));
    if (W(macro) != MacroVtable || NameOf(macro) != "mmsky4 - Handle Unjoin")
        return op;
    const portalprompt::Prompt prompt = ReadPortalPrompt();
    if (prompt.kind != portalprompt::Kind::Player || prompt.player < 3 || g_shownFor == prompt.player)
        return op;
    if (g_unknown)
        return op;
    const uint32_t base = op - UnjoinAt, villain = base + VillainNameAt, at = base + AtActorAt, name = W(at);
    const uint32_t items = W(W(W(CurrentScript) + 0x14) + 0x14), i = W(ScriptPc) - 1;
    const bool found = W(items + 4 * i) == op && W(villain) == W(op) &&
                       NameOf(W(W(W(villain + 0x1C) + ListItems))) == "mmsky4 - update villain name" &&
                       IsParameter(base + SeqParamAt, "mm seq data") && IsParameter(base + ToyParamAt, "toy obj def") &&
                       IsParameter(base + ForceParamAt, "force string") &&
                       IsParameter(base + SeqRefValueAt - 0x48, "mm seq data ref") &&
                       NameAt(name, VariableName) == "mm skylander name" && Art(base) != 0;
    uint32_t textPrompt = 0; // the variable 'mm text prompt', found next to 'mm skylander name'
    for (uint32_t p = name - 0x4000; found && p < name + 0x4000 && textPrompt == 0; p += 4)
        if (W(p) == W(name) && NameAt(p, VariableName) == "mm text prompt")
            textPrompt = p;
    if (textPrompt == 0)
    {
        fprintf(stderr, "[players] portal text: the menu script is not the one known, ours drawn flat\n");
        g_unknown = true;
        return op;
    }
    g_shownFor = prompt.player;
    g_base = base;
    g_art = Art(base);
    g_making = true;
    // 'update villain name' run in place of 'Handle Unjoin' (which runs on the next frame), with this screen's
    // 'mm seq data', its letters made at the caption instead of behind the Skylander's rig.
    Poke(base + SeqParamAt + 0x30, base + SeqRefValueAt);
    Poke(items + 4 * (i + 2), base + SeqParamAt);
    Poke(items + 4 * (i + 3), base + ToyParamAt);
    Poke(items + 4 * (i + 4), base + ForceParamAt);
    Poke(at, textPrompt);
    fprintf(stderr, "[players] portal text: Player %d's name made in 3D\n", prompt.player);
    return villain;
}

void trapteam::CaptionNameSet(uint32_t op)
{
    if (!g_making || op != g_base + NameSetAt)
        return;
    static uint32_t strings[2][32]; // per player and language: made once
    const uint32_t app = W(game::LanguageAppObject), language = app != 0 ? std::min(W(app + 12), 31u) : 0;
    uint32_t& made = strings[g_shownFor == 4][language];
    if (made == 0)
        made = MakeString(Text(g_shownFor));
    const uint32_t value = VariableValue(W(W(W(op + 0x1C) + ListItems)));
    if (W(value) == ReferenceVtable)
        g_memory.Write<uint32_t>(value + ReferenceTarget, made);
}

void trapteam::CaptionNameStep()
{
    while (g_patchCount > 0)
    {
        const Patch p = g_patches[--g_patchCount];
        g_memory.Write<uint32_t>(p.at, p.was);
    }
    g_making = false;
    if (g_shownFor == 0)
        return;
    const portalprompt::Prompt prompt = ReadPortalPrompt();
    if (prompt.kind != portalprompt::Kind::Player || prompt.player != g_shownFor)
    {
        g_shownFor = 0;
        std::fill(std::begin(g_seen), std::end(g_seen), 0);
        RestoreLineOne();
        return;
    }
    const uint32_t art = g_art, caption = Target(Member(art, "mm text prompt"));
    if (W(caption) != ActorVtable)
        return;
    PlaceLetters(art, Text(g_shownFor));
    CutLineOne(caption);
}

bool trapteam::CaptionNameFlat() { return g_unknown; }
