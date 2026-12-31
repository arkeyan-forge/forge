#pragma once

// The 3DS's draws on the host's GPU (gpu/pica.h), at a multiple of the console's resolution, and the pictures they make:
// colour and depth buffers, and what display transfers copy out of them, kept as host textures instead of guest memory
// (docs/runtime/3ds/pica.md).
#include "gpu.h"
#include "gpu/pica.h"
#include <atomic>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace ctr::pica
{
    // A colour buffer's long side, in the console's pixels, when it is the top screen's.
    constexpr unsigned TopLength = 400, BottomLength = 320, ScreenWidth = 240;

    class HostRenderer : public Renderer
    {
    public:
        explicit HostRenderer(Memory memory);
        ~HostRenderer() override;
        // Host pixels per console pixel, and how much longer than 400 the top screen's view is (1: as the console's).
        // Taken by the pictures made from then on.
        void Configure(unsigned scale, float widen);

        void Begin() override;
        bool Wants(const Registers& registers) override;
        void Draw(const Registers& registers, const Tables& tables, std::span<const Vertex> vertices,
            std::span<const uint16_t> triangles) override;
        bool Copy(const Transfer& transfer) override;
        void Filled(uint32_t start, uint32_t end) override;
        void Written(uint32_t start, uint32_t end) override;

        // Copies the picture a screen shows, from its framebuffer at `physical`, upright into `area` of `target`; false
        // when the framebuffer holds nothing drawn here (the program wrote it itself). A black screen is left out: it
        // would hide a corner of the other one for nothing. The window's thread.
        bool Show(uint32_t physical, unsigned length, gpu::Texture* target, const plume::RenderRect& area);
        size_t Textures(); // alive, the pictures included
        uint32_t TakeDraws() { return m_draws.exchange(0); } // since the last call, for the debug screen

    private:
        struct Surface
        {
            uint32_t start = 0, end = 0;
            unsigned width = 0, height = 0, format = 0;
            bool depth = false, linear = false, wide = false;
            unsigned blankFrom = 0, blankTo = 0; // the rows that are black all over
            unsigned scale = 1;
            gpu::Texture* texture = nullptr;
            uint64_t memory =
                0; // the hash of its bytes in FCRAM when it was drawn: others mean the program wrote there
        };
        struct CachedTexture
        {
            gpu::Texture* texture = nullptr;
            uint64_t hash = 0, checked = 0, used = 0;
            uint32_t glyphs = 0; // wii::glyphs::Generation when it was made, for what may hold button pictures
        };
        Memory m_memory;
        std::mutex m_lock;
        std::atomic<uint32_t> m_draws{ 0 };
        unsigned m_scale = 1;
        float m_widen = 1;
        std::vector<std::unique_ptr<Surface>> m_surfaces;
        std::unordered_map<uint64_t, CachedTexture> m_textures;
        uint64_t m_time = 1; // the command list: a texture's bytes are looked at again once per list
        uint64_t m_swept = 0;
        uint32_t m_warned = 0;
        std::vector<Colour> m_texels;
        std::vector<Vertex> m_edges;

        Surface* Exact(uint32_t address, unsigned width, unsigned height, unsigned bytes, bool depth, bool linear);
        Surface* Make(uint32_t address, unsigned width, unsigned height, unsigned format, bool depth, bool linear);
        // A colour or depth buffer to draw in, with what its memory holds when it is new.
        Surface* Target(uint32_t address, unsigned width, unsigned height, unsigned format, bool depth);
        void Load(Surface& surface);
        void Clear(Surface& surface, unsigned firstRow, unsigned rows);
        void Forget(uint32_t start, uint32_t end);
        uint64_t Hash(uint32_t start, uint32_t end) const;
        bool Current(const Surface& surface) const;
        // A row of the console's picture in the host's, in host pixels.
        float Row(const Surface& surface, float row) const;
        unsigned HostLength(const Surface& surface) const;
        gpu::Texture* Texture(
            const Registers& registers, unsigned unit, const Surface& target, gpu::SamplerState& sampler, float* place);
        void Upload(CachedTexture& cached, const uint8_t* bytes, unsigned width, unsigned height, unsigned format,
            unsigned levels);
        std::span<const Vertex> Widen(std::span<const Vertex> vertices, std::span<const uint16_t> triangles);
        void Warn(unsigned bit, const char* text);
    };
}
