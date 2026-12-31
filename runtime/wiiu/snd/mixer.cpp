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

            if (voice.current < voice.end) // a game may move the end behind the cursor
                voice.current++;
            else if (!voice.loops)
            {
                voice.playing = false;
                voice.tail = Voice::Taps / 2;
            }
            else
            {
                voice.current = voice.loop;
                if (!voice.stream)
                    voice.adpcm = voice.adpcmLoop;
            }
            return true;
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

        // A windowed sinc that reads a sound `phase` of an input sample after the centre tap; `cutoff`: of the input's
        // half rate.
        template <uint32_t Count>
        std::array<float, Count> Sinc(double phase, double cutoff)
        {
            constexpr int Centre = int(Count) / 2 - 1;
            double weights[Count], sum = 0;
            for (int i = 0; i < int(Count); i++)
            {
                const double x = i - Centre - phase, w = 2 * Pi * (x + Centre + 1) / (Count + 1);
                const double window = 0.42 - 0.5 * std::cos(w) + 0.08 * std::cos(2 * w); // Blackman
                weights[i] = (x == 0 ? cutoff : std::sin(Pi * cutoff * x) / (Pi * x)) * window;
                sum += weights[i];
            }
            std::array<float, Count> taps;
            for (uint32_t i = 0; i < Count; i++)
                taps[i] = float(weights[i] / sum);
            return taps;
        }

        // The three output phases of 32 to 48 kHz.
        const std::array<std::array<float, Upsampler::Taps>, 3> Weights = [] {
            std::array<std::array<float, Upsampler::Taps>, 3> taps;
            for (int phase = 0; phase < 3; phase++)
                taps[phase] = Sinc<Upsampler::Taps>(phase / 3.0, 0.97); // the images above 16 kHz stay out
            return taps;
        }();

        // The voices' phases, the last one for the interpolation: 24 and 32 kHz fall on them.
        constexpr uint32_t Phases = 96, OnePhase = Voice::OneInput / Phases;
        const std::array<std::array<float, Voice::Taps>, Phases + 1> VoiceWeights = [] {
            std::array<std::array<float, Voice::Taps>, Phases + 1> taps;
            for (uint32_t phase = 0; phase <= Phases; phase++)
                taps[phase] = Sinc<Voice::Taps>(double(phase) / Phases, 1);
            return taps;
        }();

        // The voice's sound at its position.
        float Interpolate(const Voice& voice)
        {
#pragma clang fp reassociate(on) // the sums vectorized
            if (voice.position == 0) // a 48 kHz sound comes out as it is
                return voice.inputs[Voice::Taps / 2 - 1];
            const auto &from = VoiceWeights[voice.position / OnePhase],
                       &to = VoiceWeights[voice.position / OnePhase + 1];
            const float part = float(voice.position % OnePhase) / OnePhase;
            float sum = 0;
            for (uint32_t t = 0; t < Voice::Taps; t++)
                sum += voice.inputs[t] * (from[t] + (to[t] - from[t]) * part);
            return sum;
        }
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
        tail = 0;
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
            if (voice.playing || voice.tail != 0)
            {
                voice.held = Interpolate(voice) * (envelope.from + envelope.step * float(i));
                voice.position += step;
                float sample = 0;
                for (; voice.position >= Voice::OneInput; voice.position -= Voice::OneInput)
                {
                    if (!Next(base, voice, sample))
                    {
                        if (voice.tail == 0)
                            break;
                        voice.tail--;
                        sample = voice.inputs[Voice::Taps - 1] * 0.95f;
                    }
                    memmove(voice.inputs, voice.inputs + 1, (Voice::Taps - 1) * sizeof(float));
                    voice.inputs[Voice::Taps - 1] = sample;
                }
                if (voice.position >= Voice::OneInput)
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
