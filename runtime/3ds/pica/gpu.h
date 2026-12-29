#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <unordered_map>
#include <vector>

namespace ctr::pica
{
    using Memory = std::function<uint8_t*(uint32_t, size_t)>;
    using Vec = std::array<float, 4>;
    using Colour = std::array<uint8_t, 4>;
    float Float24(uint32_t value);
    uint32_t Morton(unsigned x, unsigned y, unsigned width);
    unsigned PixelBytes(uint32_t format);
    Colour DecodeColour(const uint8_t* data, uint32_t format);
    void EncodeColour(uint8_t* data, uint32_t format, Colour colour);
    bool DecodeTexel(const uint8_t* data, size_t size, unsigned width, unsigned height, uint32_t format, unsigned x,
        unsigned y, Colour& colour);

    struct Shader
    {
        std::array<uint32_t, 4096> code{};
        std::array<uint32_t, 128> descriptors{};
        std::array<Vec, 96> floats{};
        std::array<std::array<uint8_t, 4>, 4> integers{};
        uint16_t booleans = 0;
        bool Run(const std::array<Vec, 16>& input, std::array<Vec, 16>& output, uint32_t entry) const;
    };

    class Gpu
    {
    public:
        explicit Gpu(Memory memory);
        ~Gpu();
        Gpu(const Gpu&) = delete;
        Gpu& operator=(const Gpu&) = delete;
        void RunCommandList(uint32_t physical, uint32_t size, const uint8_t* data = nullptr);
        void MemoryFill(uint32_t start, uint32_t end, uint32_t value, uint32_t control);
        void DisplayTransfer(
            uint32_t input, uint32_t output, uint32_t inputDimensions, uint32_t outputDimensions, uint32_t flags);
        void TextureCopy(uint32_t input, uint32_t output, uint32_t size, uint32_t inputDimensions,
            uint32_t outputDimensions, uint32_t flags);
        bool DecodeScreen(uint32_t physical, uint32_t format, uint32_t stride, int width, int height, uint32_t* rgba);
        uint32_t Register(unsigned id) const { return id < m_regs.size() ? m_regs[id] : 0; }
        uint64_t Draws() const { return m_draws; }
        uint64_t Faults() const { return m_faults; }

    private:
        struct Vertex
        {
            Vec position{}, colour{};
            std::array<Vec, 3> uv{};
        };
        Memory m_memory;
        std::array<uint32_t, 0x300> m_regs{};
        Shader m_shader;
        std::array<Vec, 16> m_fixed{}, m_immediate{};
        std::array<uint32_t, 4> m_uniformUpload{};
        std::array<uint32_t, 3> m_fixedUpload{};
        unsigned m_uniformWords = 0, m_fixedWords = 0, m_immediateIndex = 0;
        std::array<Vertex, 3> m_primitive{};
        // A draw runs the shader once per distinct vertex (a mesh reuses most of its indices), on every thread:
        // m_order holds the vertices to shade, m_slot an index's place in it (valid when m_slotTag is this draw).
        enum Shaded : uint8_t
        {
            Ok,
            Unmapped,
            Failed,
            Infinite
        };
        std::vector<uint32_t> m_order, m_slot;
        std::vector<uint64_t> m_slotTag;
        std::vector<Vertex> m_shaded;
        std::vector<uint8_t> m_status;
        uint32_t m_vertexCount = 0;
        uint64_t m_draws = 0, m_faults = 0;
        // The fragment lighting's colour for the draw, the same for every fragment (FlatLight).
        Colour m_lit{};
        uint32_t m_warned = 0;
        uint8_t* Map(uint64_t address, uint64_t size) const;
        void Write(unsigned id, uint32_t value, uint32_t mask);
        void Draw(bool indexed);
        Shaded Shade(uint32_t index, Vertex& vertex) const;
        Shaded Transform(const std::array<Vec, 16>& attributes, Vertex& vertex) const;
        void Submit(const Vertex& vertex);
        void Triangle(const Vertex& a, const Vertex& b, const Vertex& c);
        // The triangles of one draw, clipped, rasterized together by Flush in bands of 8 rows, one band per thread.
        // A pixel's triangles still reach it in order, as each thread keeps the order of the batch.
        std::vector<std::array<Vertex, 3>> m_batch;
        struct Workers;
        std::unique_ptr<Workers> m_workers;
        void Flush();
        // Runs work(band) for every band in 0 to Bands() - 1 at once, and returns when all are done.
        void Parallel(const std::function<void(unsigned)>& work);
        unsigned Bands() const;
        // A texture unit's state, and the colour and depth buffers', read once per triangle rather than per fragment.
        struct Texture
        {
            const uint8_t* data = nullptr; // nullptr: the unit is off, or the combiner does not read it
            uint64_t size = 0;
            unsigned width = 0, height = 0, format = 0;
            uint32_t config = 0, border = 0;
            const Colour* texels = nullptr; // decoded, row 0 at the top as in memory; nullptr: read from data
        };
        // Decoded textures by address, format and size, decoded again when their bytes change.
        struct Decoded
        {
            uint64_t hash = 0;
            std::vector<Colour> texels;
        };
        std::unordered_map<uint64_t, Decoded> m_decoded;
        size_t m_decodedBytes = 0;
        const Colour* Decode(const Texture& texture);
        struct Target
        {
            uint8_t* colour = nullptr;
            uint8_t* depth = nullptr; // nullptr when neither the depth test, its writes nor the stencil need it
            unsigned width = 0, height = 0, format = 0, bytes = 0, depthFormat = 0, depthBytes = 0;
        };
        Texture Prepare(unsigned unit);
        static Colour Sample(const Texture& texture, float u, float v);
        // The texture units the colour combiner reads, a bit each.
        unsigned UsedTextures() const;
        // The texture combiner's six stages, decoded once per batch: the sources index Combine's inputs (0 primary,
        // 1 lit, 2-4 textures, 5 buffer, 6 constant, 7 previous, 8 zero); a channel of 4 keeps the colour whole.
        struct Stage
        {
            bool skip = false, bufferRgb = false, bufferAlpha = false, alphaFromRed = false;
            uint8_t rgbSource[3]{}, alphaSource[3]{}, rgbChannel[3]{}, alphaChannel[3]{};
            bool rgbInvert[3]{}, alphaInvert[3]{};
            uint8_t rgbFunction = 0, alphaFunction = 0, rgbScale = 0, alphaScale = 0;
            Colour constant{};
        };
        std::array<Stage, 6> m_stages{};
        Colour m_buffer{};
        void PrepareCombiner();
        Colour Combine(Colour primary, const std::array<Colour, 3>& textures) const;
        // The lights' colour as if every surface faced them half way: no normals, no tables, no specular.
        Colour FlatLight() const;
        Target PrepareTarget();
        void Raster(const Vertex& a, const Vertex& b, const Vertex& c, const Target& target,
            const std::array<Texture, 3>& units, unsigned band, unsigned bands);
        // Whether the depth test alone already rejects the fragment (no alpha or stencil test that could act first).
        bool Hidden(const Target& target, unsigned x, unsigned y, float depth) const;
        void Fragment(const Target& target, unsigned x, unsigned y, float depth, Colour colour);
        void Warn(unsigned bit, const char* text);
    };
}
