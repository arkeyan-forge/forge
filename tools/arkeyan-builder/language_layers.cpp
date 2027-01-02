#include "language_layers.h"
#include "disc/languages.h"
#include "disc/layer.h"
#include "hd_upscale.h"
#include "host/art/alchemy_archive.h"
#include "host/art/cafe_texture.h"
#include "host/art/disc_languages.h"
#include "host/collection/json.h"
#include "wii/gx_texture.h"
#include "wiiu/surface/surface.h"
#include <algorithm>
#include <atomic>
#include <bit>
#include <cctype>
#include <cstring>
#include <exception>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <thread>

namespace language_layers
{
    namespace
    {
        using art::alchemy::IgaArchive;
        using art::alchemy::IgzFile;
        using Bytes = std::vector<uint8_t>;

        constexpr uint32_t Stored = 0xFFFFFFFF; // an archive entry that is not compressed
        constexpr uint32_t EntryAlign = 0x800; // where an archive's entries start

        uint32_t Le32(const uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16 | uint32_t(p[3]) << 24; }
        void PutBe16(uint8_t* p, uint32_t value) { p[0] = uint8_t(value >> 8), p[1] = uint8_t(value); }
        void PutBe32(uint8_t* p, uint32_t value) { PutBe16(p, value >> 16), PutBe16(p + 2, value); }
        void PutLe32(uint8_t* p, uint32_t value)
        {
            for (int i = 0; i < 4; i++)
                p[i] = uint8_t(value >> 8 * i);
        }
        uint32_t AlignUp(uint32_t value, uint32_t to) { return (value + to - 1) / to * to; }

        std::string Normal(std::string text)
        {
            for (char& c : text)
                c = c == '\\' ? '/' : char(std::tolower(static_cast<unsigned char>(c)));
            return text;
        }

        std::u16string Utf16(const std::string& text)
        {
            std::u16string out;
            for (size_t i = 0; i < text.size();)
            {
                const auto byte = uint8_t(text[i++]);
                uint32_t code = byte;
                int more = byte >= 0xF0 ? 3 : byte >= 0xE0 ? 2 : byte >= 0xC0 ? 1 : 0;
                if (more != 0)
                    code = byte & (0x3F >> more);
                for (; more > 0 && i < text.size(); more--)
                    code = code << 6 | (uint8_t(text[i++]) & 0x3F);
                out += char16_t(code); // nothing above U+FFFF is written in a recipe
            }
            return out;
        }

        // Every index once, on `jobs` threads. The first exception ends the work and is thrown here.
        void Parallel(size_t count, unsigned jobs, const std::function<void(size_t)>& work)
        {
            std::atomic<size_t> next{ 0 };
            std::mutex mutex;
            std::exception_ptr failed;
            std::vector<std::thread> threads;
            for (unsigned j = 0; j < std::max(1u, jobs); j++)
                threads.emplace_back([&] {
                    try
                    {
                        for (size_t i; (i = next++) < count;)
                            work(i);
                    }
                    catch (...)
                    {
                        next = count;
                        std::lock_guard lock(mutex);
                        if (!failed)
                            failed = std::current_exception();
                    }
                });
            for (std::thread& thread : threads)
                thread.join();
            if (failed)
                std::rethrow_exception(failed);
        }

        // --- An edition's archives ------------------------------------------------------------------------------------

        struct Archive
        {
            std::string path; // as the game names it: "level/a.bld"
            uint32_t size = 0;
            IgaArchive iga;

            std::optional<size_t> Entry(std::string_view name) const // a whole name, any case
            {
                for (size_t i = 0; i < iga.Count(); i++)
                    if (Normal(iga.Name(i)) == name)
                        return i;
                return std::nullopt;
            }
        };

        std::vector<Archive> Archives(const art::Disc& disc, unsigned jobs)
        {
            std::vector<Archive> found;
            std::vector<std::string> files; // as the disc writes them
            for (const std::string& file : disc.files())
            {
                std::string path = Normal(file);
                if (path.starts_with("files/")) // a Wii disc's, beside its sys/
                    path.erase(0, 6);
                if (!path.ends_with(".bld") && !path.ends_with(".arc"))
                    continue;
                found.push_back({ std::move(path), uint32_t(disc.size(file)), {} });
                files.push_back(file);
            }
            Parallel(found.size(), jobs, [&](size_t i) {
                if (auto iga = IgaArchive::Open([&disc, file = files[i]](uint64_t at, size_t size,
                                                    uint8_t* out) { return disc.read(file, at, size, out); },
                        found[i].size))
                    found[i].iga = std::move(*iga);
            });
            std::erase_if(found, [](const Archive& archive) { return archive.iga.Version() == 0; }); // not opened
            return found;
        }

        std::optional<IgzFile> ReadIgz(const Archive& archive, std::string_view name)
        {
            const auto entry = archive.Entry(name);
            return entry ? IgzFile::Parse(archive.iga.Read(*entry)) : std::nullopt;
        }

        // The path of a sound without its language, and that language, the folder it is in (empty: English, or none):
        // "levels/a/voices/french/b.wav/0x1.wav.hz" is "levels/a/voices/b" in "french". A character's own lines are in
        // "sounds/french/". Empty: not a sound.
        std::string VoiceName(std::string entry, std::string& language)
        {
            entry = Normal(std::move(entry));
            if (const size_t build = entry.find("/build/"); build != std::string::npos)
                if (const size_t start = entry.find('/', build + 7); start != std::string::npos)
                    entry.erase(0, start + 1);
            const size_t end = entry.find(".wav");
            if (end == std::string::npos)
                return {};
            entry.resize(end);
            language.clear();
            const size_t name = entry.rfind('/');
            if (name == std::string::npos || name == 0)
                return entry;
            const size_t before = entry.rfind('/', name - 1), folder = before == std::string::npos ? 0 : before + 1;
            if (std::string within = entry.substr(folder, name - folder); art::LanguageCode(within) != nullptr)
            {
                language = std::move(within);
                entry.erase(folder, name + 1 - folder);
            }
            return entry;
        }

        // --- A language's pack ----------------------------------------------------------------------------------------

        // tfbSoundDataInfo and LanguagePackInfo, the same in both editions' files (IGZ 5 and 7).
        constexpr uint32_t SoundName = 0x08, SoundSize = 0x14, SoundData = 0x18, SoundKey = 0x1C, SoundSeconds = 0x20;
        constexpr uint32_t PackLanguage = 0x14, PackTextSize = 0x18, PackText = 0x1C;
        constexpr uint32_t SizeMask = 0x07FFFFFF; // of a memory's size: its kind is above

        struct Sound
        {
            std::string name;
            uint64_t object = 0;
            uint32_t seconds = 0; // a float's bits
            Bytes bank; // when the pack holds it: else it is streamed
        };

        struct Pack
        {
            IgzFile file;
            uint64_t info = 0; // 0: a pack of voices alone
            uint32_t language = 0; // the engine's number, a movie's track too
            uint64_t textAt = 0;
            std::vector<std::u16string> texts;
            std::vector<Sound> sounds;
        };

        std::optional<Pack> ReadPack(const Archive& archive, size_t entry)
        {
            auto file = IgzFile::Parse(archive.iga.Read(entry));
            if (!file)
                return std::nullopt;
            Pack pack{ std::move(*file), 0, 0, 0, {}, {} };
            const Bytes& bytes = pack.file.Bytes();
            for (const uint64_t object : pack.file.ObjectOffsets())
            {
                const std::string type = pack.file.TypeName(object);
                if (type == "LanguagePackInfo")
                {
                    const uint32_t size = pack.file.Be32(object + PackTextSize) & SizeMask;
                    const auto at = pack.file.Pointer(pack.file.Be32(object + PackText));
                    if (!at || *at > bytes.size() || size > bytes.size() - *at)
                        return std::nullopt;
                    pack.info = object;
                    pack.language = pack.file.Be32(object + PackLanguage);
                    pack.textAt = *at;
                    std::u16string text;
                    for (uint32_t i = 0; i + 2 <= size; i += 2)
                    {
                        const auto letter = char16_t(bytes[size_t(*at + i)] << 8 | bytes[size_t(*at + i + 1)]);
                        if (letter == 0)
                            pack.texts.push_back(std::move(text)), text.clear();
                        else
                            text += letter;
                    }
                }
                else if (type == "tfbSoundDataInfo")
                {
                    Sound sound;
                    const auto at = pack.file.Pointer(pack.file.Be32(object + SoundName));
                    const std::string name = at ? pack.file.String(*at) : "";
                    std::string none;
                    sound.name = VoiceName(name, none);
                    if (sound.name.empty())
                        sound.name = Normal(name);
                    sound.object = object;
                    sound.seconds = pack.file.Be32(object + SoundSeconds);
                    if (pack.file.Be32(object + SoundKey) == 0)
                    {
                        const uint32_t size = pack.file.Be32(object + SoundSize) & SizeMask;
                        const auto data = pack.file.Pointer(pack.file.Be32(object + SoundData));
                        if (!data || *data > bytes.size() || size > bytes.size() - *data)
                            return std::nullopt;
                        sound.bank.assign(bytes.begin() + ptrdiff_t(*data), bytes.begin() + ptrdiff_t(*data + size));
                    }
                    pack.sounds.push_back(std::move(sound));
                }
            }
            return pack;
        }

        // The names of an archive's texts, in the order of every language's pack. One that starts with '^' has no text.
        std::vector<std::string> TextNames(const Archive& archive)
        {
            std::vector<std::string> names;
            if (const auto level = ReadIgz(archive, "level.bld"))
                for (const uint64_t object : level->ObjectOffsets())
                    if (level->TypeName(object) == "StringInfo")
                    {
                        const auto at = level->Pointer(level->Be32(object + 8));
                        std::string name = at ? level->String(*at) : "";
                        if (!name.starts_with('^'))
                            names.push_back(std::move(name));
                    }
            return names;
        }

        // --- The other edition ----------------------------------------------------------------------------------------

        struct Place // of a file inside an archive
        {
            const Archive* archive = nullptr;
            size_t entry = 0;
            Bytes Read() const { return archive->iga.Read(entry); }
        };

        struct Language
        {
            std::string name, code; // "french", "fr"
            uint32_t number = 0;
        };

        using Texts = std::map<std::string, std::u16string>;

        struct Other
        {
            struct Level
            {
                std::vector<Texts> texts; // by language
                std::vector<std::map<std::string, Sound>> sounds;
            };
            std::vector<Archive> archives;
            std::vector<Language> languages;
            std::map<std::string, Level> levels; // by archive
            std::vector<Texts> anywhere; // by language: a name's text in the first archive that has it
            std::map<std::string, std::map<std::string, Place>> voices; // name, then language ("" English)
            std::map<std::string, Place> movies; // "sl_sc02"
        };

        bool ReadOther(
            const art::Disc& disc, unsigned jobs, const std::function<void()>& step, Other& other, std::string& error)
        {
            other.archives = Archives(disc, jobs);
            std::set<std::string> packs;
            std::vector<const Archive*> levels;
            for (const Archive& archive : other.archives)
            {
                bool level = false;
                for (size_t i = 0; i < archive.iga.Count(); i++)
                {
                    const std::string name = Normal(archive.iga.Name(i));
                    std::string language;
                    if (name.ends_with(".pak") && art::LanguageCode(name.substr(0, name.size() - 4)) != nullptr)
                    {
                        packs.insert(name.substr(0, name.size() - 4));
                        level = true;
                    }
                    else if (std::string voice = VoiceName(name, language); !voice.empty())
                        other.voices[voice].try_emplace(language, Place{ &archive, i });
                    else if (const size_t movie = name.find(".mov/"); movie != std::string::npos)
                    {
                        const size_t start = name.rfind('/', movie);
                        other.movies.try_emplace(
                            name.substr(start == std::string::npos ? 0 : start + 1, movie - start - 1),
                            Place{ &archive, i });
                    }
                }
                if (level)
                    levels.push_back(&archive);
            }
            for (const std::string& name : packs)
                other.languages.push_back({ name, art::LanguageCode(name), 0 });
            if (other.languages.empty())
            {
                error = "this disc has no language of the game";
                return false;
            }

            std::mutex mutex;
            other.anywhere.resize(other.languages.size());
            Parallel(levels.size(), jobs, [&](size_t i) {
                Other::Level level;
                const std::vector<std::string> names = TextNames(*levels[i]);
                std::vector<uint32_t> numbers(other.languages.size());
                for (size_t l = 0; l < other.languages.size(); l++)
                {
                    level.texts.emplace_back(), level.sounds.emplace_back();
                    const auto entry = levels[i]->Entry(other.languages[l].name + ".pak");
                    auto pack = entry ? ReadPack(*levels[i], *entry) : std::nullopt;
                    if (!pack)
                        continue;
                    numbers[l] = pack->language;
                    // Another count is another order: no text of it would be under its own name.
                    if (pack->texts.size() == names.size())
                        for (size_t t = 0; t < names.size(); t++)
                            level.texts[l].try_emplace(names[t], pack->texts[t]);
                    for (Sound& sound : pack->sounds)
                        level.sounds[l].try_emplace(sound.name, std::move(sound));
                }
                std::lock_guard lock(mutex);
                for (size_t l = 0; l < other.languages.size(); l++)
                {
                    other.languages[l].number = std::max(other.languages[l].number, numbers[l]);
                    other.anywhere[l].insert(level.texts[l].begin(), level.texts[l].end());
                }
                other.levels[levels[i]->path] = std::move(level);
                step();
            });
            return true;
        }

        // --- The layers -----------------------------------------------------------------------------------------------

        // One writer for several threads: a file's parts are put together, then handed over at once.
        class Layer
        {
        public:
            struct File
            {
                std::string path;
                uint32_t ownSize = 0;
                struct Part
                {
                    uint32_t at = 0;
                    Bytes bytes; // empty: `size` bytes of the game's own file, from `from`
                    uint32_t from = 0, size = 0;
                };
                std::vector<Part> parts;

                void Put(uint64_t at, Bytes bytes) { parts.push_back({ uint32_t(at), std::move(bytes) }); }
                void PutBe(uint64_t at, uint32_t value)
                {
                    Bytes bytes(4);
                    PutBe32(bytes.data(), value);
                    Put(at, std::move(bytes));
                }
                // An archive's row for an entry that is now stored at `at`.
                void PutEntry(const Archive& archive, size_t entry, uint32_t at, uint32_t size)
                {
                    Bytes row(12);
                    PutLe32(&row[0], at), PutLe32(&row[4], size), PutLe32(&row[8], Stored);
                    Put(archive.iga.EntryAt(entry), std::move(row));
                }
            };

            bool Open(const std::filesystem::path& path) { return m_writer.Open(path, disc::LanguagesVersion); }
            void Add(const File& file)
            {
                if (file.parts.empty())
                    return;
                std::lock_guard lock(m_mutex);
                uint64_t size = file.ownSize;
                for (const File::Part& part : file.parts)
                    size = std::max<uint64_t>(size, uint64_t(part.at) + part.bytes.size() + part.size);
                m_writer.File(file.path, file.ownSize, uint32_t(size));
                for (const File::Part& part : file.parts)
                    if (part.bytes.empty())
                        m_writer.Move(part.at, part.from, part.size);
                    else
                        m_writer.Put(part.at, part.bytes.data(), uint32_t(part.bytes.size()));
            }
            bool Finish() { return m_writer.Finish(); }

        private:
            std::mutex m_mutex;
            disc::LayerWriter m_writer;
        };

        // The other edition's line for a sound of the installed game, in that game's own container. Empty: it has none.
        Bytes Line(const Other& other, const Language& language, const Sound* packed, const std::string& name,
            std::span<const uint8_t> like)
        {
            if (packed != nullptr && !packed->bank.empty())
                return Fsb5From4(packed->bank, like);
            const auto places = other.voices.find(name);
            if (places == other.voices.end())
                return {};
            const auto place = places->second.find(language.code == "en" ? "" : language.name);
            return place == places->second.end() ? Bytes() : Fsb5From4(place->second.Read(), like);
        }

        // --- Pictures -------------------------------------------------------------------------------------------------

        std::optional<IgzFile::Picture> FindPicture(const IgzFile& file, const std::string& name)
        {
            for (IgzFile::Picture& picture : file.Pictures())
                if (Normal(picture.name).ends_with(name))
                    return std::move(picture);
            return std::nullopt;
        }

        // Rows of DXT5 blocks as the Wii U stores them; empty for another size than `stored`.
        Bytes StoreCafe(uint32_t width, uint32_t height, const Bytes& rows, size_t stored)
        {
            using namespace wiiu::surface;
            Surface surface{};
            surface.dim = Dim2D;
            surface.width = width;
            surface.height = height;
            surface.depth = surface.mipLevels = 1;
            surface.format = 0x33; // GX2's BC3
            surface.use = UseTexture;
            Calculate(surface);
            const Level level = LevelLayout(surface, 0);
            if (surface.imageSize != stored || level.bytes > stored ||
                rows.size() != size_t(level.width) * level.height * level.elementBytes)
                return {};
            Bytes out(stored);
            Tile(level, 0, out.data(), rows.data(), size_t(level.width) * level.elementBytes);
            return out;
        }

        struct Picture // a DXT5 one of the installed game
        {
            IgzFile::Picture entry;
            uint64_t pixelsAt = 0;
            size_t pixelsSize = 0;
            art::CafeRows rows;
        };

        std::optional<Picture> ReadPicture(const IgzFile& file, const std::string& name)
        {
            Picture picture;
            auto entry = FindPicture(file, name);
            if (!entry)
                return std::nullopt;
            const Bytes pixels = file.Pixels(*entry);
            if (!art::ReadCafeRows(entry->format, entry->width, entry->height, pixels, picture.rows) ||
                picture.rows.format != art::TextureFormat::Dxt5)
                return std::nullopt;
            const auto at = file.PixelsAt(*entry);
            if (!at)
                return std::nullopt;
            picture.entry = std::move(*entry);
            picture.pixelsAt = *at;
            picture.pixelsSize = pixels.size();
            return picture;
        }

        // igCharMetrics: the character, then its advance, place, size and place in the picture.
        constexpr uint32_t GlyphCharacter = 0x08, GlyphMetrics = 0x0C;
        struct Glyph
        {
            char16_t character = 0;
            float advance = 0, x = 0, y = 0, width = 0, height = 0, left = 0, top = 0, right = 0, bottom = 0;
        };
        static_assert(sizeof(Glyph) == 40);

        std::vector<std::pair<uint64_t, Glyph>> Glyphs(const IgzFile& file) // each with its place in the file
        {
            std::vector<std::pair<uint64_t, Glyph>> glyphs;
            for (const uint64_t object : file.ObjectOffsets())
                if (file.TypeName(object) == "igCharMetrics")
                {
                    Glyph glyph;
                    glyph.character = char16_t(file.Be32(object + GlyphCharacter) >> 16);
                    float* const values[] = { &glyph.advance, &glyph.x, &glyph.y, &glyph.width, &glyph.height,
                        &glyph.left, &glyph.top, &glyph.right, &glyph.bottom };
                    for (uint32_t i = 0; i < std::size(values); i++)
                        *values[i] = std::bit_cast<float>(file.Be32(object + GlyphMetrics + 4 * i));
                    glyphs.emplace_back(object, glyph);
                }
            return glyphs;
        }

        // The Wii's pictures are two CMPR ones: the colours, and the alpha as a grey picture of the same name.
        std::optional<art::Image> ReadWiiPicture(const IgzFile& file, const std::string& name)
        {
            art::Image image;
            for (const char* part : { "", "_alphachannel" })
            {
                const auto picture = FindPicture(file, name + part);
                if (!picture)
                    return std::nullopt;
                const Bytes pixels = file.Pixels(*picture);
                if (pixels.empty() ||
                    (image.width != 0 && (picture->width != image.width || picture->height != image.height)))
                    return std::nullopt;
                std::vector<uint32_t> texels(size_t(picture->width) * picture->height);
                if (!wii::gx::Decode(wii::gx::TextureFormat::CMPR, pixels.data(), pixels.size(), picture->width,
                        picture->height, reinterpret_cast<uint8_t*>(texels.data())))
                    return std::nullopt;
                if (image.width == 0)
                    image = { picture->width, picture->height, std::move(texels) };
                else
                    for (size_t i = 0; i < texels.size(); i++)
                        image.rgba[i] = (image.rgba[i] & 0xFFFFFF) | (texels[i] & 0xFF) << 24;
            }
            return image;
        }

        // The other edition names its own console's buttons in a few texts: each sign that only it has gives way to the one
        // that only the installed game has, in their order.
        std::u16string OwnSigns(std::u16string words, const std::u16string& own, const std::u16string& signs)
        {
            const auto only = [&](const std::u16string& in, const std::u16string& other) {
                std::u16string found;
                for (const char16_t letter : in)
                    if (signs.find(letter) != std::u16string::npos && other.find(letter) == std::u16string::npos &&
                        found.find(letter) == std::u16string::npos)
                        found += letter;
                return found;
            };
            const std::u16string theirs = only(words, own), ours = only(own, words);
            if (theirs.size() == ours.size())
                for (char16_t& letter : words)
                    if (const size_t sign = theirs.find(letter); sign != std::u16string::npos)
                        letter = ours[sign];
            return words;
        }

        // The installed game's font with the other's letters, which have the accents, and its own signs: the buttons are
        // this console's. The picture and the letters' records keep their places and sizes, and the signs' rows their
        // blocks: the host knows the picture by them to draw the buttons of the pad in use (runtime/host/atlas_glyphs.h).
        bool Font(const IgzFile& own, const IgzFile& other, const Recipe& recipe, uint64_t base, Layer::File& out,
            std::string& problem)
        {
            const auto ownPicture = ReadPicture(own, recipe.font.picture);
            const auto otherImage = ReadWiiPicture(other, recipe.font.picture);
            const auto places = Glyphs(own);
            uint64_t list = 0;
            for (const uint64_t object : own.ObjectOffsets())
                if (own.TypeName(object) == "igCharMetricsList" && own.Be32(object + 8) == places.size())
                    list = object;
            if (!ownPicture || !otherImage || places.empty() || list == 0)
            {
                problem = "the font is not the one expected";
                return false;
            }
            const art::Image& from = *otherImage;
            const uint32_t sheetWidth = ownPicture->entry.width, sheetHeight = ownPicture->entry.height;
            const auto texel = [](float part, uint32_t side) {
                return uint32_t(std::clamp(part * float(side) + 0.5f, 0.0f, float(side)));
            };
            std::map<char16_t, Glyph> letters;
            for (const auto& [at, glyph] : Glyphs(other))
            {
                Glyph letter = glyph;
                letter.y -= recipe.font.up;
                letters[glyph.character] = letter;
            }
            std::vector<Glyph> placed;
            uint32_t signsTop = sheetHeight, signsBottom = 0; // whole rows of blocks
            for (const auto& [at, glyph] : places)
                if (recipe.font.signs.find(glyph.character) != std::u16string::npos)
                {
                    letters.erase(glyph.character);
                    placed.push_back(glyph);
                    signsTop = std::min(signsTop, texel(glyph.top, sheetHeight) / 4 * 4);
                    signsBottom = std::max(signsBottom, AlignUp(texel(glyph.bottom, sheetHeight), 4));
                }

            // The other font's cells are all as high as its line: only the inked rows are kept.
            struct Letter
            {
                Glyph glyph;
                uint32_t left, top, width, height; // texels
            };
            std::vector<Letter> cut;
            for (const auto& [character, letter] : letters)
            {
                Glyph glyph = letter;
                const uint32_t left = texel(glyph.left, from.width), right = texel(glyph.right, from.width);
                uint32_t top = texel(glyph.top, from.height), bottom = texel(glyph.bottom, from.height);
                const auto empty = [&](uint32_t row) {
                    for (uint32_t x = left; x < right; x++)
                        if (from.rgba[size_t(row) * from.width + x] >> 24 != 0)
                            return false;
                    return true;
                };
                const float scale = bottom > top ? glyph.height / float(bottom - top) : 0;
                const uint32_t cellTop = top;
                while (top < bottom && empty(top))
                    top++;
                while (bottom > top && empty(bottom - 1))
                    bottom--;
                glyph.y += float(top - cellTop) * scale;
                glyph.height = float(bottom - top) * scale;
                cut.push_back({ glyph, left, top, right > left ? right - left : 0, bottom - top });
            }

            // Rows of letters, the highest first (they fit no other way), each on whole blocks with a texel of nothing
            // around it.
            std::stable_sort(
                cut.begin(), cut.end(), [](const Letter& a, const Letter& b) { return a.height > b.height; });
            art::Image sheet{ sheetWidth, sheetHeight, std::vector<uint32_t>(size_t(sheetWidth) * sheetHeight) };
            uint32_t penX = 0, penY = 0, rowHeight = 0;
            for (auto& [glyph, left, top, width, height] : cut)
            {
                if (penX + width + 2 > sheet.width)
                    penX = 0, penY = AlignUp(penY + rowHeight, 4), rowHeight = 0;
                if (penY + height + 2 > signsTop && penY < signsBottom)
                    penX = 0, penY = signsBottom, rowHeight = 0;
                if (width + 2 > sheet.width || penY + height + 2 > sheet.height)
                {
                    problem = "the font has no room for the letters";
                    return false;
                }
                for (uint32_t y = 0; y < height; y++)
                    for (uint32_t x = 0; x < width; x++)
                        sheet.rgba[size_t(penY + 1 + y) * sheet.width + penX + 1 + x] =
                            from.rgba[size_t(top + y) * from.width + left + x];
                glyph.left = float(penX + 1) / float(sheet.width);
                glyph.right = float(penX + 1 + width) / float(sheet.width);
                glyph.top = float(penY + 1) / float(sheet.height);
                glyph.bottom = float(penY + 1 + height) / float(sheet.height);
                placed.push_back(glyph);
                penX = AlignUp(penX + width + 2, 4);
                rowHeight = std::max(rowHeight, height + 2);
            }
            if (placed.size() > places.size())
            {
                problem = "the font has too many letters";
                return false;
            }
            std::sort(
                placed.begin(), placed.end(), [](const Glyph& a, const Glyph& b) { return a.character < b.character; });
            Bytes blocks = hdtex::EncodeBc3(sheet);
            const Bytes& ownBlocks = ownPicture->rows.data;
            const size_t blockRow = size_t(ownPicture->rows.width) * 16;
            if (blocks.size() == ownBlocks.size() && signsTop < signsBottom)
                std::copy(ownBlocks.begin() + ptrdiff_t(signsTop / 4 * blockRow),
                    ownBlocks.begin() + ptrdiff_t(signsBottom / 4 * blockRow),
                    blocks.begin() + ptrdiff_t(signsTop / 4 * blockRow));
            Bytes pixels = StoreCafe(sheet.width, sheet.height, blocks, ownPicture->pixelsSize);
            if (pixels.empty())
            {
                problem = "the font's picture is not stored as expected";
                return false;
            }
            out.Put(base + ownPicture->pixelsAt, std::move(pixels));
            for (size_t i = 0; i < placed.size(); i++) // in the characters' order, as the game looks them up
            {
                const Glyph& glyph = placed[i];
                Bytes record(4 + 9 * 4);
                PutBe16(&record[0], glyph.character);
                const float values[] = { glyph.advance, glyph.x, glyph.y, glyph.width, glyph.height, glyph.left,
                    glyph.top, glyph.right, glyph.bottom };
                for (size_t v = 0; v < std::size(values); v++)
                    PutBe32(&record[4 + 4 * v], std::bit_cast<uint32_t>(values[v]));
                out.Put(base + places[i].first + GlyphCharacter, std::move(record));
            }
            out.PutBe(base + list + 8, uint32_t(placed.size()));
            return true;
        }

        bool Title(const IgzFile& own, const Recipe& recipe, uint64_t base, Layer::File& out, std::string& problem)
        {
            auto picture = ReadPicture(own, recipe.title.picture);
            if (!picture || recipe.title.clearTo > picture->entry.height)
            {
                problem = "the title's picture is not the one expected";
                return false;
            }
            const size_t row = size_t(picture->rows.width) * 16;
            Bytes& blocks = picture->rows.data;
            std::fill(blocks.begin() + ptrdiff_t(recipe.title.clearFrom / 4 * row),
                blocks.begin() + ptrdiff_t(AlignUp(recipe.title.clearTo, 4) / 4 * row), uint8_t(0));
            Bytes pixels = StoreCafe(picture->entry.width, picture->entry.height, blocks, picture->pixelsSize);
            if (pixels.empty())
            {
                problem = "the title's picture is not stored as expected";
                return false;
            }
            out.Put(base + picture->pixelsAt, std::move(pixels));
            return true;
        }

        // --- Movies ---------------------------------------------------------------------------------------------------

        // A Bink movie: its header, its tracks' ("max decoded bytes" each, then rate and flags, then number), a list of
        // where its frames start (and end), then the frames: each track's packet after its size, then the picture.
        struct Movie
        {
            uint32_t frames = 0, tracks = 0;
            size_t tracksAt = 0x2C, listAt = 0;
            Bytes head; // up to the first frame
            uint32_t Start(uint32_t frame) const { return Le32(&head[listAt + 4 * size_t(frame)]) & ~1u; }
            uint32_t Number(uint32_t track) const
            {
                return Le32(&head[tracksAt + 8 * size_t(tracks) + 4 * size_t(track)]);
            }
        };

        using ReadAt = std::function<bool(uint64_t at, size_t size, uint8_t* out)>;

        std::optional<Movie> ReadMovie(const ReadAt& read, uint64_t size)
        {
            Movie movie;
            movie.head.resize(movie.tracksAt);
            if (size < movie.tracksAt || !read(0, movie.head.size(), movie.head.data()) ||
                memcmp(movie.head.data(), "BIKi", 4) != 0)
                return std::nullopt;
            movie.frames = Le32(&movie.head[0x08]);
            movie.tracks = Le32(&movie.head[0x28]);
            if (movie.frames == 0 || movie.frames > 0x100000 || movie.tracks > 64)
                return std::nullopt;
            movie.listAt = movie.tracksAt + 12 * size_t(movie.tracks);
            const size_t whole = movie.listAt + 4 * (size_t(movie.frames) + 1);
            if (whole > size)
                return std::nullopt;
            movie.head.resize(whole);
            if (!read(0, whole, movie.head.data()))
                return std::nullopt;
            for (uint32_t frame = 0; frame < movie.frames; frame++)
                if (movie.Start(frame) < whole || movie.Start(frame) > movie.Start(frame + 1))
                    return std::nullopt;
            return movie.Start(movie.frames) <= size ? std::optional(std::move(movie)) : std::nullopt;
        }

        // The installed game's movie with the other's track of a language in place of its only one. The picture is moved
        // as it is, and so are the frames: a movie with a few more of them than the other ends in silence.
        bool MovieSound(const Movie& own, const ReadAt& readOwn, const Movie& other, const Bytes& otherFile,
            uint32_t language, Layer::File& out)
        {
            uint32_t track = 0;
            while (track < other.tracks && other.Number(track) != language)
                track++;
            if (track == other.tracks || own.tracks != 1)
                return false;
            Bytes head = own.head;
            // The other's size of a decoded packet, rate and flags; the number stays the one this game asks for.
            memcpy(&head[own.tracksAt], &other.head[other.tracksAt + 4 * size_t(track)], 4);
            memcpy(
                &head[own.tracksAt + 4], &other.head[other.tracksAt + 4 * size_t(other.tracks) + 4 * size_t(track)], 4);
            uint32_t at = own.Start(0), largest = 0;
            std::vector<Layer::File::Part> parts;
            for (uint32_t frame = 0; frame < own.frames; frame++)
            {
                const uint32_t start = own.Start(frame), end = own.Start(frame + 1);
                uint8_t size[4];
                if (end - start < 4 || !readOwn(start, 4, size) || Le32(size) > end - start - 4)
                    return false;
                const uint32_t picture = start + 4 + Le32(size);
                Bytes sound(4); // a packet of nothing
                if (frame < other.frames)
                {
                    uint32_t packet = other.Start(frame);
                    const uint32_t last = other.Start(frame + 1);
                    for (uint32_t t = 0;; t++)
                    {
                        if (last - packet < 4 || Le32(&otherFile[packet]) > last - packet - 4)
                            return false;
                        const uint32_t next = packet + 4 + Le32(&otherFile[packet]);
                        if (t == track)
                        {
                            sound.assign(otherFile.begin() + packet, otherFile.begin() + next);
                            break;
                        }
                        packet = next;
                    }
                }
                uint8_t* const entry = &head[own.listAt + 4 * size_t(frame)];
                PutLe32(entry, at | (Le32(entry) & 1)); // the low bit: a key frame
                const uint32_t soundSize = uint32_t(sound.size());
                parts.push_back({ at, std::move(sound) });
                if (end != picture)
                    parts.push_back({ at + soundSize, {}, picture, end - picture });
                largest = std::max(largest, soundSize + end - picture);
                at += soundSize + end - picture;
            }
            PutLe32(&head[own.listAt + 4 * size_t(own.frames)], at);
            PutLe32(&head[0x04], at - 8);
            PutLe32(&head[0x0C], largest);
            out.Put(0, std::move(head));
            out.parts.insert(
                out.parts.end(), std::make_move_iterator(parts.begin()), std::make_move_iterator(parts.end()));
            return true;
        }

        // --- One archive of the installed game ------------------------------------------------------------------------

        struct Maker
        {
            const art::Disc& game;
            const Recipe& recipe;
            const Other& other;
            Layer base;
            std::vector<std::unique_ptr<Layer>> texts, voices; // by language
            std::mutex mutex;
            std::vector<size_t> textCount, voiceCount, movieCount;
            std::vector<std::string> notes;

            Maker(const art::Disc& game, const Recipe& recipe, const Other& other)
                : game(game),
                  recipe(recipe),
                  other(other),
                  textCount(other.languages.size()),
                  voiceCount(other.languages.size()),
                  movieCount(other.languages.size())
            {}

            void Note(std::string text)
            {
                std::lock_guard lock(mutex);
                notes.push_back(std::move(text));
            }

            // The other edition's words for a text of the installed game: ours, else the archive's, else any archive's.
            const std::u16string* Text(const Other::Level* level, size_t language, const std::string& name,
                const std::map<std::string, std::u16string>& ours) const
            {
                if (const auto message = ours.find(name); message != ours.end())
                    return &message->second;
                const auto alias = recipe.same.find(name);
                const std::string& wanted = alias != recipe.same.end() ? alias->second : name;
                if (level != nullptr)
                    if (const auto text = level->texts[language].find(wanted); text != level->texts[language].end())
                        return &text->second;
                const auto text = other.anywhere[language].find(wanted);
                return text != other.anywhere[language].end() ? &text->second : nullptr;
            }

            void Level(const Archive& archive);
            void Pack(const Archive& archive, size_t entry, uint32_t at, Layer::File& baseFile,
                std::vector<Layer::File>& textFiles, std::vector<Layer::File>& voiceFiles);
            void Voices(const Archive& archive);
            void Movie(const std::string& path);
        };

        void Maker::Level(const Archive& archive)
        {
            const size_t count = other.languages.size();
            const Layer::File empty{ archive.path, archive.size, {} };
            Layer::File baseFile = empty;
            std::vector<Layer::File> textFiles(count, empty), voiceFiles(count, empty);
            uint32_t end = AlignUp(archive.size, EntryAlign);
            const auto level = archive.Entry("level.bld");
            const bool font = archive.path == Normal(recipe.font.archive),
                       title = archive.path == Normal(recipe.title.archive);
            if (level && (font || title))
            {
                Bytes bytes = archive.iga.Read(*level);
                std::string problem = "it cannot be read";
                Layer::File pictures = empty;
                if (const auto own = IgzFile::Parse(bytes))
                {
                    if (title)
                        Title(*own, recipe, end, pictures, problem);
                    for (const Archive& from : other.archives)
                        if (font && from.path == Normal(recipe.font.from))
                            if (const auto letters = ReadIgz(from, "level.bld"))
                                Font(*own, *letters, recipe, end, pictures, problem);
                }
                if (pictures.parts.empty())
                    Note(archive.path + ": " + problem);
                else
                {
                    const auto size = uint32_t(bytes.size());
                    baseFile.PutEntry(archive, *level, end, size);
                    baseFile.Put(end, std::move(bytes));
                    for (Layer::File& file : textFiles)
                        file.parts.insert(file.parts.end(), pictures.parts.begin(), pictures.parts.end());
                    end = AlignUp(end + size, EntryAlign);
                }
            }
            // Last: a language's texts are its end, and as long as they need to be.
            if (const auto pack = archive.Entry(Normal(recipe.own) + ".pak"))
                Pack(archive, *pack, end, baseFile, textFiles, voiceFiles);
            base.Add(baseFile);
            for (size_t l = 0; l < count; l++)
            {
                texts[l]->Add(textFiles[l]);
                voices[l]->Add(voiceFiles[l]);
            }
        }

        void Maker::Pack(const Archive& archive, size_t entry, uint32_t at, Layer::File& baseFile,
            std::vector<Layer::File>& textFiles, std::vector<Layer::File>& voiceFiles)
        {
            const auto pack = ReadPack(archive, entry);
            if (!pack)
                return Note(archive.path + ": its language cannot be read");
            Bytes bytes = pack->file.Bytes();
            const std::vector<IgzFile::Section>& sections = pack->file.Sections();
            const size_t count = other.languages.size();
            const auto levelIt = other.levels.find(archive.path);
            const Other::Level* const level = levelIt != other.levels.end() ? &levelIt->second : nullptr;

            // The lines kept in the pack itself get as much room as the longest language's takes.
            struct Slot
            {
                const Sound* sound;
                uint64_t from; // in the pack as it was
                uint32_t at = 0; // from its section's start
                std::vector<Bytes> lines; // by language; empty: the game's own stays
            };
            std::vector<Slot> slots;
            for (const Sound& sound : pack->sounds)
                if (!sound.bank.empty())
                    slots.push_back({ &sound, *pack->file.Pointer(pack->file.Be32(sound.object + SoundData)), 0, {} });
            std::sort(slots.begin(), slots.end(), [](const Slot& a, const Slot& b) { return a.from < b.from; });
            uint64_t shift = 0;
            const IgzFile::Section* soundSection = nullptr;
            if (!slots.empty())
            {
                for (const IgzFile::Section& section : sections)
                    if (section.at <= slots.front().from && slots.front().from < section.at + section.size)
                        soundSection = &section;
                const bool together = soundSection != nullptr &&
                                      slots.back().from < soundSection->at + soundSection->size &&
                                      soundSection->at + soundSection->size <= bytes.size();
                if (!together || slots.front().sound->object > soundSection->at)
                    return Note(archive.path + ": its sounds are not where they were expected");
                Bytes grown(bytes.begin() + ptrdiff_t(soundSection->at), bytes.begin() + ptrdiff_t(slots.front().from));
                for (Slot& slot : slots)
                {
                    size_t room = slot.sound->bank.size();
                    for (size_t l = 0; l < count; l++)
                    {
                        const Sound* packed = nullptr;
                        if (level != nullptr)
                            if (const auto it = level->sounds[l].find(slot.sound->name); it != level->sounds[l].end())
                                packed = &it->second;
                        slot.lines.push_back(
                            Line(other, other.languages[l], packed, slot.sound->name, slot.sound->bank));
                        room = std::max(room, slot.lines.back().size());
                    }
                    grown.resize(AlignUp(uint32_t(grown.size()), 16));
                    slot.at = uint32_t(grown.size());
                    grown.insert(grown.end(), slot.sound->bank.begin(), slot.sound->bank.end());
                    grown.resize(slot.at + room);
                }
                grown.resize(std::max<size_t>(AlignUp(uint32_t(grown.size()), 16), size_t(soundSection->size)));
                // What follows moves by whole 16 bytes, so that everything keeps its alignment.
                shift = AlignUp(uint32_t(grown.size() - soundSection->size), 16);
                grown.resize(size_t(soundSection->size + shift));
                for (const Slot& slot : slots)
                {
                    const uint32_t pointer = pack->file.Be32(slot.sound->object + SoundData);
                    PutBe32(&bytes[size_t(slot.sound->object + SoundData)],
                        pointer + slot.at - uint32_t(slot.from - soundSection->at));
                }
                PutBe32(&bytes[size_t(soundSection->entry + 4)], uint32_t(grown.size()));
                for (const IgzFile::Section& section : sections)
                    if (section.at > soundSection->at)
                        PutBe32(&bytes[size_t(section.entry)], uint32_t(section.at + shift));
                const auto start = bytes.begin() + ptrdiff_t(soundSection->at);
                bytes.erase(start, start + ptrdiff_t(soundSection->size));
                bytes.insert(bytes.begin() + ptrdiff_t(soundSection->at), grown.begin(), grown.end());
            }
            const auto moved = [&](uint64_t place) {
                return place + (soundSection && place > soundSection->at ? shift : 0);
            };

            const uint32_t packSize = uint32_t(bytes.size());
            baseFile.PutEntry(archive, entry, at, packSize);

            // The texts: the end of the pack, which can be longer.
            const std::vector<std::string> names = pack->info != 0 ? TextNames(archive) : std::vector<std::string>();
            const IgzFile::Section& last = sections.back();
            if (pack->info != 0 && (pack->texts.size() != names.size() ||
                                       last.at + last.size != pack->file.Bytes().size() || pack->textAt < last.at))
                Note(archive.path + ": its texts are not in the order expected");
            else if (pack->info != 0)
                for (size_t l = 0; l < count; l++)
                {
                    std::map<std::string, std::u16string> ours;
                    for (const std::string& name : names)
                        if (const auto message = recipe.messages.find(name); message != recipe.messages.end())
                        {
                            const auto text = message->second.find(other.languages[l].code);
                            ours[name] = Utf16(text != message->second.end() ? text->second : message->second.at("en"));
                        }
                    Bytes text;
                    size_t found = 0;
                    for (size_t t = 0; t < names.size(); t++)
                    {
                        const std::u16string* words = Text(level, l, names[t], ours);
                        found += words != nullptr;
                        for (const char16_t letter :
                            words != nullptr ? OwnSigns(*words, pack->texts[t], recipe.font.signs) : pack->texts[t])
                            text.insert(text.end(), { uint8_t(letter >> 8), uint8_t(letter) });
                        text.insert(text.end(), 2, uint8_t(0));
                    }
                    const uint64_t textAt = moved(pack->textAt), lastAt = moved(last.at);
                    const auto size = uint32_t(text.size());
                    Layer::File& file = textFiles[l];
                    Bytes entrySize(4);
                    PutLe32(entrySize.data(), uint32_t(textAt + size));
                    file.Put(archive.iga.EntryAt(entry) + 4, std::move(entrySize));
                    file.PutBe(at + last.entry + 4, uint32_t(textAt + size - lastAt));
                    file.PutBe(at + pack->info + PackTextSize,
                        (pack->file.Be32(pack->info + PackTextSize) & ~SizeMask) | size);
                    file.Put(at + textAt, std::move(text));
                    std::lock_guard lock(mutex);
                    textCount[l] += found;
                }
            baseFile.Put(at, std::move(bytes));

            // The voices: how long each is, and the ones kept here. A line the other edition lacks stays the game's own.
            for (size_t l = 0; l < count && level != nullptr; l++)
                for (const Sound& sound : pack->sounds)
                {
                    const auto it = level->sounds[l].find(sound.name);
                    if (it == level->sounds[l].end())
                        continue;
                    if (!sound.bank.empty())
                    {
                        const auto slot = std::find_if(slots.begin(), slots.end(),
                            [&](const Slot& candidate) { return candidate.sound == &sound; });
                        if (slot->lines[l].empty())
                            continue;
                        voiceFiles[l].PutBe(at + sound.object + SoundSize,
                            (pack->file.Be32(sound.object + SoundSize) & ~SizeMask) | uint32_t(slot->lines[l].size()));
                        voiceFiles[l].Put(at + soundSection->at + slot->at, slot->lines[l]);
                    }
                    voiceFiles[l].PutBe(at + sound.object + SoundSeconds, it->second.seconds);
                }
        }

        void Maker::Voices(const Archive& archive)
        {
            struct Own
            {
                std::string name;
                size_t entry;
                Bytes bank; // its head: what a new one is made like
            };
            std::vector<Own> lines;
            for (size_t i = 0; i < archive.iga.Count(); i++)
            {
                std::string language, name = VoiceName(archive.iga.Name(i), language);
                if (!name.empty() && language == Normal(recipe.own))
                    lines.push_back({ std::move(name), i, archive.iga.Read(i, 0x200) });
            }
            for (size_t l = 0; l < other.languages.size() && !lines.empty(); l++)
            {
                Layer::File file{ archive.path, archive.size, {} };
                uint32_t end = AlignUp(archive.size, EntryAlign);
                size_t found = 0;
                for (const Own& line : lines)
                {
                    Bytes bank = Line(other, other.languages[l], nullptr, line.name, line.bank);
                    if (bank.empty())
                        continue;
                    const auto size = uint32_t(bank.size());
                    file.PutEntry(archive, line.entry, end, size);
                    file.Put(end, std::move(bank));
                    end = AlignUp(end + size, EntryAlign);
                    found++;
                }
                voices[l]->Add(file);
                std::lock_guard lock(mutex);
                voiceCount[l] += found;
            }
        }

        void Maker::Movie(const std::string& path)
        {
            const std::string name = Normal(std::filesystem::path(path).stem().string());
            const auto place = other.movies.find(name);
            if (place == other.movies.end())
                return;
            const ReadAt readOwn = [&](uint64_t at, size_t size, uint8_t* out) {
                return game.read(path, at, size, out);
            };
            const auto own = ReadMovie(readOwn, game.size(path));
            if (!own || own->tracks != 1)
                return;
            const Bytes file = place->second.Read();
            const auto from = ReadMovie(
                [&](uint64_t at, size_t size, uint8_t* out) {
                    if (at + size > file.size())
                        return false;
                    memcpy(out, file.data() + at, size);
                    return true;
                },
                file.size());
            if (!from)
                return Note(path + ": the other edition's cannot be read");
            if (from->tracks < 2) // the same sound in every language
                return;
            for (size_t l = 0; l < other.languages.size(); l++)
            {
                Layer::File out{ path, uint32_t(game.size(path)), {} };
                if (!MovieSound(*own, readOwn, *from, file, other.languages[l].number, out))
                {
                    Note(path + ": no sound in " + other.languages[l].code);
                    continue;
                }
                voices[l]->Add(out);
                std::lock_guard lock(mutex);
                movieCount[l]++;
            }
        }
    }

    std::vector<uint8_t> Fsb5From4(std::span<const uint8_t> fsb4, std::span<const uint8_t> like)
    {
        // FSB4: a header of 0x30 bytes, a sample header (its size, a name, the samples at 0x20, the data's bytes at 0x24,
        // the format at 0x30, the rate at 0x34, the channels at 0x3E, 46 bytes for each channel's ADPCM at 0x50), the data.
        constexpr size_t Head4 = 0x30, Dsp4 = Head4 + 0x50, DspSize = 46;
        constexpr uint32_t Adpcm4 = 0x02000000;
        // FSB5: a header of 0x3C bytes, a sample header (8 bytes, then a chunk of ADPCM ones), the names, the data.
        constexpr size_t Head5 = 0x3C, Dsp5 = Head5 + 12;
        constexpr uint32_t DspChunk = 7u << 25;
        static constexpr uint32_t Rates[] = { 4000, 8000, 11000, 11025, 16000, 22050, 24000, 32000, 44100, 48000,
            96000 };
        if (fsb4.size() < Dsp4 + DspSize || memcmp(fsb4.data(), "FSB4", 4) != 0 || Le32(&fsb4[4]) != 1 ||
            (Le32(&fsb4[Head4 + 0x30]) & Adpcm4) == 0 || like.size() < Dsp5 + DspSize ||
            memcmp(like.data(), "FSB5", 4) != 0 || Le32(&like[8]) != 1 || Le32(&like[0x18]) != 6)
            return {};
        const uint32_t samples = Le32(&fsb4[Head4 + 0x20]), rate = Le32(&fsb4[Head4 + 0x34]);
        const uint32_t channels = fsb4[Head4 + 0x3E] | fsb4[Head4 + 0x3F] << 8;
        const size_t from = Head4 + size_t(Le32(&fsb4[8])), size = Le32(&fsb4[12]);
        const size_t data = Head5 + size_t(Le32(&like[12])) + Le32(&like[16]);
        const uint64_t field = Le32(&like[Head5]) | uint64_t(Le32(&like[Head5 + 4])) << 32;
        const auto* const known = std::find(std::begin(Rates), std::end(Rates), rate);
        // One channel: more are stored in turns, not the same in both.
        if (channels != 1 || (field >> 5 & 3) != 0 || (field >> 7 & 0x7FFFFFF) != 0 || known == std::end(Rates) ||
            Le32(&like[Head5 + 8]) != (DspChunk | uint32_t(DspSize) << 1) || samples == 0 || samples >= 1u << 30 ||
            from > fsb4.size() || size > fsb4.size() - from || size > UINT32_MAX - 32 || data > like.size() ||
            (uint64_t(samples) + 13) / 14 * 8 > size)
            return {};
        std::vector<uint8_t> out(like.begin(), like.begin() + ptrdiff_t(data));
        const uint64_t changed =
            (field & 0x3FFFFFFE1ull) | uint64_t(known - std::begin(Rates)) << 1 | uint64_t(samples) << 34;
        PutLe32(&out[0x14], AlignUp(uint32_t(size), 32));
        PutLe32(&out[Head5], uint32_t(changed));
        PutLe32(&out[Head5 + 4], uint32_t(changed >> 32));
        memcpy(&out[Dsp5], &fsb4[Dsp4], DspSize);
        out.insert(out.end(), fsb4.begin() + ptrdiff_t(from), fsb4.begin() + ptrdiff_t(from + size));
        out.resize(data + AlignUp(uint32_t(size), 32));
        return out;
    }

    bool ReadRecipe(const std::string& text, Recipe& recipe, std::string& error)
    {
        collection::Json json;
        if (!collection::Json::Parse(text, json, error))
            return false;
        if (json["format"].AsInt() != 1 || json["own"].AsString().empty() || json["discs"].Items().empty())
        {
            error = "not a list of languages";
            return false;
        }
        recipe.own = json["own"].AsString();
        recipe.discName = json["disc_name"].AsString();
        for (const collection::Json& id : json["discs"].Items())
            recipe.discs.push_back(id.AsString());
        const collection::Json &font = json["font"], &title = json["title"];
        recipe.font = { font["archive"].AsString(), font["from"].AsString(), Normal(font["picture"].AsString()),
            Utf16(font["signs"].AsString()), float(font["up"].AsNumber()) };
        recipe.title = { title["archive"].AsString(), Normal(title["picture"].AsString()), 0, 0 };
        if (const auto& rows = title["clear"].Items(); rows.size() == 2)
            recipe.title.clearFrom = uint32_t(rows[0].AsInt()), recipe.title.clearTo = uint32_t(rows[1].AsInt());
        for (const auto& [name, value] : json["same"].Members())
            recipe.same[name] = value.AsString();
        for (const auto& [name, words] : json["messages"].Members())
        {
            for (const auto& [code, value] : words.Members())
                recipe.messages[name][code] = value.AsString();
            if (!recipe.messages[name].contains("en"))
            {
                error = name + " has no English";
                return false;
            }
        }
        return true;
    }

    bool IsDisc(const Recipe& recipe, const std::string& gameId)
    {
        return std::any_of(recipe.discs.begin(), recipe.discs.end(),
            [&](const std::string& id) { return !id.empty() && gameId.starts_with(id); });
    }

    bool Make(const art::Disc& game, const art::Disc& disc, const Recipe& recipe, const std::filesystem::path& folder,
        unsigned jobs, const std::function<void(uint64_t, uint64_t)>& progress, Made& made, std::string& error)
    {
        // A level's file is up to 140 MB once unpacked: a few at a time.
        const unsigned few = std::clamp(jobs, 1u, 4u);
        const std::vector<Archive> archives = Archives(game, jobs);
        struct Task
        {
            const Archive* archive; // null: a movie
            std::string movie;
        };
        std::vector<Task> tasks;
        tasks.reserve(archives.size());
        for (const Archive& archive : archives)
            tasks.push_back({ &archive, {} });
        for (const std::string& file : game.files())
            if (Normal(file).ends_with(".mov"))
                tasks.push_back({ nullptr, file });
        std::mutex mutex;
        uint64_t done = 0, total = tasks.size() * 2;
        const auto step = [&] {
            std::lock_guard lock(mutex);
            progress(std::min(++done, total), total);
        };

        Other other;
        if (!ReadOther(disc, few, step, other, error))
            return false;
        done = std::max<uint64_t>(done, tasks.size());

        Maker maker(game, recipe, other);
        bool open = maker.base.Open(folder / "base.layer");
        for (const Language& language : other.languages)
        {
            made.languages.push_back(language.code);
            for (auto [layers, name] : { std::pair(&maker.texts, "text-"), std::pair(&maker.voices, "voice-") })
            {
                layers->push_back(std::make_unique<Layer>());
                open = layers->back()->Open(folder / (name + language.code + ".layer")) && open;
            }
        }
        if (!open)
        {
            error = "cannot write in the languages' folder";
            return false;
        }
        Parallel(tasks.size(), few, [&](size_t i) {
            if (tasks[i].archive == nullptr)
                maker.Movie(tasks[i].movie);
            else if (tasks[i].archive->path.ends_with(".bld"))
                maker.Level(*tasks[i].archive);
            else
                maker.Voices(*tasks[i].archive);
            step();
        });
        bool written = maker.base.Finish();
        for (size_t l = 0; l < other.languages.size(); l++)
        {
            written = maker.texts[l]->Finish() && written;
            written = maker.voices[l]->Finish() && written;
        }
        if (!written)
        {
            error = "the languages could not be written: the disk may be full";
            return false;
        }
        made.texts = *std::max_element(maker.textCount.begin(), maker.textCount.end());
        made.voices = *std::max_element(maker.voiceCount.begin(), maker.voiceCount.end());
        made.movies = *std::max_element(maker.movieCount.begin(), maker.movieCount.end());
        made.notes = std::move(maker.notes);
        std::sort(made.notes.begin(), made.notes.end());
        if (made.texts == 0)
        {
            error = "no text of the game is on this disc";
            return false;
        }
        return true;
    }
}
