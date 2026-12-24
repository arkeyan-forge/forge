#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>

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
        void RunCommandList(uint32_t physical, uint32_t size);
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
        uint32_t m_vertexCount = 0;
        uint64_t m_draws = 0, m_faults = 0;
        uint32_t m_warned = 0;
        uint8_t* Map(uint64_t address, uint64_t size);
        void Write(unsigned id, uint32_t value, uint32_t mask);
        void Draw(bool indexed);
        bool Transform(const std::array<Vec, 16>& attributes, Vertex& vertex);
        void Submit(const Vertex& vertex);
        void Triangle(const Vertex& a, const Vertex& b, const Vertex& c);
        void Raster(const Vertex& a, const Vertex& b, const Vertex& c);
        Colour Sample(unsigned unit, float u, float v);
        Colour Combine(Colour primary, const std::array<Colour, 3>& textures);
        void Fragment(unsigned x, unsigned y, float depth, Colour colour);
        void Warn(unsigned bit, const char* text);
    };
}
