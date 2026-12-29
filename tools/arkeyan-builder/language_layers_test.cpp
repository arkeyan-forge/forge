// The languages step on invented files (no game data): a game's archives, movie and font in one language, another
// edition's in two, and what the game reads once the layers are laid.
//   ./ArkeyanLanguageLayersTest <scratch dir>
#include "language_layers.h"
#include "disc/languages.h"
#include "disc/layer.h"
#include "host/art/alchemy_archive.h"
#include <algorithm>
#include <bit>
#include <cstdio>
#include <cstring>
#include <memory>
#include <new>

using namespace art::alchemy;
using Bytes = std::vector<uint8_t>;
namespace fs = std::filesystem;

namespace
{
    int g_checks = 0, g_failures = 0;
    void Check(bool ok, const char* what, int line)
    {
        g_checks++;
        if (!ok)
        {
            g_failures++;
            fprintf(stderr, "FAILED line %d: %s\n", line, what);
        }
    }
#define CHECK(condition) Check((condition), #condition, __LINE__)

    void Be(Bytes& bytes, size_t at, uint32_t value)
    {
        bytes.resize(std::max(bytes.size(), at + 4));
        for (size_t i = 0; i < 4; i++)
            bytes[at + i] = uint8_t(value >> (24 - 8 * i));
    }
    void Le(Bytes& bytes, size_t at, uint32_t value) { Be(bytes, at, __builtin_bswap32(value)); }
    void Add(Bytes& bytes, const Bytes& more) { bytes.insert(bytes.end(), more.begin(), more.end()); }
    void Pad(Bytes& bytes, size_t to) { bytes.resize((bytes.size() + to - 1) / to * to); }
    Bytes Raw(std::string_view text) { return { text.begin(), text.end() }; }

    // An IGZ file of the Wii U's (7) or of the Wii's (5) kind.
    struct Igz
    {
        static constexpr uint32_t Stride = 0x60;
        uint32_t version;
        std::vector<std::string> types;
        std::vector<Bytes> objects;
        Bytes strings;
        std::vector<Bytes> pools; // sections after the objects'
        std::vector<uint32_t> formats, handles;

        uint32_t Pool(uint32_t pool, uint32_t at) const { return pool << (version == 7 ? 27 : 24) | at; }
        // Room for 32 objects before the strings.
        uint32_t Text(const std::string& text)
        {
            const auto at = uint32_t(0x10 + 32 * Stride + strings.size());
            Add(strings, Raw(text));
            strings.push_back(0);
            return Pool(0, at);
        }
        Bytes& Object(const std::string& type)
        {
            auto it = std::find(types.begin(), types.end(), type);
            if (it == types.end())
                it = types.insert(types.end(), type);
            const auto index = uint32_t(it - types.begin());
            objects.emplace_back(Stride);
            Be(objects.back(), 0, index);
            return objects.back();
        }
        void Record(Bytes& fixups, uint32_t id, const char* tag, size_t count, Bytes data) const
        {
            Pad(data, 4);
            Bytes head(version == 7 ? 16 : 24);
            if (version == 7)
                std::reverse_copy(tag, tag + 4, head.begin());
            else
                Be(head, 0, id);
            const size_t at = version == 7 ? 4 : 12;
            Be(head, at, uint32_t(count)), Be(head, at + 4, uint32_t(head.size() + data.size()));
            Be(head, at + 8, uint32_t(head.size()));
            Add(fixups, head), Add(fixups, data);
        }
        Bytes File() const
        {
            Bytes fixups, names, list, ids, places;
            if (version != 7)
                Be(fixups, 0x0C, 0x10);
            for (const std::string& type : types)
                Add(names, Raw(type)), names.push_back(0);
            Record(fixups, 0, "TMET", types.size(), names);
            std::vector<uint8_t> nibbles;
            for (size_t i = 0; i < objects.size(); i++)
            {
                uint32_t value = ((i == 0 ? 0x10 : Stride) - 4) / 4;
                for (; value > 7; value >>= 3)
                    nibbles.push_back(uint8_t(8 | (value & 7)));
                nibbles.push_back(uint8_t(value));
            }
            nibbles.resize((nibbles.size() + 1) / 2 * 2);
            for (size_t i = 0; i < nibbles.size(); i += 2)
                list.push_back(uint8_t(nibbles[i] | nibbles[i + 1] << 4));
            Record(fixups, 5, "RVTB", objects.size(), list);
            for (const uint32_t format : formats)
                Be(ids, ids.size(), format), Be(ids, ids.size(), 0);
            Record(fixups, 2, "EXID", formats.size(), ids);
            for (size_t i = 0; i + 1 < handles.size(); i += 2)
                Be(places, places.size(), handles[i] | 0x50u << 24), Be(places, places.size(), handles[i + 1]);
            Record(fixups, 0xA, "TMHN", handles.size() / 2, places);

            Bytes first(0x10);
            for (const Bytes& object : objects)
                Add(first, object);
            first.resize(0x10 + 32 * Stride);
            Add(first, strings);
            Pad(first, 16);
            Bytes file(0x800);
            memcpy(file.data(), "IGZ\x01", 4);
            Be(file, 4, version);
            std::vector<Bytes> sections = { fixups, first };
            sections.insert(sections.end(), pools.begin(), pools.end());
            for (size_t i = 0; i < sections.size(); i++)
            {
                Pad(file, 16);
                const size_t entry = (version == 7 ? 0x18 : 0x10) + 16 * i;
                Be(file, entry, uint32_t(file.size())), Be(file, entry + 4, uint32_t(sections[i].size()));
                Add(file, sections[i]);
            }
            return file;
        }
    };

    using Files = std::vector<std::pair<std::string, Bytes>>;
    Bytes Iga(uint32_t version, const Files& files) // the Wii U's 8 or the Wii's 4, nothing compressed
    {
        const size_t count = files.size(), header = version == 8 ? 0x34 : 0x30, names = version == 8 ? 0x1C : 0x18;
        Bytes archive(header + 16 * count), table(4 * count);
        memcpy(archive.data(), "IGA\x1a", 4);
        Le(archive, 4, version), Le(archive, 0x0C, uint32_t(count)), Le(archive, 0x10, 0x800);
        for (size_t i = 0; i < count; i++)
        {
            Le(table, 4 * i, uint32_t(table.size()));
            Add(table, Raw(files[i].first)), table.push_back(0);
        }
        for (size_t i = 0; i < count; i++)
        {
            Pad(archive, 0x800);
            const size_t row = header + 4 * count + 12 * i;
            Le(archive, row, uint32_t(archive.size())), Le(archive, row + 4, uint32_t(files[i].second.size()));
            Le(archive, row + 8, 0xFFFFFFFF);
            Add(archive, files[i].second);
        }
        Le(archive, names, uint32_t(archive.size())), Le(archive, names + 4, uint32_t(table.size()));
        Add(archive, table);
        return archive;
    }

    // One second of nothing but its own mark, 14 samples in 8 bytes.
    Bytes Data(uint8_t mark, uint32_t samples) { return Bytes((samples + 13) / 14 * 8, mark); }
    Bytes Fsb4(uint8_t mark, uint32_t samples, uint16_t channels = 1)
    {
        const Bytes data = Data(mark, samples);
        Bytes bank(0xC0);
        memcpy(bank.data(), "FSB4", 4);
        Le(bank, 4, 1), Le(bank, 8, 0x90), Le(bank, 0x0C, uint32_t(data.size()));
        Le(bank, 0x50, samples), Le(bank, 0x54, uint32_t(data.size())), Le(bank, 0x60, 0x02001020),
            Le(bank, 0x64, 32000);
        bank[0x6E] = uint8_t(channels);
        std::fill_n(&bank[0x80], 46, uint8_t(mark + 1));
        Add(bank, data);
        return bank;
    }
    Bytes Fsb5(uint8_t mark, uint32_t samples)
    {
        Bytes data = Data(mark, samples);
        Pad(data, 32);
        Bytes bank(0xA0);
        memcpy(bank.data(), "FSB5", 4);
        Le(bank, 4, 1), Le(bank, 8, 1), Le(bank, 0x0C, 0x3A), Le(bank, 0x10, 0x2A),
            Le(bank, 0x14, uint32_t(data.size()));
        Le(bank, 0x18, 6);
        Le(bank, 0x3C, 1 | 6 << 1), Le(bank, 0x40, samples << 2), Le(bank, 0x44, 0x0E00005C);
        std::fill_n(&bank[0x48], 46, uint8_t(mark + 1));
        Add(bank, data);
        return bank;
    }
    // What a bank plays: its mark, its samples and its rate's number (7: 32000).
    struct Heard
    {
        uint8_t mark = 0;
        uint32_t samples = 0, rate = 0;
        bool operator==(const Heard&) const = default;
    };
    Heard Hear(const Bytes& bank)
    {
        const auto word = [&](size_t at) {
            return bank[at] | bank[at + 1] << 8 | bank[at + 2] << 16 | uint32_t(bank[at + 3]) << 24;
        };
        if (bank.size() < 0xA8 || memcmp(bank.data(), "FSB5", 4) != 0 || bank[0x48] != bank[0xA0] + 1 ||
            word(0x14) != bank.size() - 0xA0)
            return {};
        const uint32_t samples = word(0x40) >> 2;
        for (size_t i = 0; i < Data(0, samples).size(); i++)
            if (bank[0xA0 + i] != bank[0xA0])
                return {};
        return { bank[0xA0], samples, word(0x3C) >> 1 & 15 };
    }

    struct Line
    {
        std::string name;
        float seconds;
        Bytes bank; // empty: streamed
    };
    Bytes Pack(
        uint32_t version, uint32_t language, const std::vector<std::u16string>& texts, const std::vector<Line>& lines)
    {
        Igz igz{ version, {}, {}, {}, {}, {}, {} };
        Bytes sounds, words(4);
        for (const Line& line : lines)
        {
            const uint32_t name = igz.Text("levels/a/voices/" + line.name + ".wav");
            Bytes& object = igz.Object("tfbSoundDataInfo");
            Be(object, 0x08, name);
            Be(object, 0x20, std::bit_cast<uint32_t>(line.seconds));
            Be(object, 0x1C, line.bank.empty() ? 0x12345678 : 0);
            if (line.bank.empty())
                continue;
            sounds.resize(std::max<size_t>(sounds.size(), 16));
            Pad(sounds, 16);
            Be(object, 0x14, 0x90000000 | uint32_t(line.bank.size()));
            Be(object, 0x18, igz.Pool(1, uint32_t(sounds.size())));
            Add(sounds, line.bank);
        }
        const bool inside = !sounds.empty();
        if (inside)
            igz.pools.push_back(sounds);
        for (const std::u16string& text : texts)
        {
            for (const char16_t letter : text)
                words.push_back(uint8_t(letter >> 8)), words.push_back(uint8_t(letter));
            words.resize(words.size() + 2);
        }
        Bytes& info = igz.Object("LanguagePackInfo");
        Be(info, 0x14, language);
        Be(info, 0x18, 0x80000000 | uint32_t(words.size() - 4));
        Be(info, 0x1C, igz.Pool(inside ? 2 : 1, 4));
        igz.pools.push_back(words);
        return igz.File();
    }
    Igz Names(uint32_t version, const std::vector<std::string>& names)
    {
        Igz igz{ version, {}, {}, {}, {}, {}, {} };
        for (const std::string& name : names)
        {
            const uint32_t at = igz.Text(name);
            Be(igz.Object("StringInfo"), 0x08, at);
        }
        return igz;
    }

    // A font of 128 x 64 texels, its letters 16 x 16 each: the Wii U's DXT5, or the Wii's two CMPR pictures.
    struct Letter
    {
        char16_t character;
        float left, width = 16; // texels
    };
    Bytes Font(bool wii, const std::vector<Letter>& letters)
    {
        Igz igz{ wii ? 5u : 7u, {}, {}, {}, {}, { wii ? 0x79DD819Eu : 0x98CB2A65u }, {} };
        const auto picture = [&](const std::string& name, uint32_t number, uint32_t at, uint32_t size) {
            const uint32_t place = igz.Text("levels/fonts/" + name);
            Bytes& image = igz.Object("igImage2");
            Be(image, 0x08, place);
            Be(image, wii ? 0x0C : 0x30, 128 << 16 | 64);
            Be(image, wii ? 0x18 : 0x3C, 0x80000000);
            Be(image, wii ? 0x24 : 0x48, number);
            igz.handles.push_back(size), igz.handles.push_back(igz.Pool(1, at));
        };
        Bytes pixels;
        if (wii)
        {
            // Red letters in every texel; an alpha of 0 below row 8 of each cell.
            for (uint32_t part = 0; part < 2; part++)
                for (uint32_t block = 0; block < 128 * 64 / 16; block++)
                {
                    const uint32_t tileRow = block / 4 / 16, row = tileRow * 8 + (block % 4) / 2 * 4;
                    const uint32_t colour = part == 0 ? 0xF800 : row % 16 < 8 ? 0xFFFF : 0;
                    Be(pixels, pixels.size(), colour << 16), Be(pixels, pixels.size(), 0);
                }
            picture("a.png", 0, 0, 0x1000), picture("a.png_ALPHACHANNEL", 1, 0x1000, 0x1000);
        }
        else
        {
            // Opaque green everywhere: the same block everywhere, however the console stores them.
            for (uint32_t block = 0; block < 128 * 64 / 16; block++)
                Add(pixels, { 0xFF, 0xFF, 0, 0, 0, 0, 0, 0, 0xE0, 0x07, 0xE0, 0x07, 0, 0, 0, 0 });
            picture("a.png", 0, 0, uint32_t(pixels.size()));
        }
        igz.pools.push_back(pixels);
        for (const Letter& letter : letters)
        {
            Bytes& glyph = igz.Object("igCharMetrics");
            Be(glyph, 0x08, uint32_t(letter.character) << 16);
            const float values[] = { 17, 0, 20, 16, 16, letter.left / 128, 0, (letter.left + letter.width) / 128,
                16.0f / 64 };
            for (size_t i = 0; i < std::size(values); i++)
                Be(glyph, 0x0C + 4 * i, std::bit_cast<uint32_t>(values[i]));
        }
        Be(igz.Object("igCharMetricsList"), 0x08, uint32_t(letters.size()));
        return igz.File();
    }

    // A movie of a few frames: each track's packets hold its mark.
    Bytes Movie(uint32_t frames, const std::vector<std::pair<uint32_t, uint8_t>>& tracks, uint32_t rate)
    {
        const auto count = uint32_t(tracks.size());
        Bytes movie(0x2C + 12 * count + 4 * (frames + 1));
        memcpy(movie.data(), "BIKi", 4);
        Le(movie, 0x08, frames), Le(movie, 0x10, frames), Le(movie, 0x28, count);
        for (uint32_t t = 0; t < count; t++)
        {
            Le(movie, 0x2C + 4 * t, 4000 + t);
            Le(movie, 0x2C + 4 * (count + t), 0x70000000 | rate);
            Le(movie, 0x2C + 4 * (2 * count + t), tracks[t].first);
        }
        for (uint32_t f = 0; f <= frames; f++)
        {
            Le(movie, 0x2C + 12 * count + 4 * f, uint32_t(movie.size()) | (f == 0));
            for (uint32_t t = 0; t < count && f < frames; t++)
            {
                Le(movie, movie.size(), 8 + 4 * t);
                movie.insert(movie.end(), 8 + 4 * t, uint8_t(tracks[t].second + f));
            }
            if (f < frames)
                movie.insert(movie.end(), 20, uint8_t(0xE0 + f)); // the picture
        }
        Le(movie, 4, uint32_t(movie.size() - 8));
        return movie;
    }

    using Map = std::map<std::string, Bytes>;
    art::Disc DiscOf(const Map& files)
    {
        return { [&files](const std::string& path) {
                    const auto it = files.find(path);
                    return it == files.end() ? uint64_t(0) : it->second.size();
                },
            [&files](const std::string& path, uint64_t at, size_t size, uint8_t* out) {
                const auto it = files.find(path);
                if (it == files.end() || at + size > it->second.size())
                    return false;
                memcpy(out, it->second.data() + at, size);
                return true;
            },
            [&files] {
                std::vector<std::string> names;
                for (const auto& [name, bytes] : files)
                    names.push_back(name);
                return names;
            } };
    }

    // The game's files as it sees them with these layers.
    Map Laid(const Map& game, const fs::path& folder, const std::vector<std::string>& layers)
    {
        std::map<std::string, disc::LayeredFile> laid;
        for (const std::string& layer : layers)
        {
            std::string error;
            CHECK(disc::ReadLayer(
                folder / (layer + ".layer"), disc::LanguagesVersion,
                [&](const std::string& path) -> disc::LayeredFile* {
                    const auto it = game.find(path);
                    return it == game.end() ? nullptr
                                            : &laid.try_emplace(path, uint32_t(it->second.size())).first->second;
                },
                error));
        }
        Map files = game;
        for (auto& [path, file] : laid)
        {
            const Bytes& own = game.at(path);
            Bytes bytes(file.Size());
            CHECK(file.Read(bytes.data(), uint32_t(bytes.size()), 0, [&](uint8_t* into, uint32_t size, uint64_t at) {
                memcpy(into, own.data() + at, size);
                return int64_t(size);
            }) == int64_t(bytes.size()));
            files[path] = std::move(bytes);
        }
        return files;
    }

    Bytes Entry(const Map& files, const std::string& archive, const std::string& name)
    {
        const Bytes& bytes = files.at(archive);
        const auto iga = IgaArchive::Open(
            [&](uint64_t at, size_t size, uint8_t* out) {
                if (at + size > bytes.size())
                    return false;
                memcpy(out, bytes.data() + at, size);
                return true;
            },
            bytes.size());
        if (!iga)
            return {};
        const auto entry = iga->Find(name);
        return entry ? iga->Read(*entry) : Bytes();
    }

    struct Said
    {
        std::vector<std::u16string> texts;
        std::map<std::string, std::pair<float, Heard>> lines;
    };
    Said Read(const Bytes& pack)
    {
        Said said;
        const auto igz = IgzFile::Parse(pack);
        CHECK(igz.has_value());
        if (!igz)
            return said;
        for (const uint64_t object : igz->ObjectOffsets())
            if (igz->TypeName(object) == "LanguagePackInfo")
            {
                const uint64_t at = igz->Pointer(igz->Be32(object + 0x1C)).value_or(0);
                const uint32_t size = igz->Be32(object + 0x18) & 0x7FFFFFFF;
                CHECK(
                    at + size == pack.size() && igz->Sections().back().at + igz->Sections().back().size == pack.size());
                std::u16string text;
                for (uint64_t i = at; i < at + size; i += 2)
                    if (const auto letter = char16_t(pack[size_t(i)] << 8 | pack[size_t(i + 1)]); letter != 0)
                        text += letter;
                    else
                        said.texts.push_back(std::move(text)), text.clear();
            }
            else
            {
                Heard heard;
                if (igz->Be32(object + 0x1C) == 0)
                {
                    const uint64_t at = igz->Pointer(igz->Be32(object + 0x18)).value_or(0);
                    const uint32_t size = igz->Be32(object + 0x14) & 0x7FFFFFF;
                    CHECK(at % 16 == 0 && at + size <= pack.size());
                    heard = Hear({ pack.begin() + ptrdiff_t(at), pack.begin() + ptrdiff_t(at + size) });
                }
                said.lines[igz->String(igz->Pointer(igz->Be32(object + 0x08)).value_or(0))] = {
                    std::bit_cast<float>(igz->Be32(object + 0x20)), heard
                };
            }
        return said;
    }

    const char Recipe[] = R"({ "format": 1, "own": "JAPANESE", "discs": ["ABC"], "disc_name": "the other one",
        "font": { "archive": "permanent/Boot.bld", "from": "permanent/global.bld", "picture": "fonts/a.png", "up": 3,
                  "signs": "&*" },
        "title": { "archive": "level/none.bld", "picture": "x.png", "clear": [0, 4] },
        "same": { "ALIAS": "HELLO" },
        "messages": { "OURS": { "en": "Pad", "fr": "Manette é" }, "PLAIN": { "en": "OK" } } })";

    Map Game()
    {
        const std::vector<std::u16string> texts = { u"o1", u"o2 &", u"o3", u"o4", u"o5", u"o6" };
        Map game;
        game["level/a.bld"] =
            Iga(8, { { "level.bld", Names(7, { "HELLO", "^SKIP", "FAR", "OURS", "ALIAS", "NOWHERE", "PLAIN" }).File() },
                       { "JAPANESE.pak", Pack(7, 15, texts,
                                             { { "in1", 1, Fsb5(0x10, 28) }, { "japanese/in2", 1, Fsb5(0x12, 1400) },
                                                 { "japanese/far", 1, {} }, { "japanese/only", 1, {} } }) } });
        const std::string voices = "c:/x/build/cafe/Levels/a/voices/japanese/";
        game["level/a.arc"] = Iga(8, { { voices + "far.wav/0x1.wav.hz.wav.enc", Fsb5(0x14, 700) },
                                         { voices + "only.wav/0x2.wav.hz.wav.enc", Fsb5(0x16, 700) },
                                         { "c:/x/build/cafe/levels/a/sfx/hit.wav/0x3.wav", Fsb5(0x18, 700) } });
        // A character's own lines and a narrator's: no "voices" folder, or not right after it.
        game["character/bob.arc"] =
            Iga(8, { { "c:/x/build/cafe/levels/bob/sounds/japanese/hey.wav/0x4.wav.hz.wav.enc", Fsb5(0x1A, 700) },
                       { "c:/x/build/cafe/levels/voices/guide/japanese/hum.wav/0x5.wav.hz.wav.enc", Fsb5(0x1C, 700) },
                       { "c:/x/build/cafe/levels/bob/sounds/laugh.wav/0x6.wav.hz.wav.enc", Fsb5(0x1E, 700) } });
        game["permanent/boot.bld"] =
            Iga(8, { { "level.bld", Font(false, { { '&', 0 }, { 'A', 16 }, { u'カ', 32 } }) } });
        game["movies/m.mov"] = Movie(3, { { 0, 0x40 } }, 48000);
        return game;
    }

    Map Other()
    {
        Map wii;
        wii["sys/main.dol"] = Bytes(16);
        const auto level = [](const std::u16string& hello, const std::u16string& bye, uint32_t language, uint8_t mark) {
            // in1 is longer than the game's, in2 is streamed here.
            return Pack(
                5, language, { bye, hello }, { { "in1", 2, Fsb4(mark, 2800) }, { "in2", 3, {} }, { "far", 4, {} } });
        };
        wii["files/level/A.bld"] = Iga(4, { { "ENGLISH.pak", level(u"Hello", u"Bye", 6, 0x20) },
                                              { "level.bld", Names(5, { "BYE", "HELLO", "^SKIP" }).File() },
                                              { "FRENCH.pak", level(u"Bonjour à tous", u"Salut", 8, 0x30) } });
        wii["files/permanent/global.bld"] = Iga(4, { { "level.bld", Font(true, { { 'A', 0 }, { u'é', 16 } }) } });
        wii["files/level/b.bld"] = Iga(4, { { "level.bld", Names(5, { "FAR", "HELLO" }).File() },
                                              { "FRENCH.pak", Pack(5, 8, { u"Loin *", u"Autre" }, {}) },
                                              { "ENGLISH.pak", Pack(5, 6, { u"Far" }, {}) } }); // one text missing
        const std::string bob = "c:/x/build/wii/levels/bob/sounds/", guide = "c:/x/build/wii/levels/voices/guide/";
        wii["files/character/bob.arc"] = Iga(4, { { bob + "hey.wav/0x4.wav.hz.wav.enc", Fsb4(0x2A, 1400) },
                                                    { bob + "french/hey.wav/0x4.wav.hz.wav.enc", Fsb4(0x3A, 1400) },
                                                    { guide + "hum.wav/0x5.wav.hz.wav.enc", Fsb4(0x2C, 1400) },
                                                    { guide + "french/hum.wav/0x5.wav.hz.wav.enc", Fsb4(0x3C, 1400) },
                                                    { bob + "laugh.wav/0x6.wav.hz.wav.enc", Fsb4(0x2E, 1400) } });
        const std::string voices = "c:/x/build/wii/levels/a/voices/";
        wii["files/level/a.arc"] =
            Iga(4, { { voices + "french/in2.wav/0x1.wav.hz.wav.enc", Fsb4(0x32, 140) },
                       { voices + "in2.wav/0x1.wav.hz.wav.enc", Fsb4(0x22, 140) },
                       { voices + "french/far.wav/0x1.wav.hz.wav.enc", Fsb4(0x34, 7000) },
                       { voices + "far.wav/0x1.wav.hz.wav.enc", Fsb4(0x24, 7000) },
                       { "c:/x/build/wii/movies/m.mov/0x9.mov", Movie(2, { { 6, 0x50 }, { 8, 0x60 } }, 32000) } });
        return wii;
    }

    void TestLanguages(const fs::path& scratch)
    {
        const Map game = Game(), wii = Other();
        language_layers::Recipe recipe;
        std::string error;
        CHECK(language_layers::ReadRecipe(Recipe, recipe, error));
        CHECK(language_layers::IsDisc(recipe, "ABCP52") && !language_layers::IsDisc(recipe, "ABDP52"));
        language_layers::Made made;
        uint64_t last = 0, whole = 0;
        CHECK(language_layers::Make(
            DiscOf(game), DiscOf(wii), recipe, scratch, 4,
            [&](uint64_t done, uint64_t total) {
                CHECK(done >= last && done <= total);
                last = done, whole = total;
            },
            made, error));
        CHECK(last == whole && whole != 0);
        CHECK((made.languages == std::vector<std::string>{ "en", "fr" }) && made.voices == 3 && made.movies == 1);
        for (const std::string& note : made.notes)
            fprintf(stderr, "note: %s\n", note.c_str());
        CHECK(made.notes.empty());
        const disc::AddedLanguages added = disc::FindLanguages(scratch);
        CHECK((added.text == std::vector<std::string>{ "en", "fr" }) && added.voice == added.text);

        const std::string in1 = "levels/a/voices/in1.wav", in2 = "levels/a/voices/japanese/in2.wav",
                          far = "levels/a/voices/japanese/far.wav", only = "levels/a/voices/japanese/only.wav";
        const std::vector<std::u16string> own = { u"o1", u"o2 &", u"o3", u"o4", u"o5", u"o6" };
        const std::vector<std::u16string> french = { u"Bonjour à tous", u"Loin &", u"Manette é", u"Bonjour à tous",
            u"o5", u"OK" };
        const auto pack = [&](const Map& files) { return Read(Entry(files, "level/a.bld", "JAPANESE.pak")); };

        const Map base = Laid(game, scratch, { "base" });
        Said said = pack(base);
        CHECK(said.texts == own && said.lines == pack(game).lines); // nothing is heard or read of the base alone
        CHECK(Entry(base, "level/a.bld", "level.bld") == Entry(game, "level/a.bld", "level.bld"));

        const Map texts = Laid(game, scratch, { "base", "text-fr" });
        said = pack(texts);
        CHECK(said.texts == french && said.lines == pack(game).lines &&
              texts.at("level/a.arc") == game.at("level/a.arc"));

        const Map voices = Laid(game, scratch, { "base", "voice-fr" });
        said = pack(voices);
        CHECK(said.texts == own);
        CHECK(said.lines[in1] == std::pair(2.0f, Heard{ 0x30, 2800, 7 }));
        CHECK(said.lines[in2] == std::pair(3.0f, Heard{ 0x32, 140, 7 }));
        CHECK(said.lines[far].first == 4.0f && said.lines[only].first == 1.0f);
        CHECK((Hear(Entry(voices, "level/a.arc", "far.wav")) == Heard{ 0x34, 7000, 7 }));
        CHECK((Hear(Entry(voices, "level/a.arc", "only.wav")) == Heard{ 0x16, 700, 6 }));
        CHECK((Hear(Entry(voices, "level/a.arc", "hit.wav")) == Heard{ 0x18, 700, 6 }));
        CHECK((Hear(Entry(voices, "character/bob.arc", "hey.wav")) == Heard{ 0x3A, 1400, 7 }));
        CHECK((Hear(Entry(voices, "character/bob.arc", "hum.wav")) == Heard{ 0x3C, 1400, 7 }));
        CHECK((Hear(Entry(voices, "character/bob.arc", "laugh.wav")) == Heard{ 0x1E, 700, 6 }));

        // Two languages at once. b.bld's English pack lacks a text: none of its others can be told by its place.
        const Map both = Laid(game, scratch, { "base", "text-en", "voice-fr" });
        said = pack(both);
        CHECK((said.texts == std::vector<std::u16string>{ u"Hello", u"o2 &", u"Pad", u"Hello", u"o5", u"OK" }));
        CHECK(said.lines[in1].second.mark == 0x30);

        // The movie: its picture as it was, French's packets, then silence where the other edition has no frame left.
        Bytes expected = Movie(3, { { 0, 0x40 } }, 48000), movie = voices.at("movies/m.mov");
        const auto word = [&](size_t at) {
            return movie[at] | movie[at + 1] << 8 | movie[at + 2] << 16 | uint32_t(movie[at + 3]) << 24;
        };
        CHECK(word(0x2C) == 4001 && word(0x30) == (0x70000000 | 32000) && word(0x34) == 0 && word(0x28) == 1);
        const uint32_t start[] = { word(0x38), word(0x3C), word(0x40), word(0x44) };
        CHECK(
            start[0] == (0x48 | 1) && start[1] == 0x48 + 36 && start[2] == start[1] + 36 && start[3] == start[2] + 24);
        CHECK(word(4) == start[3] - 8 && word(0x0C) == 36 && movie.size() >= start[3]);
        for (uint32_t f = 0; f < 3; f++)
        {
            const uint32_t at = start[f] & ~1u, size = f < 2 ? 12 : 0;
            CHECK(word(at) == size && (size == 0 || movie[at + 4] == 0x60 + f));
            CHECK(std::equal(&movie[at + 4 + size], &movie[at + 4 + size] + 20, Bytes(20, uint8_t(0xE0 + f)).begin()));
        }

        // The font: the other's letters (red, cut to their inked half), the game's own sign (green), nothing else.
        const auto font = IgzFile::Parse(Entry(texts, "permanent/boot.bld", "level.bld"));
        CHECK(font.has_value());
        art::Image image;
        CHECK(font && font->Pictures().size() == 1 && DecodePicture(*font, font->Pictures()[0], image));
        if (!font || image.rgba.empty())
            return;
        art::FlipVertically(image); // as it is stored
        std::u16string characters;
        for (const uint64_t object : font->ObjectOffsets())
        {
            if (font->TypeName(object) == "igCharMetricsList")
                CHECK(font->Be32(object + 8) == 3);
            if (font->TypeName(object) != "igCharMetrics")
                continue;
            const auto value = [&](uint32_t i) { return std::bit_cast<float>(font->Be32(object + 0x0C + 4 * i)); };
            characters += char16_t(font->Be32(object + 8) >> 16);
            const bool sign = characters.back() == '&';
            CHECK(value(0) == 17 && value(2) == (sign ? 20 : 17) && value(3) == 16 && value(4) == (sign ? 16 : 8));
            const auto x = uint32_t((value(5) + value(7)) / 2 * 128), y = uint32_t((value(6) + value(8)) / 2 * 64);
            CHECK(image.rgba[y * 128 + x] == (sign ? 0xFF00FF00 : 0xFF0000FF));
            // The host finds the buttons to draw by the sign's place and rows: neither moves.
            CHECK(sign ? value(5) == 0 && value(6) == 0 : value(6) * 64 >= 16);
        }
        CHECK(characters == u"&Aé");
        CHECK(image.rgba.back() == 0);
        CHECK(Entry(base, "permanent/boot.bld", "level.bld") == Entry(game, "permanent/boot.bld", "level.bld"));
    }

    void TestRefused(const fs::path& scratch)
    {
        language_layers::Recipe recipe;
        std::string error;
        CHECK(!language_layers::ReadRecipe("{", recipe, error) && !error.empty());
        CHECK(!language_layers::ReadRecipe("{}", recipe, error));
        CHECK(!language_layers::ReadRecipe(
            R"({"format":1,"own":"X","discs":["A"],"messages":{"M":{"fr":"x"}}})", recipe, error));
        CHECK(language_layers::ReadRecipe(Recipe, recipe, error));
        const Map game = Game();
        language_layers::Made made;
        const auto none = [](uint64_t, uint64_t) {};
        CHECK(!language_layers::Make(
            DiscOf(game), DiscOf(Map{ { "sys/main.dol", Bytes(16) } }), recipe, scratch, 2, none, made, error));

        // A disc cut short, or with bytes of nothing: an answer, whichever, and never a crash.
        for (size_t step = 0; step < 24; step++)
        {
            Map damaged = Other();
            for (auto& [path, bytes] : damaged)
                if (step % 2 == 0)
                    bytes.resize(bytes.size() * step / 24);
                else
                    for (size_t i = step * 7; i < bytes.size(); i += 97 + 64 * step)
                        bytes[i] = uint8_t(0xFF - step);
            language_layers::Made some;
            if (language_layers::Make(DiscOf(game), DiscOf(damaged), recipe, scratch, 2, none, some, error))
                Laid(game, scratch, { "base", "text-" + some.languages[0], "voice-" + some.languages[0] });
        }
        // Nor for the game's own pack with a wrong section in its header.
        const std::string magic("IGZ\x01", 4);
        const std::string level(game.at("level/a.bld").begin(), game.at("level/a.bld").end());
        for (size_t at = level.find(magic); at != std::string::npos; at = level.find(magic, at + 1))
            for (size_t field = 0x10; field < 0x70; field += 4)
            {
                Map damaged = game;
                Be(damaged["level/a.bld"], at + field, 0x01000000);
                language_layers::Made some;
                language_layers::Make(DiscOf(damaged), DiscOf(Other()), recipe, scratch, 2, none, some, error);
            }

        // A letter as wide as the picture has no place in it.
        Map wide = Other();
        wide["files/permanent/global.bld"] = Iga(4, { { "level.bld", Font(true, { { 'A', 0 }, { u'é', 0, 128 } }) } });
        CHECK(language_layers::Make(DiscOf(game), DiscOf(wide), recipe, scratch, 2, none, made, error));
        CHECK(std::ranges::any_of(
            made.notes, [](const std::string& note) { return note.find("no room") != std::string::npos; }));

        // What goes wrong on a thread is the caller's to know.
        art::Disc broken = DiscOf(game);
        broken.read = [](const std::string&, uint64_t, size_t, uint8_t*) -> bool { throw std::bad_alloc(); };
        bool told = false;
        try
        {
            language_layers::Make(broken, DiscOf(Other()), recipe, scratch, 2, none, made, error);
        }
        catch (const std::bad_alloc&)
        {
            told = true;
        }
        CHECK(told);

        const Bytes like = Fsb5(0x10, 28);
        CHECK(!language_layers::Fsb5From4(Fsb4(1, 100), like).empty());
        CHECK(language_layers::Fsb5From4(Fsb4(1, 100, 2), like).empty()); // two channels
        CHECK(language_layers::Fsb5From4(like, like).empty() && language_layers::Fsb5From4({}, like).empty());
        CHECK(language_layers::Fsb5From4(Fsb4(1, 100), Fsb4(1, 100)).empty());
        Bytes cut = Fsb4(1, 1000);
        cut.resize(cut.size() - 8);
        CHECK(language_layers::Fsb5From4(cut, like).empty());
    }

    void TestLayer(const fs::path& scratch)
    {
        const fs::path path = scratch / "test.layer";
        disc::LayerWriter writer;
        CHECK(writer.Open(path, 3));
        writer.File("a", 10, 14);
        writer.Put(2, "XY", 2);
        writer.Move(11, 0, 3); // byte 10 is covered by nothing
        CHECK(disc::LayerVersion(path) == 0); // not whole yet
        CHECK(writer.Finish() && disc::LayerVersion(path) == 3);
        disc::LayeredFile file(10), another(11);
        std::string error;
        const auto find = [&](const std::string& name) { return name == "a" ? &file : nullptr; };
        CHECK(!disc::ReadLayer(path, 4, find, error)); // another version
        CHECK(!disc::ReadLayer(path, 3, [&](const std::string&) { return &another; }, error)); // another game file
        CHECK(file.Size() == 10 && disc::ReadLayer(path, 3, find, error) && file.Size() == 14);
        const auto own = [](uint8_t* into, uint32_t size, uint64_t at) {
            for (uint32_t i = 0; i < size; i++)
                into[i] = uint8_t('0' + at + i);
            return int64_t(size);
        };
        const std::string all("01XY456789\0"
                              "012",
            14);
        for (uint32_t at = 0; at < 14; at++) // from anywhere, and never past its end
        {
            uint8_t bytes[20];
            const int64_t got = file.Read(bytes, sizeof(bytes), at, own);
            CHECK(got == 14 - at && std::string(bytes, bytes + got) == all.substr(at));
        }
        uint8_t end;
        CHECK(file.Read(&end, 1, 14, own) == 0);
        const fs::path cut = scratch / "cut.layer"; // a copy: the first is open
        fs::copy_file(path, cut);
        fs::resize_file(cut, fs::file_size(cut) - 1);
        CHECK(!disc::ReadLayer(cut, 3, find, error));
    }
}

int main(int argc, char** argv)
{
    const fs::path scratch = argc > 1 ? argv[1] : "language-layers-test";
    fs::remove_all(scratch);
    for (const char* folder : { "languages", "refused" })
        fs::create_directories(scratch / folder);
    TestLayer(scratch);
    TestLanguages(scratch / "languages");
    TestRefused(scratch / "refused");
    printf("language layers test: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures != 0;
}
