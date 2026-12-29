// The prompts that float in the levels (models/UI/ButtonPrompt), for the device in use. A model is a white button and the
// letters on it, in geometry of a plain colour: no texture holds the button. As a model loads, its letters are folded away
// and its button gets a texture of ours (prompts.h), whose picture follows the device like the fonts' (glyphs.cpp).
// The right stick's prompts have no letters, and the Wii Remote's and the Classic Controller's are never shown: the game's.
#include "prompts.h"
#include "alchemy/wiiu/engine.h"
#include "wii/glyphs.h"
#include "wiiu/guest.h"
#include "wiiu/surface/surface.h"
#include <algorithm>
#include <bit>
#include <cstdio>
#include <mutex>

namespace
{
    struct Prompt
    {
        std::string_view materials; // the namespace of the model's materials, which no other model has
        uint8_t picture;
        bool turned = false; // modelled upside down
    };
    constexpr Prompt Prompts[] = {
        { "a_upper_materials,a_upper,3", 0 },
        { "a_upper_hold_materials,a_upper_hold,3", 0 },
        { "b_upper_materials,b_upper,3", 1 },
        { "x_upper_materials,x_upper,3", 2 },
        { "y_upper_materials,y_upper,3", 3 },
        { "r_pro3_materials,r,3", 4, true },
        { "r_pro4_materials,r_pro,3", 5 },
        { "lt_gamepad_wiiu_materials,lt_gamepad_wiiu,e", 6 },
        { "lt_pro_wiiu_materials,lt_pro_wiiu,a", 7 },
    };

    // igModelData, igModelDrawCallData, igGraphicsVertexBuffer and its igVertexBuffer (the index buffers' alike), the data
    // of an igHandle, igGraphicsMaterial, igMemoryCommandStream.
    constexpr uint32_t ModelCallCount = 0x48, ModelCalls = 0x50;
    constexpr uint32_t CallMin = 0x10, CallMax = 0x20, CallMaterial = 0x30, CallVertices = 0x34, CallIndices = 0x38;
    constexpr uint32_t GraphicsBuffer = 0xC, BufferCount = 8, BufferMemory = 0x14, BufferFormat = 0x18, FormatSize = 8;
    constexpr uint32_t HandleNamespace = 0xC, HandleObject = 0x14;
    constexpr uint32_t MaterialState = 0x24, StreamData = 0x24;
    constexpr uint32_t SetPixelTexture = 0xE; // the command, its texture, its unit
    // A prompt's vertex: the position as four 16-bit integers, the last their divisor; the normal; a colour in most; the
    // texture's coordinates as halves; the tangent.
    constexpr uint32_t VertexSize = 20, ColouredVertexSize = 24, VertexEnd = 8;
    // igCafeTextureResource: a GX2Texture at 4, then the memory it owns.
    constexpr uint32_t ResourceSize = 0xB4, ResourceTexture = 4, ResourceBytes = 0xA4, ResourceMemory = 0xA8;

    uint32_t Word(uint32_t address) { return g_memory.Read<uint32_t>(address); }
    float Float(uint32_t address) { return std::bit_cast<float>(Word(address)); }

    // A half of 0 to 1.
    constexpr uint16_t Half(float value)
    {
        return value < 0x1p-14f ? 0 : uint16_t((std::bit_cast<uint32_t>(value) - 0x38000000 + 0x1000) >> 13);
    }
    static_assert(Half(-0.001f) == 0 && Half(0.25f) == 0x3400 && Half(0.75f) == 0x3A00 && Half(1.0f) == 0x3C00);

    static_assert(std::ranges::all_of(superchargers::PromptPictures, [](const superchargers::PromptPicture& picture) {
        return picture.width % 64 == 0 && picture.cell.x1 < picture.width && picture.cell.y1 < picture.height;
    }));

    // The guest texture of a picture, made on the model of one of the game's.
    uint32_t PictureTexture(size_t index, uint32_t like)
    {
        static std::mutex mutex; // the threads that load
        std::lock_guard guard(mutex);
        static uint32_t textures[std::size(superchargers::PromptPictures)];
        uint32_t& texture = textures[index];
        if (texture != 0)
            return texture;
        const superchargers::PromptPicture& picture = superchargers::PromptPictures[index];
        const uint32_t bytes = picture.width * picture.height * 4u;
        const uint32_t image = g_memory.SystemAlloc(bytes, 0x100);
        const uint32_t texel = superchargers::PromptTexel(index);
        for (uint32_t offset = 0; offset < bytes; offset += 4)
            memcpy(g_memory.Translate(image + offset), &texel, 4);

        texture = g_memory.SystemAlloc(ResourceSize, 0x10);
        for (uint32_t offset = 0; offset < ResourceSize; offset += 4)
            g_memory.Write<uint32_t>(texture + offset, Word(like + offset));
        constexpr uint32_t Rgba8 = 0x1A;
        wiiu::surface::Write(texture + ResourceTexture, { .dim = wiiu::surface::Dim2D,
                                                            .width = picture.width,
                                                            .height = picture.height,
                                                            .depth = 1,
                                                            .mipLevels = 1,
                                                            .format = Rgba8,
                                                            .use = 1,
                                                            .imageSize = bytes,
                                                            .image = image,
                                                            .tileMode = wiiu::surface::TileLinearAligned,
                                                            .alignment = 0x100,
                                                            .pitch = picture.width });
        const uint32_t view[] = { 0, 1, 0, 1, 0x00010203 }; // levels, slices, components
        for (uint32_t i = 0; i < std::size(view); i++)
            g_memory.Write<uint32_t>(texture + ResourceTexture + wiiu::surface::GuestSurfaceSize + i * 4, view[i]);
        g_memory.Write<uint32_t>(texture + ResourceBytes, bytes);
        g_memory.Write<uint32_t>(texture + ResourceMemory, image);
        return texture;
    }

    // `change` gets the address and the count of the elements of a draw call's vertex or index buffer.
    template <class Change>
    void ChangeBuffer(PPCContext& ctx, uint8_t* base, uint32_t graphicsBuffer, Change change)
    {
        thread_local const uint32_t memory = g_memory.SystemAlloc(8); // igMemory: its size, its address
        static const uint32_t lock = wiiu::SymbolAddress("lockMemory__42igSmartHandle__tm__18_Q2_4Core8igMemory__"
                                                         "SCFRQ2_4Core8igMemoryQ2_4Core14igBlockingType");
        static const uint32_t unlock =
            wiiu::SymbolAddress("unlockMemory__42igSmartHandle__tm__18_Q2_4Core8igMemory__SCFv");
        const uint32_t buffer = Word(graphicsBuffer + GraphicsBuffer), handle = buffer + BufferMemory;
        if (wiiu::CallGuest(ctx, base, lock, { handle, memory, 1 }) != 0)
            return;
        change(Word(memory + 4), Word(buffer + BufferCount));
        wiiu::CallGuest(ctx, base, unlock, { handle });
    }

    void Dress(PPCContext& ctx, uint8_t* base, const Prompt& prompt, uint32_t calls, uint32_t count)
    {
        auto width = [](uint32_t call) { return Float(call + CallMax) - Float(call + CallMin); };
        uint32_t button = Word(calls); // the widest
        for (uint32_t i = 1; i < count; i++)
            if (width(Word(calls + i * 4)) > width(button))
                button = Word(calls + i * 4);

        const uint32_t vertices = Word(Word(button + CallVertices) + GraphicsBuffer);
        const uint32_t vertexSize = Word(Word(vertices + BufferFormat) + FormatSize);
        const uint32_t material = Word(Word(button + CallMaterial) + HandleObject);
        const uint32_t commands = material != 0 ? Word(Word(material + MaterialState) + StreamData) : 0;
        if (commands == 0 || Word(commands) != SetPixelTexture || Word(commands + 4) == 0 || Word(commands + 8) != 0 ||
            (vertexSize != VertexSize && vertexSize != ColouredVertexSize))
        {
            fprintf(stderr, "[glyphs] the prompt %.*s is not made as expected: it stays the game's\n",
                int(prompt.materials.size()), prompt.materials.data());
            return;
        }
        g_memory.Write<uint32_t>(commands + 4, PictureTexture(prompt.picture, Word(commands + 4)));

        // The whole picture on the button, seen from the front.
        const float left = Float(button + CallMin), right = Float(button + CallMax);
        const float bottom = Float(button + CallMin + 4), top = Float(button + CallMax + 4);
        ChangeBuffer(ctx, base, Word(button + CallVertices), [&](uint32_t vertex, uint32_t vertexCount) {
            for (; vertexCount > 0; vertexCount--, vertex += vertexSize)
            {
                const float scale = 1.0f / float(g_memory.Read<int16_t>(vertex + 6));
                const float u = (float(g_memory.Read<int16_t>(vertex)) * scale - left) / (right - left);
                const float v = (top - float(g_memory.Read<int16_t>(vertex + 2)) * scale) / (top - bottom);
                const uint32_t uv = vertex + vertexSize - VertexEnd;
                g_memory.Write<uint16_t>(uv, Half(prompt.turned ? 1 - u : u));
                g_memory.Write<uint16_t>(uv + 2, Half(prompt.turned ? 1 - v : v));
            }
        });
        // The letters: triangles of one point.
        for (uint32_t i = 0; i < count; i++)
            if (Word(calls + i * 4) != button)
                ChangeBuffer(ctx, base, Word(Word(calls + i * 4) + CallIndices),
                    [](uint32_t index, uint32_t indexCount) { memset(g_memory.Translate(index), 0, indexCount * 2); });
    }
}

// A model has just been read from its file; the original makes its buffers for the GPU.
WIIU_ORIGINAL(postFileRead__Q2_6Render11igModelDataFv);
WIIU_HOOK(postFileRead__Q2_6Render11igModelDataFv)
{
    const uint32_t model = ctx.r3.u32, count = Word(model + ModelCallCount), calls = Word(model + ModelCalls);
    const uint32_t handle = count > 1 ? Word(Word(calls) + CallMaterial) : 0;
    if (handle != 0 && wii::glyphs::Drawn())
        for (const Prompt& prompt : Prompts)
            if (alchemy::Text(Word(handle + HandleNamespace)) == prompt.materials)
                Dress(ctx, base, prompt, calls, count);
    WIIU_CALL_ORIGINAL(postFileRead__Q2_6Render11igModelDataFv);
}
