#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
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
    uint64_t TextureSize(unsigned width, unsigned height, uint32_t format); // 0: no such format
    // The whole texture, rows as in memory; `data` holds TextureSize bytes, `out` width * height texels.
    void DecodeTexture(const uint8_t* data, unsigned width, unsigned height, uint32_t format, Colour* out);

    // The vertex program. Its instructions and operand descriptors are taken apart as they are written: a game writes
    // them once and runs them for every vertex.
    class Shader
    {
    public:
        std::array<Vec, 96> floats{};
        std::array<std::array<uint8_t, 4>, 4> integers{};
        uint16_t booleans = 0;
        void SetCode(unsigned index, uint32_t word);
        void SetDescriptor(unsigned index, uint32_t value);
        // Up to four vertices at once. Returns a bit for each, 0 where the program failed.
        unsigned Run(
            const std::array<Vec, 16>* input, std::array<Vec, 16>* output, unsigned count, uint32_t entry) const;

    private:
        // The operations as the console numbers them, these two standing for a range each.
        static constexpr uint8_t MultiplyAdd = 0x30, CompareXy = 0x31;
        struct Instruction
        {
            uint32_t word = 0;
            uint8_t operation = 0, descriptor = 0, destination = 0;
            uint8_t source[3]{}, offset[3]{}; // offset: the address register added to a constant's number, 0 none
        };
        struct Descriptor
        {
            uint32_t negate[3]{}; // the sign bit
            uint8_t write = 0;    // a bit per component of the result
            uint8_t select[3][4]{};
        };
        bool Run(const std::array<Vec, 16>* input, std::array<Vec, 16>* output, unsigned count, uint32_t entry,
            unsigned& ran) const;
        std::array<Instruction, 4096> m_code{};
        std::array<Descriptor, 128> m_descriptors{};
    };

    // A vertex as the program leaves it, laid out as the host's renderer takes it (gpu/pica.h).
    struct Vertex
    {
        Vec position{ 1, 1, 1, 1 }, colour{ 1, 1, 1, 1 }, quaternion{ 0, 0, 0, 1 };
        std::array<float, 3> view{ 0, 0, 1 }, uv0{ 0, 0, 1 };
        Vec uv12{};
    };

    // A light table's entry as the shader reads it: the value in 12 bits, then the difference to the next entry, signed,
    // in the same unit. The console's is a sign and 11 bits of twice that unit.
    constexpr uint32_t LightEntry(uint32_t written)
    {
        const int32_t step = int32_t((written >> 12) & 2047) * ((written >> 23) & 1 ? -2 : 2);
        return (written & 4095) | (uint32_t(step) & 0x1fff) << 12;
    }

    // The lights' tables (24 of 256 entries, LightEntry), then the fog's 128 as the registers' data port fills them.
    struct Tables
    {
        static constexpr unsigned Fog = 24 * 256;
        std::array<uint32_t, 24 * 256 + 128> entries{};
        uint64_t version = 1; // changes with the entries
    };

    using Registers = std::array<uint32_t, 0x300>;
    // The first register of a combiner stage, and of a texture unit.
    constexpr unsigned StageRegister(unsigned stage) { return stage < 4 ? 0xc0 + stage * 8 : 0xf0 + (stage - 4) * 8; }
    constexpr unsigned TextureRegister(unsigned unit) { return unit == 0 ? 0x81 : unit == 1 ? 0x91 : 0x99; }
    constexpr unsigned TextureFormatRegister(unsigned unit) { return unit == 0 ? 0x8e : unit == 1 ? 0x96 : 0x9e; }
    // Whether the stage hands the previous one's colour on unchanged: the stages a game leaves unused, a tint or lights
    // that are off.
    bool StagePasses(const Registers& registers, unsigned stage);
    // What the host's short shader (gpu/shaders/pica_fragment.h) draws: a stage that takes whole colours, of two textures
    // at most, then up to three that only multiply.
    enum PlainSource : uint32_t
    {
        PlainInterpolated,
        PlainTexture,
        PlainConstant,
        PlainZero,
        PlainOne,
        PlainSecond, // the other texture
    };
    struct PlainStage
    {
        uint32_t operands = 0; // 4 bits each, the colour's three then the alpha's: PlainSource
        uint32_t factors = 0;  // of each product, the colour's PlainSource then the alpha's
        unsigned unit[2] = {}, images = 0, products = 0;

        // Whether the next stage only multiplies: then it is one of the products.
        bool Multiply(uint32_t sources, uint32_t operands, uint32_t functions);
        std::optional<uint32_t> Source(uint32_t source); // the PlainSource of a combiner's
    };
    std::optional<PlainStage> Plain(uint32_t sources, uint32_t operands, uint32_t functions);
    // The texture units the colour combiner reads, a bit each.
    unsigned UsedTextures(const Registers& registers);

    // A display transfer's or a texture copy's rectangle, in pixels of buffers that start at `input` and `output`.
    struct Transfer
    {
        uint32_t input = 0, output = 0;
        unsigned inputWidth = 0, inputHeight = 0, inputFormat = 0;
        unsigned width = 0, height = 0, outputFormat = 0; // the result's
        unsigned scaleX = 1, scaleY = 1; // input pixels averaged into one
        bool linearInput = false, linearOutput = false, flip = false;
    };

    // Draws the triangles and keeps the pictures the program makes, in place of the rasterizer that works on the
    // console's memory. Called on the thread that runs the program's commands.
    class Renderer
    {
    public:
        virtual ~Renderer() = default;
        // A command list starts: the program may have written anywhere since the last one.
        virtual void Begin() = 0;
        // Whether a draw with these registers shows anywhere; its vertices are not shaded otherwise.
        virtual bool Wants(const Registers& registers) = 0;
        virtual void Draw(const Registers& registers, const Tables& tables, std::span<const Vertex> vertices,
            std::span<const uint16_t> triangles) = 0;
        // False when the input is not one of its pictures: the caller works on memory, then reports it written.
        virtual bool Copy(const Transfer& transfer) = 0;
        // Memory changed in these physical addresses, by a fill (every pixel the same) or anything else.
        virtual void Filled(uint32_t start, uint32_t end) = 0;
        virtual void Written(uint32_t start, uint32_t end) = 0;
    };

    class Gpu
    {
    public:
        // Without a renderer, everything is drawn on the CPU into the console's memory (the tests' reference).
        explicit Gpu(Memory memory, Renderer* renderer = nullptr);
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
        Memory m_memory;
        Renderer* m_renderer;
        Registers m_regs{};
        Tables m_tables;
        Shader m_shader;
        std::array<Vec, 16> m_fixed{}, m_immediate{};
        std::array<uint32_t, 4> m_uniformUpload{};
        std::array<uint32_t, 3> m_fixedUpload{};
        unsigned m_uniformWords = 0, m_fixedWords = 0, m_immediateIndex = 0;
        std::array<uint32_t, 3> m_primitive{}; // places in m_vertices
        // A draw runs the shader once per distinct vertex (a mesh reuses most of its indices), on every thread:
        // m_order holds the vertices to shade, m_slot an index's place in it (valid when m_slotTag is this draw).
        enum Shaded : uint8_t
        {
            Ok,
            Unmapped,
            Failed,
            Infinite
        };
        // An attribute in memory: vertex n's `bytes` at address + n * stride.
        struct Stream
        {
            uint64_t address;
            const uint8_t* data; // vertex `first`'s; nullptr: the draw's vertices are not all in memory
            uint32_t stride;
            uint8_t attribute, type, channels, bytes;
            uint32_t first = 0;
        };
        std::vector<Stream> m_streams;
        std::vector<uint32_t> m_order, m_slot;
        std::vector<uint64_t> m_slotTag;
        std::vector<uint8_t> m_status;
        uint32_t m_vertexCount = 0;
        uint64_t m_draws = 0, m_faults = 0;
        uint32_t m_warned = 0;
        uint8_t* Map(uint64_t address, uint64_t size) const;
        void RunCommands(uint32_t physical, uint32_t size, const uint8_t* data);
        void Write(unsigned id, uint32_t value, uint32_t mask);
        void Draw(bool indexed);
        void PrepareStreams(uint32_t first, uint32_t last);
        // Up to four vertices: `status` says how each went (Shaded).
        void Shade(const uint32_t* indices, unsigned count, Vertex* vertices, uint8_t* status) const;
        void Transform(const std::array<Vec, 16>* attributes, unsigned count, Vertex* vertices, uint8_t* status) const;
        void Submit(uint32_t vertex);
        void Triangle(uint32_t a, uint32_t b, uint32_t c);
        // The triangles of the draws since the last change of a register that shows, drawn together by Flush.
        std::vector<Vertex> m_vertices;
        std::vector<uint16_t> m_triangles;
        void TableWrite(unsigned entry, uint32_t value);
        // The rasterizer: the triangles clipped, then drawn in bands of 8 rows, one band per thread. A pixel's
        // triangles still reach it in order, as each thread keeps the order of the batch.
        std::vector<std::array<Vertex, 3>> m_batch;
        void Clip(const Vertex& a, const Vertex& b, const Vertex& c);
        void Rasterize();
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
        // The texture combiner's six stages, decoded once per batch: the sources index Combine's inputs (0 primary,
        // 1 the lights (black here), 2-4 textures, 5 buffer, 6 constant, 7 previous, 8 zero); a channel of 4 keeps the colour whole.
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
        Target PrepareTarget();
        void Raster(const Vertex& a, const Vertex& b, const Vertex& c, const Target& target,
            const std::array<Texture, 3>& units, unsigned band, unsigned bands);
        // Whether the depth test alone already rejects the fragment (no alpha or stencil test that could act first).
        bool Hidden(const Target& target, unsigned x, unsigned y, float depth) const;
        void Fragment(const Target& target, unsigned x, unsigned y, float depth, Colour colour);
        void Warn(unsigned bit, const char* text);
    };
}
