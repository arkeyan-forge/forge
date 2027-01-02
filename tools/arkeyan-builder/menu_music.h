#pragma once

// The game's main menu theme from the player's disc, for the launcher's game page (docs/runtime/host/game_music.md):
// found through the game's manifest (games/*/<id>/art.json, "music"), decoded with the runtime's XMA frame decoder
// (apu/xma_decoder.h: FFmpeg's WMA Pro decoder, LGPL) or, for a phone game, FFmpeg's MPEG Layer II or III one, and written as a 16-bit PCM WAV with its loop. Nothing is
// shipped: the file exists only on the player's machine, made from their own disc, like the game's pictures.

#include "host/art/game_art.h"
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

class XmaFrameDecoder;

namespace music
{
    // One cue as stored. XMA2: 2048-byte packets, mono/stereo or interleaved stereo stems (up to ten channels).
    struct XmaStream
    {
        std::string container; // "wwise" (RIFF/RIFX WAVE, Wwise's .wem), "fsb5" (FMOD sample bank) or "mp3" (Unity)
        uint32_t sampleRate = 0, channels = 0;
        uint64_t samples = 0;            // samples per channel to play (the container's length)
        uint64_t loopStart = 0, loopEnd = 0; // the container's loop [start, end), end 0: none (the whole track loops)
        bool mpeg = false; // `packets` are MPEG Layer II frames, for DecodeMpeg...
        bool layer3 = false; // ...or Layer III ones (MP3)
        bool ima = false; // `packets` are IMA ADPCM blocks, for DecodeIma
        std::vector<int16_t> dsp; // 16 coefficients a channel: `packets` are Nintendo's DSP ADPCM frames, for DecodeDsp
        std::vector<uint8_t> packets;
    };

    // [Wwise] A .wem: a RIFF (little-endian) or RIFX (big-endian) WAVE whose "fmt " is XMA2 (0x166) and whose "data" are
    // the packets. The length is XMA2's PlayLength, the loop its LoopBegin and LoopLength.
    std::optional<XmaStream> ParseWwise(std::span<const uint8_t> file);
    // [FMOD] An FSB5 bank of one XMA (mode 10), MPEG (mode 11), IMA ADPCM (mode 7) or DSP ADPCM (mode 6) sample: length and loop from its header, channel
    // extension for stems.
    std::optional<XmaStream> ParseFsb5(std::span<const uint8_t> file);

    // [Unity] MP3 frames (a sound clip of type 13): their rate, channels and length from the frame headers; an ID3 tag
    // before them is skipped.
    std::optional<XmaStream> ParseMp3(std::span<const uint8_t> file);

    // [Wwise] A file package (AKPK, Lux's audio\streaming.pck): where the stream `id` is, from its header (the first
    // `HeaderSize` bytes and the stream table after them). Big-endian (Xbox 360) or little-endian.
    struct PackageEntry
    {
        uint64_t offset = 0, size = 0;
    };
    constexpr size_t PackageHeaderPeek = 16;
    // The header's total size (the bytes ReadPackageEntry needs), from its first PackageHeaderPeek bytes; 0 if not an AKPK.
    size_t PackageHeaderSize(std::span<const uint8_t> peek);
    std::optional<PackageEntry> ReadPackageEntry(std::span<const uint8_t> header, uint32_t id);

    // [Alchemy] Whether an archive entry's name is the manifest's `entry`: the fragment ends one of the name's parts
    // ("INTER_Results_Screen" is "...\INTER_Results_Screen", not "...\INTER_Results_Screen_Alt"; "mu_title_main_loop.wav"
    // is ".../mu_title_main_loop.wav/0x5d6ebbbd.wav.hz.wav.enc"), any case.
    bool EntryMatches(const std::string& name, const std::string& entry);

    // The archives inside an Android game's data file (an IGA archive itself), each by the end of its name; or, for a
    // Unity game, the files of its data file (a zip: unity_assets.h).
    art::Disc ReadAndroidData(const std::filesystem::path& file);

    // The theme of `game` (its manifest's "music") on `disc`; nullopt and `error` if the game names none or the disc
    // lacks it. `source` gets where it was found ("audio/streaming.pck:0x0C45FC64").
    std::optional<XmaStream> ReadMenuMusic(
        std::string_view game, const art::Disc& disc, std::string& error, std::string* source = nullptr);

    // Decodes the stream frame by frame (the hardware's way: 512 samples per frame and channel) into interleaved 16-bit
    // samples, `stream.samples` per channel. The decoder's first frame is its priming (the codec gives silence for it,
    // and the containers' lengths do not count it): dropped, so sample 0 is the first sample of the music.
    std::vector<int16_t> Decode(XmaFrameDecoder& decoder, const XmaStream& stream);

    // The same for MPEG frames. Empty without FFmpeg, or when the frames are damaged or too few.
    std::vector<int16_t> DecodeMpeg(const XmaStream& stream);

    // The same for IMA ADPCM: blocks of 64 samples, for each channel its first sample and its step's index, then the
    // other samples, four bytes a channel in turn. Empty when the blocks are too few or damaged.
    std::vector<int16_t> DecodeIma(const XmaStream& stream);

    // The same for DSP ADPCM (the Wii U's banks): frames of 8 bytes a channel, a header and 14 samples of 4 bits, the
    // channels' bytes in turn, two by two. Empty when the frames are too few.
    std::vector<int16_t> DecodeDsp(const XmaStream& stream);

    // A 16-bit PCM WAV (RIFF, little-endian) of `pcm`, interleaved, with a "smpl" chunk giving the loop [loopStart,
    // loopEnd) (the whole file when loopEnd is 0). Written as `<path>.part`, then renamed.
    bool WriteWav(const std::filesystem::path& path, std::span<const int16_t> pcm, uint32_t sampleRate,
        uint32_t channels, uint64_t loopStart, uint64_t loopEnd);
}
