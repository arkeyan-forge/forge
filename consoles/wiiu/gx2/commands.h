#pragma once

// The GX2 commands. The answers to the GX2 calls turn each into a few words of ours: executed at once, or, between
// GX2BeginDisplayListEx and GX2EndDisplayList, written into the game's own display list memory, which it measures,
// copies and calls later. What a call points at and may change or free afterwards (texture, target, sampler and shader
// structures) is interned at the call: the word is its number. Uniform registers are copied at the call; vertex, index
// and texture memory is read at the draw, as the console's GPU does.
#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <memory>
#include <mutex>
#include <type_traits>
#include <unordered_map>
#include <vector>

namespace wiiu::gx2
{
    enum class Op : uint8_t
    {
        Nop, // also a display list's padding: a zero word
        CallList,     // address, bytes
        Context,      // address: 0 none, else the context state to restore and shadow into
        SetupContext, // address: defaults, then restored
        DefaultState,
        VertexUniforms, // extra: none; first register word, then the guest's words
        PixelUniforms,
        VertexUniformBlock, // extra: slot; size, address
        PixelUniformBlock,
        AttribBuffer, // extra: slot; size, stride, address
        FetchShader,  // number
        VertexShader,
        PixelShader,
        VertexTexture, // extra: slot; number
        PixelTexture,
        VertexSampler, // extra: slot; the three words of the sampler
        PixelSampler,
        ColorBuffer, // extra: slot; number
        DepthBuffer,
        Viewport, // six floats
        Scissor,  // x | y << 16, width | height << 16
        DepthRange, // two floats: the viewport's depth scale and offset, in place of its near and far
        ClipControl, // bit 0 raster, 1 z clip, 2 half z
        AlphaTest,   // function | enable << 3, reference
        BlendControl, // extra: target; packed
        ColorControl, // rop | blend enables << 8 | multi write << 16 | colour write << 17
        ChannelMasks, // four bits a target
        DepthStencil, // packed
        StencilMask,  // two words: read, write, reference of the front, then of the back
        Polygon,      // packed
        PolygonOffset, // five floats
        Draw,          // extra: primitive; count, first, instances
        DrawIndexed,   // extra: primitive; count, type, address, first, instances
        ClearColor,    // number, four floats
        ClearDepth,    // extra: flags; number, depth, stencil
        CopyToScan,    // extra: target; number
        DepthToTexture, // the numbers of the depth buffer and of the destination
        CopySurface,    // the numbers of the source and destination
        CopySurfaceEx,  // the same, then six words a rectangle: source left, top, right, bottom, destination x, y
        Invalidate,    // mode, address, size
        SampleClock,   // address
        Count
    };

    constexpr uint32_t Header(Op op, uint32_t extra, uint32_t words)
    {
        return uint32_t(op) << 24 | (extra & 0xFF) << 16 | (words & 0xFFFF);
    }
    constexpr Op OpOf(uint32_t header) { return Op(header >> 24); }
    constexpr uint32_t ExtraOf(uint32_t header) { return (header >> 16) & 0xFF; }
    constexpr uint32_t WordsOf(uint32_t header) { return header & 0xFFFF; }

    // A display list being recorded, by the thread that began it.
    struct Recorder
    {
        uint8_t* memory = nullptr; // host address of the guest's buffer
        uint32_t capacity = 0, used = 0; // bytes
        bool overflowed = false;

        bool Active() const { return memory != nullptr; }
        void Begin(uint8_t* buffer, uint32_t bytes);
        // False when it does not fit: the rest of the list is dropped (logged once).
        bool Write(const uint32_t* words, uint32_t count);
        // Pads to 32 bytes with zeros; the bytes used, 0 for an empty list.
        uint32_t End();
    };
    extern thread_local Recorder t_recorder;

    // Calls `visit(header, words)` for each command of a list; false when the list is malformed (`bytes` need not be
    // aligned to a command: a list of another program or a torn one stops there).
    template <typename Visit>
    bool ForEachCommand(const uint8_t* list, uint32_t bytes, Visit&& visit)
    {
        const auto words = reinterpret_cast<const uint32_t*>(list);
        const uint32_t count = bytes / 4;
        for (uint32_t i = 0; i < count;)
        {
            const uint32_t header = words[i];
            if (header == 0)
            {
                i++;
                continue;
            }
            const uint32_t length = WordsOf(header);
            if ((header >> 24) >= uint32_t(Op::Count) || i + 1 + length > count)
                return false;
            visit(header, words + i + 1);
            i += 1 + length;
        }
        return true;
    }

    // A game may bring a list of its own in the console's format: writes to the GPU's registers. Calls
    // `visit(register, value)` for each; false when the list is not one, or not only that.
    template <typename Visit>
    bool ForEachRegister(const uint8_t* list, uint32_t bytes, Visit&& visit)
    {
        const auto word = [&](uint32_t i) {
            const uint8_t* b = list + size_t(i) * 4;
            // NOLINTNEXTLINE(clang-analyzer-core.UndefinedBinaryOperatorResult)
            return uint32_t(b[0]) << 24 | uint32_t(b[1]) << 16 | uint32_t(b[2]) << 8 | b[3];
        };
        const uint32_t count = bytes / 4;
        for (uint32_t i = 0; i < count;)
        {
            // Type 3, "set context registers": the first register's number, then the values.
            const uint32_t header = word(i), length = ((header >> 16) & 0x3FFF) + 1;
            if ((header & 0xC000FF00) != 0xC0006900 || length < 2 || length > count - i - 1)
                return false;
            for (uint32_t k = 0; k + 1 < length; k++)
                visit(word(i + 1) + k, word(i + 2 + k));
            i += 1 + length;
        }
        return count != 0;
    }
    namespace hardware
    {
        constexpr uint32_t DepthScale = 0x113, DepthOffset = 0x114, ClipControl = 0x204;
        // The register's bits as Op::ClipControl's.
        constexpr uint32_t ClipBits(uint32_t value)
        {
            return ((value >> 22 & 1) != 0 ? 0 : 1) | ((value >> 26 & 3) != 0 ? 0 : 2) |
                   ((value >> 19 & 1) != 0 ? 4 : 0);
        }
    }

    // Values numbered from 1, equal ones sharing a number, never freed: a game has a few thousand textures, targets
    // and shaders. Any thread adds; reading a number takes no lock.
    template <typename T>
    class Interner
    {
        static_assert(
            std::has_unique_object_representations_v<T>, "compared and hashed as bytes: no padding, no float");

    public:
        uint32_t Add(const T& value)
        {
            const uint64_t hash = Hash(value);
            std::lock_guard lock(m_mutex);
            for (auto [it, end] = m_numbers.equal_range(hash); it != end; ++it)
                if (memcmp(&Get(it->second), &value, sizeof(T)) == 0)
                    return it->second;
            const uint32_t index = m_count;
            if (index / ChunkSize >= m_chunks.size())
                return 0;
            T* chunk = m_chunks[index / ChunkSize].load(std::memory_order_relaxed);
            if (chunk == nullptr)
            {
                m_storage.push_back(std::make_unique<T[]>(ChunkSize));
                chunk = m_storage.back().get();
                m_chunks[index / ChunkSize].store(chunk, std::memory_order_release);
            }
            chunk[index % ChunkSize] = value;
            m_numbers.emplace(hash, ++m_count);
            return m_count;
        }
        const T& Get(uint32_t number) const
        {
            return m_chunks[(number - 1) / ChunkSize].load(std::memory_order_acquire)[(number - 1) % ChunkSize];
        }
        uint32_t Count() const { return m_count; }

    private:
        static constexpr uint32_t ChunkSize = 256;
        static uint64_t Hash(const T& value)
        {
            uint64_t hash = 0xCBF29CE484222325ull;
            uint32_t words[sizeof(T) / 4];
            memcpy(words, &value, sizeof(words));
            for (uint32_t word : words)
                hash = (hash ^ word) * 0x100000001B3ull, hash ^= hash >> 29;
            return hash;
        }

        std::mutex m_mutex;
        std::unordered_multimap<uint64_t, uint32_t> m_numbers;
        std::array<std::atomic<T*>, 4096> m_chunks{};
        std::vector<std::unique_ptr<T[]>> m_storage;
        std::atomic<uint32_t> m_count = 0;
    };

    // GX2SetBlendControl's arguments in one word (5 bits a factor, 3 an operation).
    struct BlendControl
    {
        uint32_t colorSource, colorTarget, colorOp, separateAlpha, alphaSource, alphaTarget, alphaOp;

        uint32_t Pack() const
        {
            return (colorSource & 31) | (colorTarget & 31) << 5 | (colorOp & 7) << 10 | (alphaSource & 31) << 13 |
                   (alphaTarget & 31) << 18 | (alphaOp & 7) << 23 | (separateAlpha & 1) << 26;
        }
        static BlendControl Unpack(uint32_t word)
        {
            return { word & 31, (word >> 5) & 31, (word >> 10) & 7, (word >> 26) & 1, (word >> 13) & 31,
                (word >> 18) & 31, (word >> 23) & 7 };
        }
    };

    // GX2SetDepthStencilControl's thirteen arguments in one word, in their order: 1 1 3 1 1, then 3 bits each.
    struct DepthStencil
    {
        uint32_t depthTest, depthWrite, depthFunction, stencilTest, backStencil;
        uint32_t frontFunction, frontPass, frontDepthFail, frontFail;
        uint32_t backFunction, backPass, backDepthFail, backFail;

        uint32_t Pack() const
        {
            return (depthTest & 1) | (depthWrite & 1) << 1 | (depthFunction & 7) << 2 | (stencilTest & 1) << 5 |
                   (backStencil & 1) << 6 | (frontFunction & 7) << 7 | (frontPass & 7) << 10 |
                   (frontDepthFail & 7) << 13 | (frontFail & 7) << 16 | (backFunction & 7) << 19 |
                   (backPass & 7) << 22 | (backDepthFail & 7) << 25 | (backFail & 7) << 28;
        }
        static DepthStencil Unpack(uint32_t w)
        {
            return { w & 1, (w >> 1) & 1, (w >> 2) & 7, (w >> 5) & 1, (w >> 6) & 1, (w >> 7) & 7, (w >> 10) & 7,
                (w >> 13) & 7, (w >> 16) & 7, (w >> 19) & 7, (w >> 22) & 7, (w >> 25) & 7, (w >> 28) & 7 };
        }
    };

    // GX2SetPolygonControl's nine arguments: front face, the two culls, polygon mode on, front and back modes, the
    // offsets of front and back faces and of points and lines.
    struct PolygonControl
    {
        uint32_t clockwise, cullFront, cullBack, mode, frontMode, backMode, offsetFront, offsetBack, offsetLines;

        uint32_t Pack() const
        {
            return (clockwise & 1) | (cullFront & 1) << 1 | (cullBack & 1) << 2 | (mode & 1) << 3 |
                   (frontMode & 3) << 4 | (backMode & 3) << 6 | (offsetFront & 1) << 8 | (offsetBack & 1) << 9 |
                   (offsetLines & 1) << 10;
        }
        static PolygonControl Unpack(uint32_t w)
        {
            return { w & 1, (w >> 1) & 1, (w >> 2) & 1, (w >> 3) & 1, (w >> 4) & 3, (w >> 6) & 3, (w >> 8) & 1,
                (w >> 9) & 1, (w >> 10) & 1 };
        }
    };
}
