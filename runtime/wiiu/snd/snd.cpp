// snd_core (AX) and snd_user on the host (docs/runtime/wiiu/sound.md): the voices' setters, and the 3 ms frame that
// mixes them, calls the game's final mix callback and queues the result to the computer's output (host/audio.h).
#include "gpu/frame_stats.h"
#include "host/audio.h"
#include "host/speakers.h"
#include "host/pause.h"
#include "platform/platform.h"
#include "wiiu/guest.h"
#include "wiiu/snd/mixer.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <mutex>
#include <thread>

namespace wiiu::snd
{
    namespace
    {
        // The console has 96 and drops the one of the lowest priority when a game asks for more; with these to spare
        // (FMOD takes at most 96, Bink 8) none is ever dropped, so the game's drop callbacks are never called.
        constexpr uint32_t VoiceCount = 128;
        constexpr uint32_t VoiceSize = 0x58; // AXVoice: the game only passes it back and clears its callbacks
        constexpr uint32_t TvDevice = 0, DrcDevice = 1, Devices = 2;
        constexpr uint32_t Buses =
            4; // the main one, then three for effects, which the game has no callback to bring back
        constexpr uint32_t Mode6Channels = 3, ModeStereo = 0; // AXGetDeviceMode's

        std::timed_mutex g_frameMutex; // held by a whole frame, the game's callbacks included
        std::mutex g_mutex; // the voices and the callbacks' addresses; never held while the game's code runs
        Voice g_voices[VoiceCount];
        uint32_t g_guestVoices = 0;
        uint32_t g_finalMix[Devices]{};
        std::atomic<bool> g_running{ false };
        std::atomic<uint32_t> g_underruns{ 0 }; // frames that found the output's queue empty

        // The final mix callback's argument: the address of a table of the channels' buffers, then 16 bits each: the
        // channels in, the samples, the devices, the channels out. The table and the buffers follow it here.
        uint32_t g_finalMixData = 0;
        constexpr uint32_t MixTable = 0x10, MixBuffers = 0x40, MixBufferSize = GameSamples * 4;

        void LogOnce(std::atomic<bool>& logged, const char* what)
        {
            if (!logged.exchange(true))
                fprintf(stderr, "[wiiu] sound: %s\n", what);
        }

        Voice* VoiceAt(uint32_t address)
        {
            const uint32_t index = (address - g_guestVoices) / VoiceSize;
            return address >= g_guestVoices && index < VoiceCount ? &g_voices[index] : nullptr;
        }

        // Runs `change` on the voice named by the call's first argument, between two frames.
        template <typename Change>
        void With(PPCContext& ctx, Change change)
        {
            {
                std::lock_guard lock(g_mutex);
                if (Voice* voice = VoiceAt(ctx.r3.u32))
                    change(*voice);
            }
            Return(ctx, 0);
        }

        template <uint32_t Count>
        void ReadMix(Volume (&volumes)[Count], uint32_t address)
        {
            for (uint32_t c = 0; c < Count; c++)
            {
                const uint32_t at = address + c * Buses * 4;
                volumes[c].volume = address != 0 ? g_memory.Read<uint16_t>(at) : 0;
                volumes[c].delta = address != 0 ? g_memory.Read<int16_t>(at + 2) : 0;
            }
        }

        // The game mixes in stereo; told of six channels, its callback copies the front pair to the back one, which the
        // stereo output's fold would add to the front again.
        uint32_t OutputChannels() { return speakers::Channels(HostAudioLayout()); }

        enum class Added
        {
            Nothing,
            Sound,
            Muted
        };

        // Calls the game's final mix callback of `device` on silence and gives what it added. A 1 left in each sample
        // tells a game that adds nothing from one that clears the buffers (it mutes the console's output).
        Added CallFinalMix(PPCContext& ctx, uint8_t* base, uint32_t device, float (&added)[Channels][GameSamples])
        {
            uint32_t callback = 0;
            {
                std::lock_guard lock(g_mutex);
                callback = g_finalMix[device];
            }
            if (callback == 0)
                return Added::Nothing;
            const uint32_t buffers = g_finalMixData + MixBuffers, channels = OutputChannels();
            g_memory.Write<uint32_t>(g_finalMixData, g_finalMixData + MixTable);
            g_memory.Write<uint16_t>(g_finalMixData + 4, Channels);
            g_memory.Write<uint16_t>(g_finalMixData + 6, GameSamples);
            g_memory.Write<uint16_t>(g_finalMixData + 8, 1);
            g_memory.Write<uint16_t>(g_finalMixData + 10, uint16_t(channels));
            for (uint32_t c = 0; c < Channels; c++)
                g_memory.Write<uint32_t>(g_finalMixData + MixTable + c * 4, buffers + c * MixBufferSize);
            for (uint32_t i = 0; i < Channels * GameSamples; i++)
                g_memory.Write<int32_t>(buffers + i * 4, 1);
            CallGuest(ctx, base, callback, { g_finalMixData });
            int32_t all = 0, changed = 0;
            for (uint32_t c = 0; c < channels; c++)
                for (uint32_t i = 0; i < GameSamples; i++)
                {
                    const int32_t sample = g_memory.Read<int32_t>(buffers + c * MixBufferSize + i * 4);
                    all |= sample;
                    changed |= sample - 1;
                    added[c][i] = float(sample - 1);
                }
            return all == 0 ? Added::Muted : changed != 0 ? Added::Sound : Added::Nothing;
        }

        // Gathers the frames in the host's, which are larger.
        void Submit(const Mix& mix)
        {
            // AX's channels in the host's order (host/speakers.h): FL, FR, C, LFE, BL, BR.
            constexpr uint32_t Order[Channels] = { Left, Right, Center, Lfe, SurroundLeft, SurroundRight };
            static float frame[AudioFrameChannels * AudioFrameSamples];
            static uint32_t filled = 0;
            for (uint32_t i = 0; i < FrameSamples; i++)
            {
                for (uint32_t c = 0; c < Channels; c++)
                    frame[c * AudioFrameSamples + filled] = mix[Order[c]][i] / 32768;
                if (++filled == AudioFrameSamples)
                {
                    HostAudioSubmit(frame);
                    filled = 0;
                }
            }
        }

        void Frame(PPCContext& ctx, uint8_t* base)
        {
            static Upsampler upsamplers[Channels];
            float game[Channels][GameSamples]{}, drc[Channels][GameSamples]{};
            Mix mix{};
            // The game sends its sound to the TV or, played on the GamePad alone, there: the computer plays either
            // (both at once would be twice as loud). Its callbacks run in any case: its mixer follows them.
            const Added tv = CallFinalMix(ctx, base, TvDevice, game);
            if (CallFinalMix(ctx, base, DrcDevice, drc) == Added::Sound && tv == Added::Nothing)
                memcpy(game, drc, sizeof(game));
            const bool muted = tv == Added::Muted;
            if (muted)
                memset(game, 0, sizeof(game));
            for (uint32_t c = 0; c < Channels; c++)
                upsamplers[c].Add(game[c], mix[c]);
            {
                std::lock_guard lock(g_mutex);
                for (Voice& voice : g_voices)
                    AddVoice(base, voice, muted ? 0.0f : 1.0f, mix);
            }
            Submit(mix);
        }

        // One frame every 3 ms, evenly: the game reads the voices' positions as clocks (Bink's ring, FMOD's mixer). The
        // computer's output sets the pace: the level of its queue trims the period, as in the Xbox 360 host.
        void Run(PPCContext& ctx, uint8_t* base)
        {
            constexpr auto Period = std::chrono::nanoseconds(3'000'000);
            constexpr int32_t TargetQueuedFrames = 6; // ~32 ms of latency
            static const Mix silence{};
            PlatformSetThreadTimingCritical(3000);
            gpu::framestats::RegisterThread(gpu::framestats::Thread::Audio, PlatformThreadCpuClock());
            auto next = std::chrono::steady_clock::now(), reported = next;
            uint32_t emptyAtStart = 0, underrunsReported = 0;
            while (true)
            {
                {
                    std::lock_guard frame(g_frameMutex);
                    if (g_running && !hostpause::Paused())
                        Frame(ctx, base);
                    else
                        Submit(silence);
                }
                next += Period;
                if (HostAudioActive())
                {
                    const uint32_t queued = HostAudioQueuedFrames();
                    if (queued == 0 && ++emptyAtStart > 32) // the queue fills in the first tenth of a second
                        g_underruns++;
                    next += Period * (int32_t(queued) - TargetQueuedFrames) / 64;
                }
                const auto now = std::chrono::steady_clock::now();
                if (now - reported >= std::chrono::seconds(5))
                {
                    if (g_underruns != underrunsReported)
                        fprintf(stderr, "[audio] the output ran dry: %u frames late in 5 s\n",
                            g_underruns - underrunsReported);
                    underrunsReported = g_underruns;
                    reported = now;
                }
                if (now - next > Period * 10)
                    next = now; // after a stall, resume at once instead of catching up in a burst
                std::this_thread::sleep_until(next);
            }
        }
    }
}

using namespace wiiu;
using namespace wiiu::snd;

uint32_t AudioUnderruns() { return g_underruns; }

uint32_t AudioVoicesActive()
{
    std::lock_guard lock(g_mutex);
    return uint32_t(std::count_if(std::begin(g_voices), std::end(g_voices), [](const Voice& v) { return v.playing; }));
}

WIIU_EXPORT(AXInit)
{
    static std::once_flag once;
    std::call_once(once, [] {
        g_guestVoices = g_memory.SystemAlloc(VoiceCount * VoiceSize);
        g_finalMixData = g_memory.SystemAlloc(MixBuffers + Channels * MixBufferSize, 0x40);
        g_running = true;
        // The console calls the game back on the core that started AX, above every thread.
        StartGuestThread("AX", CurrentCore(), 0, Run);
    });
    g_running = true;
}

WIIU_EXPORT(AXQuit)
{
    g_running = false;
    // The game frees its mixer next: a callback of its own still running would read it. On the console none can be. Not
    // for ever: the callback may wait for what this thread holds.
    std::unique_lock frame(g_frameMutex, std::chrono::milliseconds(100));
    std::lock_guard lock(g_mutex);
    std::fill(std::begin(g_voices), std::end(g_voices), Voice{});
    std::fill(std::begin(g_finalMix), std::end(g_finalMix), 0u);
}

WIIU_EXPORT(AXIsInit) { Return(ctx, g_running); }

WIIU_EXPORT(AXGetDeviceMode)
{
    g_memory.Write<uint32_t>(Arg(ctx, base, 1), OutputChannels() == Channels ? Mode6Channels : ModeStereo);
    Return(ctx, 0);
}

WIIU_EXPORT(AXRegisterDeviceFinalMixCallback)
{
    const uint32_t device = Arg(ctx, base, 0);
    if (device < Devices)
    {
        std::lock_guard lock(g_mutex);
        g_finalMix[device] = Arg(ctx, base, 1);
    }
    Return(ctx, 0);
}

WIIU_EXPORT(AXRegisterAuxCallback)
{
    static std::atomic<bool> logged;
    if (Arg(ctx, base, 3) != 0)
        LogOnce(logged, "an effect callback (AXRegisterAuxCallback): its buses are not mixed");
    Return(ctx, 0);
}

WIIU_EXPORT(AXSetDeviceUpsampleStage)
{
    static std::atomic<bool> logged;
    if (Arg(ctx, base, 1) != 1)
        LogOnce(logged, "a final mix callback at 48 kHz (AXSetDeviceUpsampleStage): it still gets 32 kHz");
    Return(ctx, 0);
}

// Nothing to do on the host: no limit of voices or of processor time, no console to configure; the effect the game
// shuts down is never started (it does not link AXFXMultiChReverbInit).
WIIU_EXPORT(AXSetMaxVoices) { Return(ctx, 0); }
WIIU_EXPORT(AXRegisterExceedCallback) { Return(ctx, 0); }
WIIU_EXPORT(AXSetDRCVSMode) { Return(ctx, 0); }
WIIU_EXPORT(AXSetDefaultMixerSelect) { Return(ctx, 0); }
WIIU_EXPORT(AXSetDeviceRemixMatrix) { Return(ctx, 0); }
WIIU_EXPORT(AXFXSetHooks) {}
WIIU_EXPORT(AXFXMultiChReverbShutdown) {}

// A group of changes a frame must not split. Each setter is whole by itself and the game's one group (a loop's flag,
// then its end) is harmless when split, so nothing is held: a thread stopped inside the group cannot stop the sound.
WIIU_EXPORT(AXVoiceBegin) { Return(ctx, 0); }
WIIU_EXPORT(AXVoiceEnd) { Return(ctx, 0); }

WIIU_EXPORT(AXAcquireVoice)
{
    std::lock_guard lock(g_mutex);
    Voice* const free =
        std::find_if(std::begin(g_voices), std::end(g_voices), [](const Voice& voice) { return !voice.acquired; });
    if (free == std::end(g_voices))
    {
        static std::atomic<bool> logged;
        LogOnce(logged, "no voice left");
        Return(ctx, 0);
        return;
    }
    *free = Voice{};
    free->acquired = true;
    Return(ctx, g_guestVoices + uint32_t(free - g_voices) * VoiceSize);
}

WIIU_EXPORT(AXFreeVoice)
{
    With(ctx, [](Voice& voice) { voice.acquired = voice.playing = false; });
}

WIIU_EXPORT(AXIsVoiceRunning)
{
    std::lock_guard lock(g_mutex);
    const Voice* voice = VoiceAt(Arg(ctx, base, 0));
    Return(ctx, voice != nullptr && voice->playing);
}

WIIU_EXPORT(AXSetVoiceState)
{
    With(ctx, [&](Voice& voice) { voice.SetPlaying(Arg(ctx, base, 1) != 0); });
}

WIIU_EXPORT(AXSetVoiceType)
{
    With(ctx, [&](Voice& voice) { voice.stream = Arg(ctx, base, 1) != 0; });
}

// AXPBOFFSETS: the format, the loop's flag, the loop, end and current offsets, the data's address.
WIIU_EXPORT(AXSetVoiceOffsets)
{
    With(ctx, [&](Voice& voice) {
        const uint32_t from = Arg(ctx, base, 1);
        voice.format = g_memory.Read<uint16_t>(from);
        voice.loops = g_memory.Read<uint16_t>(from + 2) != 0;
        voice.loop = g_memory.Read<uint32_t>(from + 4);
        voice.end = g_memory.Read<uint32_t>(from + 8);
        voice.data = g_memory.Read<uint32_t>(from + 16);
        voice.Seek(base, g_memory.Read<uint32_t>(from + 12));
        static std::atomic<bool> logged;
        if (voice.format != Adpcm && voice.format != Pcm16 && voice.format != Pcm8)
            LogOnce(logged, "a voice's format is not known: played as 8-bit");
    });
}

WIIU_EXPORT(AXGetVoiceOffsets)
{
    With(ctx, [&](const Voice& voice) {
        const uint32_t to = Arg(ctx, base, 1);
        g_memory.Write<uint16_t>(to, voice.format);
        g_memory.Write<uint16_t>(to + 2, voice.loops);
        g_memory.Write<uint32_t>(to + 4, voice.loop);
        g_memory.Write<uint32_t>(to + 8, voice.end);
        g_memory.Write<uint32_t>(to + 12, voice.current);
        g_memory.Write<uint32_t>(to + 16, voice.data);
    });
}

WIIU_EXPORT(AXSetVoiceCurrentOffset)
{
    With(ctx, [&](Voice& voice) { voice.Seek(base, Arg(ctx, base, 1)); });
}

WIIU_EXPORT(AXSetVoiceEndOffset)
{
    With(ctx, [&](Voice& voice) { voice.end = Arg(ctx, base, 1); });
}

WIIU_EXPORT(AXSetVoiceLoop)
{
    With(ctx, [&](Voice& voice) { voice.loops = Arg(ctx, base, 1) != 0; });
}

// The coefficients, a gain (always 0), then the state the data starts from.
WIIU_EXPORT(AXSetVoiceAdpcm)
{
    With(ctx, [&](Voice& voice) {
        const uint32_t from = Arg(ctx, base, 1);
        for (uint32_t i = 0; i < 16; i++)
            voice.coefficients[i] = g_memory.Read<int16_t>(from + i * 2);
        voice.adpcm = { g_memory.Read<uint16_t>(from + 34), g_memory.Read<int16_t>(from + 36),
            g_memory.Read<int16_t>(from + 38) };
    });
}

WIIU_EXPORT(AXSetVoiceAdpcmLoop)
{
    With(ctx, [&](Voice& voice) {
        const uint32_t from = Arg(ctx, base, 1);
        voice.adpcmLoop = { g_memory.Read<uint16_t>(from), g_memory.Read<int16_t>(from + 2),
            g_memory.Read<int16_t>(from + 4) };
    });
}

// The converter's state: the ratio, the position between two samples, the last four samples.
WIIU_EXPORT(AXSetVoiceSrc)
{
    With(ctx, [&](Voice& voice) {
        const uint32_t from = Arg(ctx, base, 1);
        voice.SetRatio(g_memory.Read<uint32_t>(from));
        voice.position = g_memory.Read<uint16_t>(from + 4) * 3;
        std::ranges::fill(voice.inputs, 0.0f); // the console keeps no older ones
        for (uint32_t i = 0; i < 4; i++)
            voice.inputs[Voice::Taps - 4 + i] = g_memory.Read<int16_t>(from + 6 + i * 2);
    });
}

WIIU_EXPORT(AXSetVoiceSrcRatio)
{
    With(ctx, [&](Voice& voice) { voice.SetRatio(uint32_t(std::clamp(ctx.f1.f64, 0.0, 1000.0) * 65536)); });
}

// Which filter the console uses (linear, everywhere in the game): the host's own replaces them all.
WIIU_EXPORT(AXSetVoiceSrcType)
{
    With(ctx, [&](Voice& voice) { voice.converts = Arg(ctx, base, 1) != 0; });
}

WIIU_EXPORT(AXSetVoiceVe)
{
    With(ctx, [&](Voice& voice) {
        const uint32_t from = Arg(ctx, base, 1);
        voice.envelope.volume = g_memory.Read<uint16_t>(from);
        voice.envelope.delta = g_memory.Read<int16_t>(from + 2);
    });
}

// AXSetVoiceDeviceMix(voice, device, the device's number, mix): for each channel, for each bus, a volume and its
// change.
WIIU_EXPORT(AXSetVoiceDeviceMix)
{
    With(ctx, [&](Voice& voice) {
        const uint32_t device = Arg(ctx, base, 1), number = Arg(ctx, base, 2), mix = Arg(ctx, base, 3);
        if (device == TvDevice)
            ReadMix(voice.tv, mix);
        else if (device == DrcDevice && number == 0)
            ReadMix(voice.drc, mix);
    });
}
