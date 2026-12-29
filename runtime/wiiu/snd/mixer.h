#pragma once

// AX's voices decoded and mixed as the console's DSP does, but at the host's 48 kHz: the console mixes at 32 kHz and
// interpolates linearly, which dulls the 48 kHz movies. The game's own mix, 32 kHz by AX's contract, goes through
// Upsampler. Pure functions of the guest's memory and the voice: no lock, no allocation.
#include <algorithm>
#include <cstdint>

namespace wiiu::snd
{
    constexpr uint32_t GameSamples = 96;  // a 3 ms frame at AX's 32 kHz, what the game's callback fills
    constexpr uint32_t FrameSamples = 144; // the same 3 ms at the output's 48 kHz
    constexpr uint32_t Channels = 6;      // the TV's, in AX's order
    constexpr uint32_t DrcChannels = 4;   // the GamePad's: the first four of the same order
    constexpr uint16_t Unity = 0x8000;    // a volume of 1

    enum Channel : uint32_t
    {
        Left,
        Right,
        SurroundLeft,
        SurroundRight,
        Center,
        Lfe
    };

    enum Format : uint16_t
    {
        Adpcm = 0, // 8-byte frames: a header byte (predictor, scale), then 14 4-bit samples; offsets in nibbles
        Pcm16 = 10,
        Pcm8 = 25
    };

    // A volume and its change for each sample at 32 kHz. `applied` is where the last frame ended: a volume set without
    // a change is reached over a frame, or each step would click.
    struct Volume
    {
        uint16_t volume = 0;
        int16_t delta = 0;
        float applied = 0;
    };

    struct AdpcmState
    {
        uint16_t header = 0; // the frame's: predictor in the high nibble, scale in the low one
        int16_t history1 = 0, history2 = 0;
    };

    struct Voice
    {
        bool acquired = false;
        bool playing = false;
        bool stream = false; // ADPCM: goes on from its last samples at the loop instead of the loop's saved ones
        bool loops = false;
        uint16_t format = Pcm16;
        uint32_t data = 0; // the offsets count from here, in the format's samples; `end` is the last one played
        uint32_t loop = 0, end = 0, current = 0;
        int16_t coefficients[16]{};
        AdpcmState adpcm, adpcmLoop;

        static constexpr uint32_t OneInput = 3 * 0x10000; // Position's unit: 32 to 48 kHz stays exact
        static constexpr uint32_t Taps = 32;              // the converter's: half of them of delay
        bool converts = true;    // false: one input sample for each at 32 kHz, whatever the ratio
        uint32_t ratio = 0x10000; // input samples for each output one at 32 kHz, 16.16
        uint32_t position = 0;   // between the two middle inputs
        float inputs[Taps]{};    // the last ones, the newest at the end
        uint32_t tail = 0;       // inputs the converter still owes once the sound has ended

        Volume envelope;
        Volume tv[Channels];
        Volume drc[DrcChannels];
        float held = 0; // the last sample; fades once the voice stops, so that a cut does not click

        void SetRatio(uint32_t value) { ratio = std::min(value, 64u << 16); } // bounds a frame's work
        void SetPlaying(bool play);
        // Moves the play cursor; an ADPCM frame's header is read again at the new place.
        void Seek(const uint8_t* base, uint32_t offset);
        bool Audible() const { return playing || tail != 0 || held != 0; }
    };

    using Mix = float[Channels][FrameSamples]; // in 16-bit units

    // Adds the voice's next frame. A voice the game sends to the GamePad only is played like the TV's: the computer has
    // one output. `gain`: 0 while the game mutes the console's output.
    void AddVoice(const uint8_t* base, Voice& voice, float gain, Mix& mix);

    // 32 kHz to 48 kHz, one channel: a windowed sinc, its history kept from frame to frame (1 ms of delay).
    class Upsampler
    {
    public:
        static constexpr uint32_t Taps = 64;
        void Add(const float (&in)[GameSamples], float (&out)[FrameSamples]);

    private:
        float m_history[Taps - 1 + GameSamples]{};
    };
}
