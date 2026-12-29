#include "dsp_mixer.h"

#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace
{
    const char* currentTest = "";
    void Require(bool ok, const char* message)
    {
        if (!ok)
        {
            std::fprintf(stderr, "FAIL: %s: %s\n", currentTest, message);
            std::exit(1); // NOLINT(concurrency-mt-unsafe): the test has one thread
        }
    }
    void W(uint8_t* p, uint16_t v)
    {
        p[0] = uint8_t(v);
        p[1] = uint8_t(v >> 8);
    }
    void L(uint8_t* p, uint32_t v)
    {
        W(p, uint16_t(v >> 16));
        W(p + 2, uint16_t(v));
    }
    void D(uint8_t* p, uint32_t v) // flags and floats: low half first
    {
        W(p, uint16_t(v));
        W(p + 2, uint16_t(v >> 16));
    }
    uint16_t R(const uint8_t* p) { return uint16_t(p[0] | (uint16_t(p[1]) << 8)); }
    uint32_t RL(const uint8_t* p) { return (uint32_t(R(p)) << 16) | R(p + 2); }
    void F(uint8_t* p, float v)
    {
        uint32_t bits;
        std::memcpy(&bits, &v, 4);
        D(p, bits);
    }
    struct Fixture
    {
        std::array<uint8_t, 0x40000> ram{};
        std::array<uint8_t, 8192> samples{};
        std::array<int16_t, 320> out{};
        ctr::dsp::Mixer mixer{ ram.data(), [this](uint32_t address, size_t size) -> const uint8_t* {
                                  if (address < 0x20000000 || uint64_t(address - 0x20000000) + size > samples.size())
                                      return nullptr;
                                  return samples.data() + (address - 0x20000000);
                              } };
        uint8_t* Config(unsigned source = 0, unsigned region = 0)
        {
            return ram.data() + region * 0x20000 + 0x9E92 * 2 + source * 192;
        }
        uint8_t* Status(unsigned region = 1) { return ram.data() + region * 0x20000 + 0x8680 * 2; }
        Fixture()
        {
            W(Counter(0), 4);
            for (unsigned i = 0; i < 2048; ++i)
                W(samples.data() + i * 2, uint16_t(int(i) - 400));
            Source();
        }
        void Source(uint16_t format = 5, uint32_t count = 1024)
        {
            auto p = Config();
            D(p, ~0u);
            F(p + 4, 1);
            F(p + 8, 1);
            F(p + 52, 1);
            p[56] = 1;
            W(p + 160, 1);
            W(p + 162, 0x1234);
            L(p + 172, 0x20000000);
            L(p + 176, count);
            W(p + 180, format);
            W(p + 190, 41);
        }
        void Queue(unsigned slot, uint32_t address, uint32_t count, uint16_t id)
        {
            auto p = Config() + 76 + slot * 20;
            L(p, address);
            L(p + 4, count);
            W(p + 16, id);
            W(Config() + 74, uint16_t(R(Config() + 74) | (1u << slot)));
        }
        uint8_t* Counter(unsigned region) { return ram.data() + region * 0x20000 + 0xBFFF * 2; }
        // A frame, then the other region published, as a program does once it has written it.
        void Frame()
        {
            mixer.Frame(out.data());
            const uint16_t a = R(Counter(0)), b = R(Counter(1));
            const bool second = a != b && uint16_t(b - a) < 0x8000;
            W(Counter(second ? 0 : 1), uint16_t((second ? b : a) + 1));
        }
        void Stereo(unsigned n, int left, int right)
        {
            if (out[n * 2] != left || out[n * 2 + 1] != right)
                std::fprintf(
                    stderr, "sample %u: got %d,%d expected %d,%d\n", n, out[n * 2], out[n * 2 + 1], left, right);
            Require(out[n * 2] == left && out[n * 2 + 1] == right, "stereo samples");
        }
    };
    void Pcm16()
    {
        Fixture f;
        f.Frame();
        for (unsigned n = 0; n < 160; ++n)
            f.Stereo(n, int(n) - 400, int(n) - 400);
        Require(RL(f.Status() + 4) == 160, "PCM position");
        Require(R(f.Status() + 2) == 0x1234, "sync echo");
        Require(f.Status()[0] == 1 && f.Status()[1] == 0, "first buffer status");
        Require(R(f.ram.data() + 0x20000 + 0x8540 * 2) == uint16_t(-400), "planar left");
        Require(R(f.ram.data() + 0x20000 + 0x8540 * 2 + 320) == uint16_t(-400), "planar right");
    }
    void Fast()
    {
        Fixture f;
        F(f.Config() + 52, 2);
        f.Frame();
        for (unsigned n = 0; n < 160; ++n)
            f.Stereo(n, int(n * 2) - 400, int(n * 2) - 400);
    }
    void Slow()
    {
        Fixture f;
        for (unsigned n = 0; n < 512; ++n)
            W(f.samples.data() + n * 2, uint16_t(n * 4));
        F(f.Config() + 52, 0.5f);
        f.Frame();
        for (unsigned n = 0; n < 160; ++n)
            f.Stereo(n, int(n * 2), int(n * 2));
        Require(RL(f.Status() + 4) == 80, "fractional position");
    }
    void None()
    {
        Fixture f;
        F(f.Config() + 52, 0.5f);
        f.Config()[56] = 2;
        f.Frame();
        f.Stereo(1, -400, -400);
        f.Stereo(2, -399, -399);
    }
    void Polyphase()
    {
        Fixture f;
        F(f.Config() + 52, 0.5f);
        f.Config()[56] = 0;
        W(f.samples.data(), 0);
        W(f.samples.data() + 2, 100);
        f.Frame();
        f.Stereo(1, 50, 50);
    }
    void Pcm8()
    {
        Fixture f;
        f.Source(1);
        f.samples[0] = 0x80;
        f.samples[1] = 0x7F;
        f.Frame();
        f.Stereo(0, -32768, -32768);
        f.Stereo(1, 32512, 32512);
    }
    void Stereo()
    {
        Fixture f;
        f.Source(6);
        f.Frame();
        f.Stereo(0, -400, -399);
        f.Stereo(159, -82, -81);
    }
    void Queue()
    {
        Fixture f;
        f.Source(5, 160);
        f.Queue(0, 0x20000140, 160, 42);
        f.Queue(1, 0x20000280, 160, 43);
        f.Frame();
        Require(R(f.Status() + 8) == 42 && f.Status()[1] == 1 && RL(f.Status() + 4) == 0, "first queue boundary");
        f.Frame();
        Require(R(f.Status(0) + 8) == 43 && f.Status(0)[1] == 1, "second queue boundary");
        f.Frame();
        Require(f.Status()[0] == 0 && f.Status()[1] == 1 && R(f.Status() + 8) == 0 && R(f.Status() + 10) == 43,
            "none plays after the last buffer");
    }
    void Loop()
    {
        Fixture f;
        f.Source(5, 3);
        W(f.Config() + 188, 2);
        f.Frame();
        for (unsigned n = 0; n < 160; ++n)
            f.Stereo(n, int(n % 3) - 400, int(n % 3) - 400);
        Require(f.Status()[0] == 1 && RL(f.Status() + 4) == 1, "loop position");
    }
    void Adpcm()
    {
        Fixture f;
        f.Source(9, 14);
        f.samples.fill(0x11);
        f.samples[0] = 0x10;
        W(f.ram.data() + 0xA792 * 2 + 4, 2048);
        W(f.Config() + 184, 10);
        W(f.Config() + 188, 1);
        f.Config()[182] = 0x10;
        f.Frame();
        for (unsigned n = 0; n < 14; ++n)
            f.Stereo(n, int(n) + 11, int(n) + 11);
        f.Stereo(14, 0, 0);
    }
    void AdpcmCarry()
    {
        Fixture f;
        f.Source(9, 14);
        f.samples.fill(0x11);
        f.samples[0] = f.samples[8] = 0x10;
        W(f.ram.data() + 0xA792 * 2 + 4, 2048);
        f.Queue(0, 0x20000008, 14, 42);
        f.Frame();
        for (unsigned n = 0; n < 28; ++n)
            f.Stereo(n, int(n) + 1, int(n) + 1);
    }
    void AdpcmReset()
    {
        Fixture f;
        f.Source(9, 14);
        f.samples.fill(0x11);
        f.samples[0] = f.samples[8] = 0x10;
        W(f.ram.data() + 0xA792 * 2 + 4, 2048);
        f.Queue(0, 0x20000008, 14, 42);
        f.Config()[76 + 8] = 0x10;
        W(f.Config() + 76 + 10, 100);
        f.Config()[76 + 14] = 1;
        f.Frame();
        f.Stereo(14, 101, 101);
    }
    void Gains()
    {
        Fixture f;
        F(f.Config() + 4, 0.5f);
        F(f.Config() + 8, 0.25f);
        auto dsp = f.ram.data() + 0x9430 * 2;
        D(dsp, ctr::dsp::DirtyMaster);
        F(dsp + 4, 0.5f);
        f.Frame();
        f.Stereo(0, -100, -50);
    }
    void Disabled()
    {
        Fixture f;
        W(f.Config() + 160, 0);
        f.Frame();
        for (auto sample : f.out)
            Require(sample == 0, "disabled silence");
    }
    void Counter()
    {
        Fixture f;
        f.mixer.Frame(f.out.data());
        Require(R(f.Counter(0)) == 4 && R(f.Counter(1)) == 0, "the counters are the program's");
        f.mixer.Frame(f.out.data());
        f.Stereo(0, -240, -240); // a late program: the sources play on
        W(f.Counter(0), 0xFFFE);
        W(f.Counter(1), 0xFFFF);
        D(f.Config(0, 1), ctr::dsp::DirtyEnable);
        f.Frame();
        Require(RL(f.Config(0, 1)) == 0 && f.Status(0)[0] == 0, "the newer region is read");
        D(f.Config(), ctr::dsp::DirtyEnable);
        W(f.Config() + 160, 1);
        f.Frame();
        Require(RL(f.Config()) == 0 && f.Status()[0] == 1, "a wrapped counter is newer");
    }
    void HalfWritten()
    {
        Fixture f;
        f.mixer.Frame(f.out.data());
        // The program is still writing the other region when the next frame comes.
        D(f.Config(0, 1), ctr::dsp::DirtyRate);
        F(f.Config(0, 1) + 52, 0);
        f.mixer.Frame(f.out.data());
        Require(RL(f.Config(0, 1)) != 0, "a region is left alone until it is published");
        F(f.Config(0, 1) + 52, 2);
        W(f.Counter(1), 5);
        f.mixer.Frame(f.out.data());
        Require(RL(f.Config(0, 1)) == 0 && RL(f.Status(0) + 4) == 640, "then read whole");
    }
    void LateChange()
    {
        Fixture f;
        f.Source(5, 200);
        f.Queue(0, 0x20000140, 1000, 42);
        f.mixer.Frame(f.out.data());
        f.mixer.Frame(f.out.data()); // the next buffer starts, the program still reads the status before it
        Require(f.Status()[1] == 0 && RL(f.Status() + 4) == 160 && R(f.Status() + 8) != 42, "the status stands");
        W(f.Counter(1), 5);
        f.mixer.Frame(f.out.data());
        Require(f.Status(0)[1] == 1 && R(f.Status(0) + 8) == 42, "the change comes with the next one");
        W(f.Counter(0), 6);
        f.mixer.Frame(f.out.data());
        Require(f.Status()[1] == 0, "and once");
    }
    void MasterVolume()
    {
        Fixture f;
        auto dsp = f.ram.data() + 0x9430 * 2;
        D(dsp, ctr::dsp::DirtyMaster);
        F(dsp + 4, 0.5f);
        f.Frame();
        f.Stereo(0, -200, -200);
        D(dsp + 0x20000, 0x10000000); // another field alone, in the region whose volume was never written
        f.Frame();
        f.Stereo(0, -120, -120);
    }
    void Dirty()
    {
        Fixture f;
        f.Frame();
        auto p = f.Config(0, 1);
        F(p + 52, 2);
        f.Frame();
        Require(RL(f.Status(0) + 4) == 320, "clean rate ignored");
        p = f.Config();
        D(p, ctr::dsp::DirtyRate);
        F(p + 52, 2);
        f.Frame();
        Require(RL(f.Status() + 4) == 640 && RL(p) == 0, "dirty rate consumed");
    }
    void Seek()
    {
        Fixture f;
        L(f.Config() + 164, 0x102);
        f.Frame();
        f.Stereo(0, -142, -142);
        Require(RL(f.Status() + 4) == 0x1A2, "middle endian position");
    }
    void Invalid()
    {
        Fixture f;
        L(f.Config() + 172, 0x27FFFFFE);
        f.Frame();
        Require(f.Status()[0] == 0, "invalid span disabled");
        for (auto s : f.out)
            Require(s == 0, "invalid span silence");
    }
    void EmbeddedFormat()
    {
        Fixture f;
        D(f.Config(), ctr::dsp::DirtyEnable | ctr::dsp::DirtyEmbedded | ctr::dsp::DirtyGains | ctr::dsp::DirtyRate);
        f.Frame();
        f.Stereo(0, -400, -400);
    }
    void Saturation()
    {
        Fixture f;
        F(f.Config() + 4, 16);
        F(f.Config() + 8, 16);
        W(f.samples.data(), 32767);
        W(f.samples.data() + 2, uint16_t(-32768));
        f.Frame();
        f.Stereo(0, 32767, 32767);
        f.Stereo(1, -32768, -32768);
    }
    void Multiple()
    {
        Fixture f;
        std::memcpy(f.Config(23), f.Config(), 192);
        f.Frame();
        f.Stereo(0, -800, -800);
    }
    void InitialCounter()
    {
        Fixture f;
        W(f.Counter(0), 0);
        f.Frame();
        Require(f.Status()[0] == 1, "the first region, before a program counts");
    }
    void PauseResume()
    {
        Fixture f;
        f.Frame();
        D(f.Config(0, 1), ctr::dsp::DirtyEnable);
        W(f.Config(0, 1) + 160, 0);
        f.Frame();
        f.Stereo(0, 0, 0);
        Require(RL(f.Status(0) + 4) == 160, "paused position");
        D(f.Config(), ctr::dsp::DirtyEnable);
        W(f.Config() + 160, 1);
        f.Frame();
        f.Stereo(0, -240, -240);
    }
    void Refill()
    {
        Fixture f;
        f.Source(5, 160);
        f.Frame();
        auto p = f.Config(0, 1);
        D(p, ctr::dsp::DirtyQueue);
        W(p + 74, 8);
        L(p + 76 + 60, 0x20000140);
        L(p + 80 + 60, 160);
        W(p + 92 + 60, 55);
        f.Frame();
        f.Stereo(0, -240, -240);
        Require(R(f.Status(0) + 10) == 55 && f.Status(0)[0] == 0, "refilled queue ends");
    }
    void Restart()
    {
        for (const bool restart : { false, true })
        {
            Fixture f;
            auto p = f.Config();
            W(p + 74, 1);
            L(p + 76, 0x20000140);
            L(p + 80, 1000);
            f.Frame();
            p = f.Config(0, 1); // a new sound of one frame, over a queue the last one did not reach
            D(p, ctr::dsp::DirtyEmbedded | (restart ? ctr::dsp::DirtyRestart : 0));
            W(p + 180, 5);
            L(p + 172, 0x20000000);
            L(p + 176, 160);
            f.Frame();
            f.Frame();
            Require((f.Status()[0] == 0) == restart, "a restart drops the queue");
        }
    }
    void AddressFlags()
    {
        Fixture f;
        L(f.Config() + 172, 0x20000001);
        f.Frame();
        f.Stereo(0, -400, -400);
    }
    void AdpcmNegative()
    {
        Fixture f;
        f.Source(9, 28);
        f.samples.fill(0xFF);
        f.samples[0] = 0;
        f.samples[8] = 2;
        f.Frame();
        f.Stereo(0, -1, -1);
        f.Stereo(14, -4, -4);
    }
    void AdpcmHistories()
    {
        Fixture f;
        f.Source(9, 14);
        f.samples.fill(0);
        W(f.ram.data() + 0xA792 * 2, 1024);
        W(f.ram.data() + 0xA792 * 2 + 2, 512);
        W(f.Config() + 184, 100);
        W(f.Config() + 186, 200);
        W(f.Config() + 188, 1);
        f.Frame();
        f.Stereo(0, 100, 100);
        f.Stereo(1, 75, 75);
        f.Stereo(2, 63, 63);
    }
    void AdpcmStereo()
    {
        Fixture f;
        f.Source(10, 14);
        f.samples.fill(0);
        for (unsigned i = 1; i < 8; ++i)
        {
            f.samples[i] = 0x11;
            f.samples[i + 8] = 0xEE;
        }
        f.Frame();
        for (unsigned i = 0; i < 14; ++i)
            f.Stereo(i, 1, -2);
    }
    void DisabledEmbedded()
    {
        Fixture f;
        W(f.Config() + 160, 0);
        f.Frame();
        auto p = f.Config(0, 1);
        D(p, ctr::dsp::DirtyEmbedded);
        L(p + 172, 0x20000000);
        L(p + 176, 160);
        f.Frame();
        f.Stereo(0, 0, 0);
    }
    void AuxGains()
    {
        Fixture f;
        F(f.Config() + 20, 0.5f);
        F(f.Config() + 24, 0.25f);
        F(f.Config() + 44, 0.5f);
        F(f.Config() + 48, 0.25f);
        f.Frame();
        f.Stereo(0, -400, -400); // the auxiliary mixes do not reach the output
    }
    void InvalidMap()
    {
        Fixture f;
        L(f.Config() + 172, 0x20010000);
        f.Frame();
        f.Stereo(0, 0, 0);
        Require(f.Status()[0] == 0, "unmapped buffer disabled");
    }

    void AdpcmSeek()
    {
        Fixture f;
        f.Source(9, 512);
        f.samples.fill(0x11);
        for (unsigned block = 0; block < 37; ++block)
            f.samples[block * 8] = 0x10;
        W(f.ram.data() + 0xA792 * 2 + 4, 2048);
        f.Frame();
        D(f.Config(0, 1), ctr::dsp::DirtyPosition);
        L(f.Config(0, 1) + 164, 10);
        f.Frame();
        f.Stereo(0, 11, 11);
        Require(RL(f.Status(0) + 4) == 170, "ADPCM seek position");
    }

}
int main()
{
    struct Test
    {
        const char* name;
        void (*run)();
    };
    const Test tests[] = { { "Pcm16", Pcm16 }, { "Fast", Fast }, { "Slow", Slow }, { "None", None },
        { "Polyphase", Polyphase }, { "Pcm8", Pcm8 }, { "Stereo", Stereo }, { "Queue", Queue }, { "Loop", Loop },
        { "Adpcm", Adpcm }, { "AdpcmCarry", AdpcmCarry }, { "AdpcmReset", AdpcmReset }, { "Gains", Gains },
        { "Disabled", Disabled }, { "Counter", Counter }, { "HalfWritten", HalfWritten }, { "LateChange", LateChange },
        { "MasterVolume", MasterVolume }, { "Dirty", Dirty }, { "Seek", Seek }, { "Invalid", Invalid },
        { "EmbeddedFormat", EmbeddedFormat }, { "Saturation", Saturation }, { "Multiple", Multiple },
        { "InitialCounter", InitialCounter }, { "PauseResume", PauseResume }, { "Refill", Refill },
        { "Restart", Restart }, { "AddressFlags", AddressFlags }, { "AdpcmNegative", AdpcmNegative },
        { "AdpcmHistories", AdpcmHistories }, { "AdpcmStereo", AdpcmStereo }, { "DisabledEmbedded", DisabledEmbedded },
        { "AuxGains", AuxGains }, { "InvalidMap", InvalidMap }, { "AdpcmSeek", AdpcmSeek } };
    for (const auto& test : tests)
    {
        currentTest = test.name;
        test.run();
    }
    std::printf("%zu tests passed\n", std::size(tests));
}
