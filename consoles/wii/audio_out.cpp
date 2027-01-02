#include "wii/audio_out.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <mutex>

namespace wii::audio_out
{
    namespace
    {
        std::mutex g_mutex;
        SDL_AudioStream* g_stream = nullptr;
        std::atomic<uint64_t> g_dropped{ 0 };
        std::atomic<uint64_t> g_underruns{ 0 }; // device pulls the queue could not fill
        std::atomic<bool> g_dry{ false };       // one since Play last looked
        bool g_holding = false;                 // under g_mutex: the device paused until ReserveBytes are queued
        // The [perf] line's window, under g_mutex.
        struct Window
        {
            std::chrono::steady_clock::time_point start{};
            uint64_t bytes = 0;
            int queuedMin = 0, queuedMax = 0;
            uint64_t dropped = 0, underruns = 0;
        } g_window;
        float g_queuedMs = ReserveMs; // under g_mutex: the queue's mean while the device plays
        float g_rate = 1.0f;          // under g_mutex: the stream's
        float g_gain = 1.0f; // under g_mutex
        constexpr uint32_t BytesPerFrame = 4; // 16-bit stereo
        constexpr uint32_t MostQueuedBytes = SampleRate * BytesPerFrame / 1000 * MostQueuedMs;
        constexpr uint32_t ReserveBytes = SampleRate * BytesPerFrame / 1000 * ReserveMs;
        constexpr size_t LargestBuffer = 4096; // AX's are 384 bytes; anything larger goes in pieces
        constexpr auto PerfPeriod = std::chrono::seconds(5);

        void SDLCALL Pulled(void*, SDL_AudioStream*, int additional, int)
        {
            if (additional > 0)
            {
                g_underruns++;
                g_dry = true;
            }
        }

        // The host's clock and the device's drift apart: the rate follows the queue's mean (over about a second), so
        // neither end of the queue is reached.
        void Trim(int queued)
        {
            g_queuedMs += (float(queued) * 1000 / (SampleRate * BytesPerFrame) - g_queuedMs) / 256;
            const float rate = RateFor(g_queuedMs);
            if (std::fabs(rate - g_rate) < 0.0001f)
                return;
            g_rate = rate;
            SDL_SetAudioStreamFrequencyRatio(g_stream, rate);
        }

        int Ms(int bytes) { return bytes * 1000 / int(SampleRate * BytesPerFrame); }

        // Every 5 s, what the device got: the sound fed against the time passed, the queue's depth, what was lost.
        void Measure(int queued)
        {
            const auto now = std::chrono::steady_clock::now();
            Window& w = g_window;
            if (w.start == std::chrono::steady_clock::time_point{})
                w = { now, 0, queued, queued, g_dropped.load(), g_underruns.load() };
            w.queuedMin = std::min(w.queuedMin, queued);
            w.queuedMax = std::max(w.queuedMax, queued);
            if (now - w.start < PerfPeriod)
                return;
            const uint64_t dropped = g_dropped.load(), underruns = g_underruns.load();
            fprintf(stderr, "[perf] audio: %.2f s of sound in %.2f s, queued %d-%d ms, %llu underruns, %llu dropped\n",
                double(w.bytes) / (SampleRate * BytesPerFrame), std::chrono::duration<double>(now - w.start).count(),
                Ms(w.queuedMin), Ms(w.queuedMax), (unsigned long long)(underruns - w.underruns),
                (unsigned long long)(dropped - w.dropped));
            w = { now, 0, queued, queued, dropped, underruns };
        }
    } // namespace

    float RateFor(float queuedMs) { return 1 + std::clamp(queuedMs / ReserveMs - 1, -1.0f, 1.0f) * MostTrim; }

    void ToHost(const uint8_t* bigEndian, size_t bytes, int16_t* out)
    {
        for (size_t i = 0; i + 1 < bytes; i += 2)
            out[i / 2] = int16_t(uint16_t(bigEndian[i] << 8 | bigEndian[i + 1]));
    }

    bool Start()
    {
        std::lock_guard lock(g_mutex);
        if (g_stream != nullptr)
            return true;
        // SDL would turn SIGINT and SIGTERM into a quit event that nothing reads here: the process could not be
        // stopped. The host's own handlers keep them.
        SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1");
        if (!SDL_WasInit(SDL_INIT_AUDIO) && !SDL_InitSubSystem(SDL_INIT_AUDIO))
        {
            fprintf(stderr, "[audio] no audio: %s\n", SDL_GetError());
            return false;
        }
        const SDL_AudioSpec spec{ SDL_AUDIO_S16, 2, int(SampleRate) };
        g_stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);
        if (g_stream == nullptr)
        {
            fprintf(stderr, "[audio] no audio device: %s\n", SDL_GetError());
            return false;
        }
        SDL_SetAudioStreamGain(g_stream, g_gain);
        SDL_SetAudioStreamGetCallback(g_stream, Pulled, nullptr);
        g_window = {};
        g_dry = false;
        g_queuedMs = ReserveMs;
        g_rate = 1.0f;
        g_holding = true; // SDL opens it paused: Play starts it once the reserve is queued
        fprintf(stderr, "[audio] %s, 16-bit stereo at %u Hz\n", SDL_GetCurrentAudioDriver(), SampleRate);
        return true;
    }

    uint32_t VolumeOf(std::string_view setting)
    {
        uint32_t percent = 100;
        const auto [end, error] = std::from_chars(setting.data(), setting.data() + setting.size(), percent);
        return error == std::errc() && end == setting.data() + setting.size() && percent <= 100 ? percent : 100;
    }

    void SetVolume(uint32_t percent)
    {
        std::lock_guard lock(g_mutex);
        g_gain = float(std::min<uint32_t>(percent, 100)) / 100.0f;
        if (g_stream != nullptr)
            SDL_SetAudioStreamGain(g_stream, g_gain);
    }

    void Stop()
    {
        std::lock_guard lock(g_mutex);
        if (g_stream != nullptr)
            SDL_DestroyAudioStream(g_stream);
        g_stream = nullptr;
    }

    void Play(const uint8_t* bigEndian, size_t bytes)
    {
        std::lock_guard lock(g_mutex);
        if (g_stream == nullptr)
            return;
        // The buffers come at the timers' pace, with the guest's and the timer thread's jitter: the device plays from
        // a reserve, refilled after it ran dry (paused before this buffer goes in, or the device would take it alone).
        if (g_dry.exchange(false) && !g_holding)
        {
            SDL_PauseAudioStreamDevice(g_stream);
            g_holding = true;
        }
        const int queued = SDL_GetAudioStreamQueued(g_stream);
        Measure(queued);
        if (!g_holding)
            Trim(queued);
        if (queued >= int(MostQueuedBytes))
        {
            g_dropped++;
            return;
        }
        g_window.bytes += bytes;
        int16_t samples[LargestBuffer / 2];
        for (size_t at = 0; at < bytes; at += LargestBuffer)
        {
            const size_t piece = bytes - at < LargestBuffer ? bytes - at : LargestBuffer;
            ToHost(bigEndian + at, piece & ~size_t(1), samples);
            SDL_PutAudioStreamData(g_stream, samples, int(piece & ~size_t(1)));
        }
        if (g_holding && SDL_GetAudioStreamQueued(g_stream) >= int(ReserveBytes))
        {
            SDL_ResumeAudioStreamDevice(g_stream);
            g_holding = false;
        }
    }

    uint32_t Queued()
    {
        std::lock_guard lock(g_mutex);
        const int queued = g_stream != nullptr ? SDL_GetAudioStreamQueued(g_stream) : 0;
        return queued > 0 ? uint32_t(queued) : 0;
    }

    uint64_t Dropped() { return g_dropped.load(); }

    float Gain()
    {
        std::lock_guard lock(g_mutex);
        return g_stream != nullptr ? SDL_GetAudioStreamGain(g_stream) : g_gain;
    }
}
