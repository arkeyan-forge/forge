#pragma once

// GX's draws drawn into the host's EFB on the CPU (docs/runtime/wii/gx.md): the first renderer, for correctness before
// speed. Each draw's vertices transformed by the transform unit's state (the position matrix, the projection, the
// viewport), its triangles clipped to the near plane and scissor and rasterised with their colours and texture coordinates
// interpolated, the texture environment (TEV) run per pixel, then the alpha test, the depth test and the blend.
#include "wii/gx_efb.h"
#include "wii/gx_fifo.h"
#include "wii/gx_vertex.h"
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace wii::gx
{
    struct RasterStats
    {
        uint32_t triangles = 0, culled = 0, pixels = 0, textured = 0, badTextures = 0;
    };

    class Rasterizer
    {
    public:
        explicit Rasterizer(uint32_t threadCount = 0);
        ~Rasterizer();

        // One draw, its state the command processor's now.
        void Draw(const CommandProcessor& gp, const uint8_t* base, const DrawCall& draw, Efb& efb);
        // Each BP register written (CommandProcessor::onBp): the TEV's colour and konst registers share their indices.
        void Bp(uint8_t index, uint32_t value);
        RasterStats stats;

        // A vertex once transformed: its screen position (EFB pixels), depth (0-0xFFFFFF), 1/w, colours (0-255) and
        // texture coordinates (normalised). The clip position is retained for clipping before the divide.
        struct Screen
        {
            float x, y, z, inverseW;
            float colour[2][4];
            float texture[8][2];
            float clip[4];
        };

        struct PreparedTriangle
        {
            Screen a, b, c;
            int32_t x0, x1, y0, y1;
            float inverseArea;
            bool edgeA, edgeB, edgeC;
        };
        std::span<const PreparedTriangle> Prepare(
            const CommandProcessor& gp, const uint8_t* base, const DrawCall& draw);
        const int32_t* TevRegisters() const { return &tevRegisters[0][0]; }
        const int32_t* KonstRegisters() const { return &konstRegisters[0][0]; }

    private:
        struct Texture
        {
            uint32_t address = 0, width = 0, height = 0, format = ~0u, mode = 0, palette = 0;
            std::vector<uint8_t> rgba, encoded, paletteBytes;
            uint32_t glyphGeneration = 0; // wii::glyphs' style generation its pixels were drawn for (0: not an atlas)
            bool valid = false;
        };
        struct TevPart
        {
            enum class Operation : uint8_t
            {
                General,
                Pass,
                Multiply,
                Compare
            };
            uint8_t source[4][4] = {}, destination = 0, scale = 0;
            int16_t bias = 0, minimum = 0, maximum = 255;
            bool subtract = false;
            Operation operation = Operation::General;
            int32_t Multiply(const int32_t values[32], int channel) const;
            int32_t Evaluate(const int32_t values[32], int channel) const;
        };
        struct TevStage
        {
            TevPart colour, alpha;
            const Texture* texture = nullptr;
            uint32_t coordinate = 0, channel = 0, sample = 0;
            int32_t konst[4] = {};
            bool multiply = false;
        };
        struct Workers;
        const Texture& Map(const CommandProcessor& gp, const uint8_t* base, uint32_t map);
        void Triangle(const CommandProcessor& gp, const Screen& a, const Screen& b, const Screen& c);
        void PrepareTriangle(const CommandProcessor& gp, const Screen& a, const Screen& b, const Screen& c);
        void RasterBand(const CommandProcessor& gp, Efb& efb, int32_t firstY, int32_t lastY, RasterStats& counts) const;
        void RasterTriangle(const CommandProcessor& gp, const PreparedTriangle& triangle, Efb& efb, int32_t firstY,
            int32_t lastY, RasterStats& counts) const;

        std::vector<Vertex> vertices;
        std::vector<Screen> screen;
        std::vector<uint32_t> indices;
        std::vector<PreparedTriangle> m_triangles;
        TevStage m_stages[16];
        uint32_t m_stageCount = 0, m_alphaTest = ~0u;
        uint8_t m_colourModulations = 0, m_alphaModulations = 0;
        bool m_alphaPass[256] = {}, m_alphaAlways = false;
        Texture textures[8];
        uint32_t textureDraw[8] = {}; // the draw each map was last looked up for
        uint32_t draws = 0;
        int32_t tevRegisters[4][4] = {};   // PREV, C0-C2: R G B A, signed 11 bits
        int32_t konstRegisters[4][4] = {}; // K0-K3
        std::unique_ptr<Workers> m_workers;
    };

    // The transform unit's work for one vertex (also the test's): the position matrix, the projection, the viewport.
    Rasterizer::Screen Transform(const CommandProcessor& gp, const Vertex& vertex);
}
