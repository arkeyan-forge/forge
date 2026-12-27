#include "wiiu/snd/mixer.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace wiiu::snd
{
    namespace
    {
        // Decodes the sample at the cursor and moves on. False: the voice has ended.
        bool Next(const uint8_t* base, Voice& voice, float& sample)
        {
            if (!voice.playing)
                return false;
            if (voice.format == Adpcm)
            {
                if ((voice.current & 15) < 2)
                {
                    voice.adpcm.header = base[uint32_t(voice.data + voice.current / 2)];
                    voice.current = (voice.current & ~15u) + 2;
                }
                const uint8_t pair = base[uint32_t(voice.data + voice.current / 2)];
                const int nibble = voice.current & 1 ? pair & 15 : pair >> 4;
                const int32_t residual = (nibble < 8 ? nibble : nibble - 16) * (1 << (voice.adpcm.header & 15));
                const int16_t* pairOf = &voice.coefficients[(voice.adpcm.header >> 4 & 7) * 2];
                const int64_t value =
                    (int64_t(pairOf[0]) * voice.adpcm.history1 + int64_t(pairOf[1]) * voice.adpcm.history2 +
                        int64_t(residual) * 2048 + 1024) >>
                    11;
                voice.adpcm.history2 = voice.adpcm.history1;
                voice.adpcm.history1 = int16_t(std::clamp<int64_t>(value, -32768, 32767));
                sample = voice.adpcm.history1;
            }
            else if (voice.format == Pcm16)
            {
                const uint8_t* p = base + uint32_t(voice.data + voice.current * 2);
                sample = int16_t(p[0] << 8 | p[1]);
            }
            else
                sample = float(int8_t(base[uint32_t(voice.data + voice.current)])) * 256;

            if (voice.current != voice.end)
                voice.current++;
            else if (!voice.loops)
                voice.playing = false;
            else
            {
                voice.current = voice.loop;
                if (!voice.stream)
                    voice.adpcm = voice.adpcmLoop;
            }
            return true;
        }

        // Lagrange's cubic through the four inputs, at `t` between the two middle ones.
        float Interpolate(const float (&in)[4], float t)
        {
            const float a = t + 1, b = t - 1, c = t - 2;
            return in[1] * a * b * c / 2 - in[2] * a * t * c / 2 + in[3] * a * t * b / 6 - in[0] * t * b * c / 6;
        }

        // A volume over one frame.
        struct Ramp
        {
            float from, step;
            explicit Ramp(Volume& volume)
            {
                volume.volume = uint16_t(std::clamp(volume.volume + volume.delta * int32_t(GameSamples), 0, 0xFFFF));
                const float target = float(volume.volume) / Unity;
                from = volume.applied;
                step = (target - from) / FrameSamples;
                volume.applied = target;
            }
            bool Silent() const { return from == 0 && step == 0; }
        };

        constexpr double Pi = 3.14159265358979323846;

        // The taps of each of the three output phases (0, 1/3 and 2/3 of an input sample after the centre tap).
        const std::array<std::array<float, Upsampler::Taps>, 3> Weights = [] {
            constexpr int Count = Upsampler::Taps, Centre = Count / 2 - 1;
            constexpr double Cutoff = 0.97; // of the input's half rate: the images above 16 kHz stay out
            std::array<std::array<float, Upsampler::Taps>, 3> taps{};
            for (int phase = 0; phase < 3; phase++)
            {
                double weights[Count], sum = 0;
                for (int i = 0; i < Count; i++)
                {
                    const double x = i - Centre - phase / 3.0, w = 2 * Pi * (x + Centre + 1) / (Count + 1);
                    const double window = 0.42 - 0.5 * std::cos(w) + 0.08 * std::cos(2 * w); // Blackman
                    weights[i] = (x == 0 ? Cutoff : std::sin(Pi * Cutoff * x) / (Pi * x)) * window;
                    sum += weights[i];
                }
                for (int i = 0; i < Count; i++)
                    taps[phase][i] = float(weights[i] / sum);
            }
            return taps;
        }();
    }

    void Voice::SetPlaying(bool play)
    {
        if (play && !Audible())
        {
            // From silence: at its volume at once, or each sound's attack would be softened.
            const auto start = [](Volume& volume) { volume.applied = float(volume.volume) / Unity; };
            start(envelope);
            std::ranges::for_each(tv, start);
            std::ranges::for_each(drc, start);
        }
        playing = play;
    }

    void Voice::Seek(const uint8_t* base, uint32_t offset)
    {
        current = offset;
        if (format == Adpcm)
            adpcm.header = base[uint32_t(data + (offset & ~15u) / 2)];
    }

    void AddVoice(const uint8_t* base, Voice& voice, float gain, Mix& mix)
    {
        if (!voice.Audible())
            return;

        float samples[FrameSamples];
        const uint32_t step = voice.converts ? voice.ratio * 2 : 0x20000;
        const Ramp envelope(voice.envelope);
        for (uint32_t i = 0; i < FrameSamples; i++)
        {
            if (voice.playing)
            {
                voice.held = Interpolate(voice.inputs, float(voice.position) / Voice::OneInput) *
                             (envelope.from + envelope.step * float(i));
                voice.position += step;
                float sample = 0;
                for (; voice.position >= Voice::OneInput; voice.position -= Voice::OneInput)
                {
                    if (!Next(base, voice, sample))
                        break;
                    memmove(voice.inputs, voice.inputs + 1, 3 * sizeof(float));
                    voice.inputs[3] = sample;
                }
                if (!voice.playing)
                    voice.position %= Voice::OneInput;
            }
            else
                voice.held = std::fabs(voice.held) < 1 ? 0 : voice.held * 0.95f;
            samples[i] = voice.held * gain;
        }

        const auto add = [&](Volume* volumes, uint32_t count) {
            bool heard = false;
            for (uint32_t c = 0; c < count; c++)
            {
                const Ramp ramp(volumes[c]);
                if (ramp.Silent())
                    continue;
                heard = true;
                for (uint32_t i = 0; i < FrameSamples; i++)
                    mix[c][i] += samples[i] * (ramp.from + ramp.step * float(i));
            }
            return heard;
        };
        if (!add(voice.tv, Channels))
            add(voice.drc, DrcChannels);
    }

    void Upsampler::Add(const float (&in)[GameSamples], float (&out)[FrameSamples])
    {
#pragma clang fp reassociate(on) // the sums vectorized
        memcpy(m_history + Taps - 1, in, sizeof(in));
        for (uint32_t i = 0; i < FrameSamples; i++)
        {
            const float* from = m_history + i * 2 / 3;
            const auto& weights = Weights[i * 2 % 3];
            float sum = 0;
            for (uint32_t t = 0; t < Taps; t++)
                sum += from[t] * weights[t];
            out[i] += sum;
        }
        memmove(m_history, m_history + GameSamples, (Taps - 1) * sizeof(float));
    }
}
