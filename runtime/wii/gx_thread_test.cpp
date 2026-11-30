#include "wii/gx_thread.h"
#include "wii/gx_raster.h"
#include "wii/memory_map.h"
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <future>
#include <initializer_list>
#include <memory>
#include <string>
#include <vector>
#include <utility>

namespace
{
    int checks = 0, failures = 0;
#define EXPECT(condition)                                                                                              \
    do                                                                                                                 \
    {                                                                                                                  \
        ++checks;                                                                                                      \
        if (!(condition))                                                                                              \
        {                                                                                                              \
            ++failures;                                                                                                \
            fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #condition);                                               \
        }                                                                                                              \
    } while (0)

    using namespace wii::gx;
    using namespace std::chrono_literals;
    uint8_t* g_base = nullptr;

    struct Gate
    {
        std::promise<void> entered, release;
        std::future<void> opened = release.get_future();

        static void Block(void* context, uint32_t)
        {
            auto& gate = *static_cast<Gate*>(context);
            gate.entered.set_value();
            gate.opened.wait();
        }
        void Wait() { entered.get_future().wait(); }
        void Open() { release.set_value(); }
    };

    void FinishBeforeMarkers()
    {
        for (bool threaded : { false, true })
        {
            CommandProcessor gp;
            uint32_t finishes = 0, observed = 0;
            gp.onFinish = [&] { ++finishes; };
            GpQueue queue(gp, threaded, 2);
            std::pair<uint32_t*, uint32_t*> markerState{ &finishes, &observed };
            const auto sequence = queue.Marker(
                [](void* context, uint32_t) {
                    auto& state = *static_cast<std::pair<uint32_t*, uint32_t*>*>(context);
                    *state.second = *state.first;
                },
                &markerState);
            queue.Wait(sequence);
            EXPECT(observed == 1 && finishes == 1);
            queue.Wait(queue.Marker(nullptr, nullptr));
            EXPECT(finishes == 2);
        }
    }

    void BackPressure()
    {
        CommandProcessor gp;
        GpQueue queue(gp, true, 2);
        Gate gate;
        queue.Marker(Gate::Block, &gate);
        gate.Wait();
        std::array<uint8_t, GatherLine> line{};
        line[0] = LoadCp;
        line[1] = 0x60;
        line[5] = 7;
        EXPECT(queue.Line(nullptr, line, true));
        line[5] = 9;
        EXPECT(queue.Line(nullptr, line, true));
        line.fill(0);
        std::promise<void> started;
        auto producer = std::async(std::launch::async, [&] {
            started.set_value();
            return queue.Line(nullptr, line, true);
        });
        started.get_future().wait();
        EXPECT(producer.wait_for(30ms) == std::future_status::timeout);
        EXPECT(gp.Cp(0x60) == 0);
        gate.Open();
        EXPECT(producer.get());
        queue.Drain();
        EXPECT(gp.Cp(0x60) == 9);
        EXPECT(gp.Counters().lines == 3);
        EXPECT(gp.Counters().unknown == 0);
    }

    void ShutdownPending()
    {
        CommandProcessor gp;
        Gate gate;
        auto queue = std::make_unique<GpQueue>(gp, true, 2);
        queue->Marker(Gate::Block, &gate);
        gate.Wait();
        std::array<uint8_t, GatherLine> line{};
        line[0] = Draw | uint8_t(Primitive::Points) << 3;
        line[2] = 1;
        EXPECT(queue->Line(nullptr, line, true));
        std::atomic<uint32_t> reached = 0;
        const uint64_t marker = queue->Marker(
            [](void* context, uint32_t value) { static_cast<std::atomic<uint32_t>*>(context)->store(value); }, &reached,
            17);
        auto shutdown = std::async(std::launch::async, [&] { queue->Shutdown(); });
        EXPECT(shutdown.wait_for(30ms) == std::future_status::timeout);
        gate.Open();
        shutdown.get();
        queue->Wait(marker);
        EXPECT(gp.Counters().draws == 1);
        EXPECT(reached == 17);
        EXPECT(!queue->Line(nullptr, line, true));
        EXPECT(queue->Marker() == 0);
        queue.reset();

        auto draining = std::make_unique<GpQueue>(gp, true, 2);
        gate.entered = std::promise<void>();
        gate.release = std::promise<void>();
        gate.opened = gate.release.get_future();
        draining->Marker(Gate::Block, &gate);
        gate.Wait();
        EXPECT(draining->Line(nullptr, line, true));
        auto destroy = std::async(std::launch::async, [owned = std::move(draining)]() mutable { owned.reset(); });
        EXPECT(destroy.wait_for(30ms) == std::future_status::timeout);
        gate.Open();
        destroy.get();
        EXPECT(gp.Counters().draws == 2);
    }

    void ShutdownBlockedProducer()
    {
        CommandProcessor gp;
        GpQueue queue(gp, true, 1);
        Gate gate;
        queue.Marker(Gate::Block, &gate);
        gate.Wait();
        std::array<uint8_t, GatherLine> line{};
        EXPECT(queue.Line(nullptr, line, true));
        std::promise<void> started;
        auto producer = std::async(std::launch::async, [&] {
            started.set_value();
            return queue.Line(nullptr, line, true);
        });
        started.get_future().wait();
        EXPECT(producer.wait_for(30ms) == std::future_status::timeout);
        auto shutdown = std::async(std::launch::async, [&] { queue.Shutdown(); });
        const bool woke = producer.wait_for(1s) == std::future_status::ready;
        EXPECT(woke);
        if (woke)
            EXPECT(!producer.get());
        gate.Open();
        shutdown.get();
        queue.Drain();
        EXPECT(gp.Counters().lines == 1);
    }

    void FenceInDraw()
    {
        CommandProcessor gp;
        GpQueue queue(gp, true, 2);
        Gate draw;
        std::atomic<bool> drawn = false;
        gp.onDraw = [&](const DrawCall&) {
            Gate::Block(&draw, 0);
            drawn = true;
        };
        std::array<uint8_t, GatherLine> line{};
        line[0] = Draw | uint8_t(Primitive::Points) << 3;
        line[2] = 1;
        EXPECT(queue.Line(nullptr, line, true));
        draw.Wait();
        std::atomic<uint32_t> token = 0;
        queue.Marker([](void* context, uint32_t value) { static_cast<std::atomic<uint32_t>*>(context)->store(value); },
            &token, 0x1234);
        auto done = std::async(std::launch::async, [&] { queue.Drain(); });
        EXPECT(done.wait_for(30ms) == std::future_status::timeout);
        EXPECT(!drawn && token == 0);
        draw.Open();
        done.get();
        EXPECT(drawn && token == 0x1234);
        EXPECT(gp.Counters().draws == 1);
    }

    struct Stream
    {
        std::vector<uint8_t> bytes;
        void Word(uint32_t value, uint32_t size)
        {
            for (uint32_t i = size; i > 0; --i)
                bytes.push_back(uint8_t(value >> (8 * (i - 1))));
        }
        void Float(float value) { Word(std::bit_cast<uint32_t>(value), 4); }
        void Cp(uint8_t index, uint32_t value)
        {
            Word(LoadCp, 1);
            Word(index, 1);
            Word(value, 4);
        }
        void Bp(uint8_t index, uint32_t value)
        {
            Word(LoadBp, 1);
            Word(uint32_t(index) << 24 | value, 4);
        }
        void Xf(uint16_t address, std::initializer_list<float> values)
        {
            Word(LoadXf, 1);
            Word(uint32_t(values.size() - 1), 2);
            Word(address, 2);
            for (float value : values)
                Float(value);
        }
        void Vertex(float x, float y, uint32_t colour)
        {
            Float(x);
            Float(y);
            Float(-1);
            Word(colour, 4);
        }
    };

    Stream Scene()
    {
        Stream stream;
        stream.Cp(0x50, 1 << 9 | 1 << 13);
        stream.Cp(0x70, 1 | 4 << 1 | 1 << 13 | 5 << 14);
        stream.Xf(0, { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0 });
        stream.Xf(0x101A, { 16, -16, 4096, 358, 358, 8192 });
        stream.Xf(0x1020, { 1.0f / 16, -1, -1.0f / 16, 1, 1, 0 });
        stream.Word(LoadXf, 1);
        stream.Word(0, 2);
        stream.Word(0x1026, 2);
        stream.Word(1, 4);
        stream.Word(LoadXf, 1);
        stream.Word(0, 2);
        stream.Word(0x100E, 2);
        stream.Word(1, 4);
        stream.Bp(0x20, 342 | 342 << 12);
        stream.Bp(0x21, (342 + 31) | (342 + 31) << 12);
        stream.Bp(0x40, 1 | 3 << 1 | 1 << 4);
        stream.Bp(0x41, 1 << 3 | 1 << 4);
        stream.Bp(0xF3, 7 << 16 | 7 << 19);
        stream.Bp(0xF6, 4);
        stream.Bp(0xF7, 14);
        stream.Bp(0xC0, 15 << 12 | 15 << 8 | 15 << 4 | 10 | 1 << 19);
        stream.Bp(0xC1, 7 << 13 | 7 << 10 | 7 << 7 | 5 << 4 | 1 << 19);
        stream.Word(Draw | uint8_t(Primitive::Triangles) << 3, 1);
        stream.Word(3, 2);
        stream.Vertex(8, 8, 0x20406080);
        stream.Vertex(24, 8, 0x804020FF);
        stream.Vertex(8, 24, 0x402080FF);
        stream.Bp(0x49, 0);
        stream.Bp(0x4A, 31 | 31 << 10);
        stream.Bp(0x4B, 0x00180000 >> 5);
        stream.Bp(0x4D, 2);
        stream.Bp(0x52, copy::ToXfb);
        while (stream.bytes.size() % GatherLine != 0)
            stream.Word(Nop, 1);
        return stream;
    }

    struct Renderer
    {
        CommandProcessor gp;
        Rasterizer raster{ 1 };
        std::unique_ptr<Efb> efb = std::make_unique<Efb>();
        XfbCopy copy;
        bool copied = false;
        Renderer()
        {
            efb->Clear(0x0B070503, 0xFFFFFF, 0, 0, EfbWidth, EfbHeight);
            gp.onBp = [this](uint8_t index, uint32_t value) { raster.Bp(index, value); };
            gp.onDraw = [this](const DrawCall& draw) { raster.Draw(gp, g_base, draw, *efb); };
            gp.onCopy = [this](uint32_t) {
                if (g_base != nullptr)
                    copied = CopyToXfb(*efb, g_base, gp.BpRegisters(), copy);
            };
        }
    };

    void CompareRendering()
    {
        const Stream stream = Scene();
        Renderer direct;
        for (size_t at = 0; at < stream.bytes.size(); at += GatherLine)
        {
            direct.gp.CountLine();
            direct.gp.Feed(g_base, stream.bytes.data() + at, GatherLine);
        }
        EXPECT(direct.gp.Counters().copies == 1);
        EXPECT(direct.raster.stats.pixels > 0);
        std::array<uint8_t, 2048> xfb{};
        if (g_base != nullptr)
        {
            EXPECT(direct.copied);
            memcpy(xfb.data(), g_base + 0x80180000, xfb.size());
        }
        for (bool threaded : { false, true })
        {
            Renderer queued;
            GpQueue queue(queued.gp, threaded, 3);
            for (size_t at = 0; at < stream.bytes.size(); at += GatherLine)
                EXPECT(queue.Line(
                    g_base, std::span<const uint8_t, GatherLine>(stream.bytes.data() + at, GatherLine), true));
            bool shown = false;
            struct Presentation
            {
                Renderer& renderer;
                const std::array<uint8_t, 2048>& expected;
                bool& shown;
            } presentation{ queued, xfb, shown };
            queue.Marker(
                [](void* context, uint32_t) {
                    auto& frame = *static_cast<Presentation*>(context);
                    frame.shown = frame.renderer.gp.Counters().copies == 1 &&
                                  (g_base == nullptr ||
                                      (frame.renderer.copied && memcmp(g_base + 0x80180000, frame.expected.data(),
                                                                    frame.expected.size()) == 0));
                },
                &presentation);
            queue.Drain();
            EXPECT(shown);
            EXPECT(memcmp(direct.efb.get(), queued.efb.get(), sizeof(Efb)) == 0);
            const Stats& a = direct.gp.Counters();
            const Stats& b = queued.gp.Counters();
            EXPECT(a.lines == b.lines && a.commands == b.commands && a.draws == b.draws && a.vertices == b.vertices);
            EXPECT(a.lists == b.lists && a.copies == b.copies && a.unknown == b.unknown && a.badLists == b.badLists);
            const RasterStats& ra = direct.raster.stats;
            const RasterStats& rb = queued.raster.stats;
            EXPECT(ra.triangles == rb.triangles && ra.culled == rb.culled && ra.pixels == rb.pixels &&
                   ra.textured == rb.textured && ra.badTextures == rb.badTextures);
        }
    }

    void Put32(uint32_t address, uint32_t value)
    {
        for (uint32_t i = 0; i < 4; ++i)
            g_base[address + i] = uint8_t(value >> (24 - 8 * i));
    }

    void GatherSync()
    {
        Put32(pi::FifoBase, 0x00100000);
        Put32(pi::FifoEnd, 0x00100FE0);
        Put32(pi::FifoWrite, 0x00100000);
        g_base[cp::Control] = 0;
        g_base[cp::Control + 1] = cp::ReadEnable | cp::Linked;
        constexpr uint32_t Token = 0xCC00100E;
        g_base[Token] = 0;
        g_base[Token + 1] = 0;
        std::atomic<bool> drawn = false;
        Processor().onDraw = [&](const DrawCall&) { drawn = true; };
        Gate gate;
        Queue().Marker(Gate::Block, &gate);
        gate.Wait();
        GatherWrite(g_base, Draw | uint8_t(Primitive::Points) << 3, 1);
        GatherWrite(g_base, 1, 2);
        SetDrawSync(g_base, 0x1234);
        EXPECT(!drawn);
        EXPECT(g_base[Token] == 0 && g_base[Token + 1] == 0);
        auto done = std::async(std::launch::async, [] { DrawDone(); });
        EXPECT(done.wait_for(30ms) == std::future_status::timeout);
        gate.Open();
        done.get();
        EXPECT(drawn);
        EXPECT(g_base[Token] == 0x12 && g_base[Token + 1] == 0x34);
        EXPECT(Processor().Counters().draws == 1);
        Processor().onDraw = nullptr;

        Gate after;
        SetDrawSync(g_base, 0xABCD);
        Queue().Marker(Gate::Block, &after);
        after.Wait();
        EXPECT(g_base[Token] == 0xAB && g_base[Token + 1] == 0xCD);
        after.Open();
        DrawDone();

        Gate partial;
        Queue().Marker(Gate::Block, &partial);
        partial.Wait();
        GatherWrite(g_base, Draw | uint8_t(Primitive::Points) << 3, 1);
        GatherWrite(g_base, 1, 2);
        auto flushDone = std::async(std::launch::async, [] { DrawDone(); });
        EXPECT(flushDone.wait_for(30ms) == std::future_status::timeout);
        partial.Open();
        flushDone.get();
        EXPECT(Processor().Counters().draws == 2);
        Queue().Shutdown();
    }
}

int main(int argc, char** argv)
{
    FinishBeforeMarkers();
    BackPressure();
    ShutdownPending();
    ShutdownBlockedProducer();
    FenceInDraw();
    CompareRendering();
    printf("gx queue test: %d checks, %d failures\n", checks, failures);
    if (argc == 2 && strcmp(argv[1], "--queue-only") == 0)
        return failures == 0 ? 0 : 1;
    std::string error;
    if (!wii::MapAddressSpace(g_base, {}, error))
    {
        fprintf(stderr, "cannot map the address space: %s\n", error.c_str());
        ++failures;
    }
    else
    {
        CompareRendering();
        GatherSync();
    }
    printf("gx thread test: %d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
