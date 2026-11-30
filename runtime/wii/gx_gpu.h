#pragma once

#include "wii/gx_raster.h"
#include "gpu/gx.h"
#include <array>
#include <cstddef>
#include <memory>
#include <vector>

namespace wii::gx
{
    class GpuRenderer
    {
    public:
        GpuRenderer();
        ~GpuRenderer();
        GpuRenderer(const GpuRenderer&) = delete;
        GpuRenderer& operator=(const GpuRenderer&) = delete;
        bool Start();
        void Bp(uint8_t index, uint32_t value);
        void Draw(const CommandProcessor& gp, const uint8_t* base, const DrawCall& draw);
        bool Copy(const CommandProcessor& gp, uint8_t* base, XfbCopy& display);
        void Clear(uint32_t colour, uint32_t depth);
        gpu::Texture* Display(const uint8_t* base, uint32_t address);
        bool Readback(Efb& efb, bool depth = true);
        uint64_t uploads = 0, cacheHits = 0, fallbackDraws = 0;

    private:
        struct CachedTexture
        {
            uint32_t address = 0, width = 0, height = 0, format = 0, palette = 0;
            uint64_t hash = 0;
            gpu::Texture* texture = nullptr;
        };
        struct DisplayImage
        {
            XfbCopy copy;
            uint64_t hash = 0;
            gpu::Texture* texture = nullptr;
        };
        std::array<DisplayImage, 4> m_displays{};
        size_t m_nextDisplay = 0;
        gpu::Texture* CopyTarget(
            const uint32_t bp[256], uint32_t width, uint32_t height, gpu::Texture* reuse = nullptr);
        gpu::Texture* Map(const CommandProcessor& gp, const uint8_t* base, uint32_t map);
        void ClearAfter(const uint32_t bp[256]);
        void Restore();
        Rasterizer m_reference{ 1 };
        std::unique_ptr<Efb> m_readback;
        gpu::Texture* m_colour = nullptr;
        gpu::Texture* m_depth = nullptr;
        gpu::Texture* m_depthResolve = nullptr;
        gpu::Texture* m_white = nullptr;
        std::vector<CachedTexture> m_cache;
        std::vector<uint8_t> m_rgba;
        std::vector<uint32_t> m_pixels;
        std::vector<float> m_depthPixels;
        std::vector<gpu::GxVertex> m_vertices;
    };

    bool UseGpuRenderer(bool backendReady, const char* selection);
}
