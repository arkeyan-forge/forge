// The Wii U host's sound without a game: the mixer on hand-made voices, then the calls as the game makes them (voices,
// a final mix callback) down to the samples the host's output gets, on a thread as in a run.
#include "host/audio.h"
#include "host/speakers.h"
#include "platform/platform.h"
#include "wiiu/guest.h"
#include "wiiu/snd/mixer.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <new>
#include <thread>
#include <vector>

WIIU_EXPORT(AXInit);
WIIU_EXPORT(AXIsInit);
WIIU_EXPORT(AXGetDeviceMode);
WIIU_EXPORT(AXRegisterDeviceFinalMixCallback);
WIIU_EXPORT(AXAcquireVoice);
WIIU_EXPORT(AXFreeVoice);
WIIU_EXPORT(AXSetVoiceOffsets);
WIIU_EXPORT(AXGetVoiceOffsets);
WIIU_EXPORT(AXSetVoiceSrc);
WIIU_EXPORT(AXSetVoiceSrcRatio);
WIIU_EXPORT(AXSetVoiceSrcType);
WIIU_EXPORT(AXSetVoiceVe);
WIIU_EXPORT(AXSetVoiceDeviceMix);
WIIU_EXPORT(AXSetVoiceState);
WIIU_EXPORT(AXIsVoiceRunning);
WIIU_EXPORT(AXSetVoiceCurrentOffset);
WIIU_EXPORT(AXQuit);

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

    using Clock = std::chrono::steady_clock;
    constexpr double Pi = 3.14159265358979323846;
    constexpr uint32_t MemorySize = 0x400000, Data = 0x100000, Scratch = 0x1000, Callback = 0x2000;

    thread_local uint64_t t_allocations = 0;
    std::atomic<uint64_t> g_frameAllocations{ 0 };

    // The computer's output: what it was given, played at 48 kHz from the first frame.
    std::mutex g_outputMutex;
    std::vector<float> g_output[AudioFrameChannels];
    std::atomic<uint32_t> g_submitted{ 0 };
    std::atomic<speakers::Mode> g_layout{ speakers::Surround };
    Clock::time_point g_outputStart;
    double SecondsPlayed() { return std::chrono::duration<double>(Clock::now() - g_outputStart).count(); }

    enum class Mixer
    {
        Silent,
        Adds,
        Clears,
        Slow
    };
    std::atomic<Mixer> g_tvMixer{ Mixer::Silent }, g_drcMixer{ Mixer::Silent };
    std::atomic<uint32_t> g_callbacks{ 0 };
    std::atomic<bool> g_inCallback{ false };
}

void* operator new(size_t size)
{
    t_allocations++;
    if (void* p = malloc(size))
        return p;
    throw std::bad_alloc();
}
void operator delete(void* p) noexcept { free(p); }
void operator delete(void* p, size_t) noexcept { free(p); }

GuestMemory g_memory;
uint32_t GuestMemory::SystemAlloc(uint32_t size, uint32_t align)
{
    static uint32_t next = 0x10000;
    const uint32_t at = (next + align - 1) & ~(align - 1);
    next = at + size;
    return at;
}

void PlatformSetThreadTimingCritical(uint32_t) {}
uint64_t PlatformThreadCpuClock() { return 0; }
bool HostAudioActive() { return true; }
speakers::Mode HostAudioLayout() { return g_layout; }
uint32_t HostAudioQueuedFrames()
{
    return uint32_t(std::max(0.0, g_submitted - SecondsPlayed() * 48000 / AudioFrameSamples));
}
void HostAudioSubmit(const float* planar)
{
    const uint64_t before = t_allocations;
    {
        std::lock_guard lock(g_outputMutex);
        for (uint32_t c = 0; c < AudioFrameChannels; c++)
            g_output[c].insert(g_output[c].end(), planar + c * AudioFrameSamples, planar + (c + 1) * AudioFrameSamples);
    }
    t_allocations = before; // the test's own
    g_submitted++;
    g_frameAllocations = t_allocations;
}

namespace wiiu
{
    uint32_t CurrentCore() { return 2; }
    void StartGuestThread(const char*, uint32_t core, uint32_t, void (*body)(PPCContext&, uint8_t*))
    {
        EXPECT(core == 2);
        std::thread([body] {
            auto ctx = std::make_unique<PPCContext>();
            t_allocations = 0;
            body(*ctx, g_memory.base);
        }).detach();
    }

    // The game's final mix callback: adds 1000 to the first channel and 2000 to the fifth (the centre), as FMOD would.
    uint32_t CallGuest(PPCContext&, uint8_t*, uint32_t function, std::initializer_list<uint32_t> arguments)
    {
        const uint32_t data = *arguments.begin(), table = g_memory.Read<uint32_t>(data);
        g_callbacks++;
        const uint32_t channels = g_memory.Read<uint16_t>(data + 10);
        if (g_memory.Read<uint16_t>(data + 6) != 96 || (channels != 2 && channels != 6))
            std::abort();
        const Mixer mixer = function == Callback ? g_tvMixer : g_drcMixer;
        if (mixer == Mixer::Slow)
        {
            g_inCallback = true;
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            g_inCallback = false;
        }
        for (uint32_t c = 0; c < channels; c++)
            for (uint32_t i = 0; i < 96; i++)
            {
                const uint32_t at = g_memory.Read<uint32_t>(table + c * 4) + i * 4;
                if (mixer == Mixer::Clears)
                    g_memory.Write<int32_t>(at, 0);
                else if (mixer == Mixer::Adds)
                    g_memory.Write<int32_t>(at, g_memory.Read<int32_t>(at) + (c == 0 ? 1000 : c == 4 ? 2000 : 0));
            }
        return 0;
    }
}

using namespace wiiu::snd;

namespace
{
    void PutSine(uint32_t count, double frequency, double rate, double amplitude)
    {
        for (uint32_t i = 0; i < count; i++)
            g_memory.Write<int16_t>(
                Data + i * 2, int16_t(std::lround(amplitude * std::sin(2 * Pi * frequency * i / rate))));
    }

    Voice MakeVoice(uint16_t format, uint32_t start, uint32_t end)
    {
        Voice voice;
        voice.format = format;
        voice.data = Data;
        voice.end = end;
        voice.envelope.volume = voice.tv[Left].volume = Unity;
        voice.Seek(g_memory.base, start);
        voice.SetPlaying(true);
        return voice;
    }

    constexpr uint32_t Delay = Voice::Taps / 2 + 1; // of the converter, in input samples
    bool Near(float value, float expected) { return std::fabs(value - expected) < 0.1f; }

    std::vector<float> Render(Voice& voice, uint32_t frames, uint32_t channel = Left)
    {
        std::vector<float> out;
        for (uint32_t f = 0; f < frames; f++)
        {
            Mix mix{};
            AddVoice(g_memory.base, voice, 1, mix);
            out.insert(out.end(), mix[channel], mix[channel] + FrameSamples);
        }
        return out;
    }

    // The part of `samples` that is not the sine of `frequency`, in dB under it; `amplitude` receives the sine's.
    double Residue(const std::vector<float>& samples, size_t from, double frequency, double& amplitude)
    {
        // A whole number of periods, so that the two projections are independent.
        const size_t count = size_t(std::floor(double(samples.size() - from) * frequency / 48000) * 48000 / frequency);
        double s = 0, c = 0, energy = 0;
        for (size_t i = 0; i < count; i++)
        {
            const double angle = 2 * Pi * frequency * double(i) / 48000, x = samples[from + i];
            s += x * std::sin(angle);
            c += x * std::cos(angle);
            energy += x * x;
        }
        amplitude = 2 * std::hypot(s, c) / double(count);
        const double sine = amplitude * amplitude / 2, rest = std::max(1e-9, energy / double(count) - sine);
        return 10 * std::log10(sine / rest);
    }

    void Pcm()
    {
        // At 48 kHz (a ratio of 1.5) the movies' samples come out as they are, only late.
        for (uint32_t i = 0; i < 1000; i++)
            g_memory.Write<int16_t>(Data + i * 2, int16_t(i * 31 - 15000));
        Voice voice = MakeVoice(Pcm16, 0, 999);
        voice.SetRatio(0x18000);
        const std::vector<float> out = Render(voice, 3);
        bool same = true;
        for (uint32_t i = 0; i < 400; i++)
            same &= out[i + Delay] == float(int32_t(i * 31) - 15000);
        EXPECT(same);
        EXPECT(voice.current == 3 * FrameSamples);

        g_memory.Write<uint8_t>(Data, 0x81);
        Voice bytes = MakeVoice(Pcm8, 0, 0);
        bytes.loops = true;
        EXPECT(Near(Render(bytes, 1).back(), -127 * 256));
    }

    void EndsAndLoops()
    {
        for (uint32_t i = 0; i < 100; i++)
            g_memory.Write<int16_t>(Data + i * 2, int16_t(5000 + i));
        Voice once = MakeVoice(Pcm16, 0, 99);
        const std::vector<float> out = Render(once, 5);
        EXPECT(!once.playing);
        EXPECT(out[140] > 5000);
        float jump = 0;
        for (size_t i = 50; i < out.size(); i++) // after its start, a step
            jump = std::max(jump, std::fabs(out[i] - out[i - 1]));
        EXPECT(jump < 300 && out.back() == 0 && !once.Audible()); // fades, does not click

        for (uint32_t i = 0; i < 100; i++)
            g_memory.Write<int16_t>(Data + i * 2, i < 92 ? 0 : 10000);
        Voice last = MakeVoice(Pcm16, 0, 99);
        EXPECT(std::ranges::max(Render(last, 5)) > 9500); // heard to its last sample, the converter's delay or not

        Voice loop = MakeVoice(Pcm16, 0, 99);
        loop.loops = true;
        loop.loop = 40; // 60 samples a turn: after 100, then every 60
        Render(loop, 10);
        EXPECT(loop.playing && loop.current == 40 + (960 - 100) % 60);

        // The game shortened a sound already past its new end: back to the loop, never on through the memory.
        loop.current = 500;
        Render(loop, 1);
        EXPECT(loop.playing && loop.current >= 40 && loop.current <= 99);
    }

    // One frame of ADPCM: 14 nibbles under `header`.
    void PutAdpcmFrame(uint32_t frame, uint8_t header, const int (&nibbles)[14])
    {
        const uint32_t at = Data + frame * 8;
        g_memory.Write<uint8_t>(at, header);
        for (uint32_t i = 0; i < 14; i += 2)
            g_memory.Write<uint8_t>(at + 1 + i / 2, uint8_t((nibbles[i] & 15) << 4 | (nibbles[i + 1] & 15)));
    }

    void AdpcmDecoding()
    {
        // Two frames, the second with a predictor: each sample is half the one before plus its residual.
        const int first[14] = { 1, 2, 3, 4, 5, 6, 7, -8, -7, -6, -5, -4, -3, -2 };
        const int second[14] = { 4, 0, 0, 0, 1, 1, 1, 1, -1, -1, -1, -1, 0, 7 };
        PutAdpcmFrame(0, 0x08, first);
        PutAdpcmFrame(1, 0x19, second);
        std::vector<float> expected;
        for (int n : first)
            expected.push_back(float(n * 256));
        for (int n : second)
            expected.push_back(float((int(expected.back()) * 1024 + n * 512 * 2048 + 1024) >> 11));

        Voice voice = MakeVoice(Adpcm, 2, 31);
        voice.coefficients[2] = 1024;
        voice.SetRatio(0x18000);
        voice.loops = true;
        voice.loop = 18; // the second frame's first sample
        voice.adpcmLoop = { 0x19, -512, 0 };
        const std::vector<float> out = Render(voice, 1);
        bool same = true;
        for (uint32_t i = 0; i < 28; i++)
            same &= out[i + Delay] == expected[i];
        for (uint32_t i = 14; i < 28; i++)
            same &= out[i + Delay + 14] == expected[i]; // the loop's saved state is the one the frame had
        EXPECT(same);
        EXPECT(voice.current >= 18 && voice.current <= 31);

        // A stream keeps its own last samples at the loop instead.
        Voice stream = MakeVoice(Adpcm, 18, 31);
        stream.coefficients[2] = 1024;
        stream.SetRatio(0x18000);
        stream.loops = stream.stream = true;
        stream.loop = 18;
        const std::vector<float> streamed = Render(stream, 1);
        EXPECT(streamed[Delay + 14] == float((int(streamed[Delay + 13]) * 1024 + 4 * 512 * 2048 + 1024) >> 11));

        // Moved into the middle of a frame, its header is the one there.
        stream.Seek(g_memory.base, 5);
        EXPECT(stream.adpcm.header == 0x08);
    }

    void Conversion()
    {
        for (double rate : { 22050.0, 32000.0, 44100.0 })
        {
            PutSine(8000, 441, rate, 10000);
            Voice voice = MakeVoice(Pcm16, 0, 7999);
            voice.SetRatio(uint32_t(rate / 32000 * 65536));
            double amplitude = 0;
            const double residue = Residue(Render(voice, 40), 200, 441, amplitude);
            EXPECT(std::fabs(amplitude - 10000) < 50 && residue > 45);
        }
        // Speech at 24 kHz: its highest sounds at their level, without their images above 12 kHz.
        PutSine(8000, 10000, 24000, 10000);
        Voice speech = MakeVoice(Pcm16, 0, 7999);
        speech.SetRatio(0xC000);
        double level = 0;
        const double images = Residue(Render(speech, 40), 200, 10000, level);
        EXPECT(std::fabs(level - 10000) < 100 && images > 60);
        Voice direct = MakeVoice(Pcm16, 0, 7999);
        direct.SetRatio(0x40000);
        direct.converts = false; // the ratio does not count
        Render(direct, 10);
        EXPECT(direct.current == 10 * GameSamples);

        for (double frequency : { 100.0, 1000.0, 12000.0 })
        {
            Upsampler upsampler;
            std::vector<float> out;
            for (uint32_t f = 0; f < 50; f++)
            {
                float in[GameSamples], frame[FrameSamples]{};
                for (uint32_t i = 0; i < GameSamples; i++)
                    in[i] = float(10000 * std::sin(2 * Pi * frequency * (f * GameSamples + i) / 32000));
                upsampler.Add(in, frame);
                out.insert(out.end(), frame, frame + FrameSamples);
            }
            double amplitude = 0;
            const double residue = Residue(out, 200, frequency, amplitude);
            EXPECT(std::fabs(amplitude - 10000) < 50 && residue > 60);
        }
    }

    void Volumes()
    {
        for (uint32_t i = 0; i < 10; i++)
            g_memory.Write<int16_t>(Data + i * 2, 10000);
        Voice voice = MakeVoice(Pcm16, 0, 9);
        voice.loops = true;
        voice.tv[Center] = { Unity / 4, 0 };
        voice.SetPlaying(false);
        voice.SetPlaying(true); // starts at its volumes, no ramp
        std::vector<float> out = Render(voice, 1, Center);
        EXPECT(Near(out[60], 2500));

        voice.envelope.delta = -64; // 96 samples of it: 0x8000 to 0x6800
        out = Render(voice, 1);
        EXPECT(voice.envelope.volume == Unity - 64 * 96);
        EXPECT(out[0] == 10000 && std::fabs(out[72] - 10000 * (1 - 0.1875 / 2)) < 1);
        voice.envelope.delta = -0x7FFF;
        Render(voice, 2);
        EXPECT(voice.envelope.volume == 0); // stops at 0

        voice.envelope = { Unity, 0, 1 };
        voice.tv[Left].volume = 0; // set at once by the game: reached over a frame, no step
        out = Render(voice, 2);
        EXPECT(std::fabs(out[72] - 5000) < 1 && out[FrameSamples] == 0);
    }

    void Routing()
    {
        Voice voice = MakeVoice(Pcm16, 0, 9);
        voice.loops = true;
        voice.drc[Right].volume = Unity;
        voice.SetPlaying(true);
        Mix mix{};
        AddVoice(g_memory.base, voice, 1, mix);
        EXPECT(Near(mix[Left][60], 10000) && mix[Right][60] == 0); // on the TV and the GamePad: once
        Voice gamePad = MakeVoice(Pcm16, 0, 9);
        gamePad.loops = true;
        gamePad.tv[Left] = {};
        gamePad.drc[Right] = { Unity, 0, 1 };
        Mix alone{};
        AddVoice(g_memory.base, gamePad, 1, alone);
        EXPECT(alone[Left][60] == 0 && Near(alone[Right][60], 10000));
        Mix muted{};
        AddVoice(g_memory.base, gamePad, 0, muted);
        EXPECT(muted[Right][60] == 0);
    }

    uint32_t Call(void (*function)(PPCContext& __restrict, uint8_t*), uint32_t a = 0, uint32_t b = 0, uint32_t c = 0,
        uint32_t d = 0, double f = 0)
    {
        static PPCContext ctx{};
        ctx.r3.u64 = a;
        ctx.r4.u64 = b;
        ctx.r5.u64 = c;
        ctx.r6.u64 = d;
        ctx.f1.f64 = f;
        function(ctx, g_memory.base);
        return ctx.r3.u32;
    }

    void Wait(double seconds) { std::this_thread::sleep_for(std::chrono::duration<double>(seconds)); }
    float LastSample(uint32_t channel)
    {
        std::lock_guard lock(g_outputMutex);
        return g_output[channel].empty() ? 0 : g_output[channel].back() * 32768;
    }

    // As the game: AX started, FMOD's callbacks set, then Bink's looping voice at 48 kHz, its position read as a clock.
    void EndToEnd()
    {
        EXPECT(Call(wiiu_export_AXIsInit) == 0);
        g_outputStart = Clock::now();
        Call(wiiu_export_AXInit);
        EXPECT(Call(wiiu_export_AXIsInit) == 1);
        Call(wiiu_export_AXGetDeviceMode, 0, Scratch);
        EXPECT(g_memory.Read<uint32_t>(Scratch) == 3);
        Call(wiiu_export_AXRegisterDeviceFinalMixCallback, 0, Callback);
        Call(wiiu_export_AXRegisterDeviceFinalMixCallback, 1, Callback + 4);

        constexpr uint32_t Loop = 48000;
        PutSine(Loop, 1000, 48000, 8000);
        const uint32_t voice = Call(wiiu_export_AXAcquireVoice, 31), other = Call(wiiu_export_AXAcquireVoice, 31);
        EXPECT(voice != 0 && other == voice + 0x58);
        g_memory.Write<uint16_t>(Scratch, 10);
        g_memory.Write<uint16_t>(Scratch + 2, 1);
        g_memory.Write<uint32_t>(Scratch + 4, 0);
        g_memory.Write<uint32_t>(Scratch + 8, Loop - 1);
        g_memory.Write<uint32_t>(Scratch + 12, 0);
        g_memory.Write<uint32_t>(Scratch + 16, Data);
        Call(wiiu_export_AXSetVoiceOffsets, voice, Scratch);
        Call(wiiu_export_AXSetVoiceSrcType, voice, 1);
        Call(wiiu_export_AXSetVoiceSrcRatio, voice, 0, 0, 0, 1.5);
        g_memory.Write<uint32_t>(Scratch, 0x80000000);
        Call(wiiu_export_AXSetVoiceVe, voice, Scratch);
        const uint32_t mix = Scratch + 0x100; // zeroed: 6 channels of 4 buses
        g_memory.Write<uint16_t>(mix + 1 * 16, 0x8000);
        Call(wiiu_export_AXSetVoiceDeviceMix, voice, 0, 0, mix);
        EXPECT(Call(wiiu_export_AXIsVoiceRunning, voice) == 0);
        const auto start = Clock::now();
        Call(wiiu_export_AXSetVoiceState, voice, 1);
        EXPECT(Call(wiiu_export_AXIsVoiceRunning, voice) == 1);
        EXPECT(AudioVoicesActive() == 1);
        Wait(0.4);
        Call(wiiu_export_AXGetVoiceOffsets, voice, Scratch);
        const double elapsed = std::chrono::duration<double>(Clock::now() - start).count();
        const double position = g_memory.Read<uint32_t>(Scratch + 12) / 48000.0;
        EXPECT(g_memory.Read<uint16_t>(Scratch) == 10 && g_memory.Read<uint32_t>(Scratch + 16) == Data);
        EXPECT(std::fabs(position - elapsed) < 0.1); // a loaded machine is late, never wrong by more
        {
            std::lock_guard lock(g_outputMutex);
            double amplitude = 0;
            const std::vector<float>& right = g_output[1];
            const auto begin = std::find_if(right.begin(), right.end(), [](float x) { return x != 0; });
            std::vector<float> heard(begin, right.end());
            const double residue = Residue(heard, 100, 1000, amplitude);
            EXPECT(heard.size() > 9600 && std::fabs(amplitude * 32768 - 8000) < 20 && residue > 60);
            EXPECT(std::all_of(g_output[0].begin(), g_output[0].end(), [](float x) { return x == 0; }));
        }

        Call(wiiu_export_AXSetVoiceState, voice, 0);
        EXPECT(Call(wiiu_export_AXIsVoiceRunning, voice) == 0);
        g_tvMixer = Mixer::Adds;
        Wait(0.1);
        EXPECT(std::fabs(LastSample(0) - 1000) < 1 && std::fabs(LastSample(2) - 2000) < 1); // the centre is the third
        g_drcMixer = Mixer::Adds;
        Wait(0.1);
        EXPECT(std::fabs(LastSample(0) - 1000) < 1); // on both: once
        g_tvMixer = Mixer::Silent;
        Wait(0.1);
        EXPECT(std::fabs(LastSample(0) - 1000) < 1); // the GamePad's alone
        g_tvMixer = Mixer::Clears;
        Wait(0.1);
        EXPECT(LastSample(0) == 0);
        g_layout = speakers::Stereo; // only the front pair is the game's to fill, or to clear
        Call(wiiu_export_AXGetDeviceMode, 0, Scratch);
        EXPECT(g_memory.Read<uint32_t>(Scratch) == 0);
        Wait(0.1);
        EXPECT(LastSample(0) == 0);
        g_tvMixer = Mixer::Adds;
        Wait(0.1);
        EXPECT(std::fabs(LastSample(0) - 1000) < 1 && LastSample(2) == 0);
        EXPECT(g_callbacks > 100);
        EXPECT(g_frameAllocations == 0);
        // The output's clock leads: its queue stays near its level.
        const uint32_t queued = HostAudioQueuedFrames();
        EXPECT(queued > 0 && queued < 20);
        EXPECT(AudioVoicesActive() == 0);

        // Played again, a voice keeps nothing of its last sound: the converter's state is the one the game gives.
        g_tvMixer = Mixer::Silent;
        g_layout = speakers::Surround;
        for (uint32_t i = 0; i < 100; i++)
            g_memory.Write<int16_t>(Data + i * 2, 0);
        const auto silence = [&] {
            for (uint32_t at = 0; at < 14; at += 2)
                g_memory.Write<uint16_t>(Scratch + 0x200 + at, at == 0 ? 1 : 0); // the ratio is 1
            Call(wiiu_export_AXSetVoiceSrc, voice, Scratch + 0x200);
        };
        g_memory.Write<uint16_t>(Scratch, 10);
        g_memory.Write<uint32_t>(Scratch + 8, 99);
        g_memory.Write<uint32_t>(Scratch + 12, 0);
        Call(wiiu_export_AXSetVoiceOffsets, voice, Scratch);
        silence();
        size_t from = 0;
        {
            std::lock_guard lock(g_outputMutex);
            from = g_output[1].size();
        }
        Call(wiiu_export_AXSetVoiceState, voice, 1);
        Wait(0.1);
        {
            std::lock_guard lock(g_outputMutex);
            EXPECT(g_output[1].size() > from);
            EXPECT(std::all_of(g_output[1].begin() + ptrdiff_t(from), g_output[1].end(),
                [](float x) { return std::fabs(x * 32768) < 1; }));
        }
        Call(wiiu_export_AXFreeVoice, voice);
        EXPECT(Call(wiiu_export_AXAcquireVoice, 31) == voice);
        // The game frees its mixer once AXQuit is back: no callback may be running then.
        g_tvMixer = Mixer::Slow;
        while (!g_inCallback)
            std::this_thread::yield();
        Call(wiiu_export_AXQuit);
        EXPECT(!g_inCallback);
        EXPECT(Call(wiiu_export_AXIsInit) == 0);
        const uint32_t callbacks = g_callbacks;
        Wait(0.05);
        EXPECT(g_callbacks == callbacks);
    }
}

int main()
{
    g_memory.base = static_cast<uint8_t*>(calloc(MemorySize, 1));
    Pcm();
    EndsAndLoops();
    AdpcmDecoding();
    Conversion();
    Volumes();
    Routing();
    EndToEnd();
    printf("Wii U sound test: %d checks, %d failures\n", checks, failures);
    fflush(stdout);
    std::_Exit(failures == 0 ? 0 : 1); // the sound's thread never ends
}
