// The languages of a game's other edition, laid over the installed one (disc/languages.h says where they go and what
// each file is). An Alchemy game keeps one language's texts and the lengths of its voices in a "<LANGUAGE>.pak" of each
// archive, its spoken lines in the streamed archives and its story movies' sound in the movies. The game goes on asking
// for its own language's: these layers answer with the chosen one's, matched by name (docs/tools/disc_languages.md).
#pragma once

#include "host/art/game_art.h"
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <span>
#include <string>
#include <vector>

namespace language_layers
{
    // A game's languages.json: names in both editions' files, and the messages only the installed one has, in our words.
    struct Recipe
    {
        std::string own; // the installed game's language, as its archives name it: "JAPANESE"
        std::vector<std::string> discs; // the other edition's: the start of a Wii disc's ID, or a whole one
        std::string discName; // what to call it
        struct
        {
            std::string archive, from, picture; // the installed game's archive, the other's, the picture in both
            std::u16string signs; // the characters that stay the installed game's: the buttons' pictures
            float up = 0; // texels between both fonts' lines
        } font;
        struct
        {
            std::string archive, picture;
            uint32_t clearFrom = 0, clearTo = 0; // rows: a line in the installed game's language
        } title;
        std::map<std::string, std::string> same; // a text of the installed game, and the other's that says the same
        std::map<std::string, std::map<std::string, std::string>> messages; // name, code, text
    };
    bool ReadRecipe(const std::string& json, Recipe& recipe, std::string& error);
    bool IsDisc(const Recipe& recipe, const std::string& gameId);

    struct Made
    {
        std::vector<std::string> languages; // settings codes
        size_t texts = 0, voices = 0, movies = 0; // of one language, the most
        std::vector<std::string> notes; // what was left in the game's own language, and why
    };
    // Writes base.layer and each language's two layers into `folder`, which exists and is empty. `progress` (done, total)
    // is called from any thread, one at a time. False with `error` set; `folder` then holds nothing of use.
    bool Make(const art::Disc& game, const art::Disc& other, const Recipe& recipe, const std::filesystem::path& folder,
        unsigned jobs, const std::function<void(uint64_t, uint64_t)>& progress, Made& made, std::string& error);

    // One sound in FMOD's FSB4 bank (the Wii's) as an FSB5 one (the Wii U's), its ADPCM as it is. `like`: a bank of the
    // installed game, whose other fields it keeps. Empty: not one sound of this ADPCM in each, with as many channels.
    std::vector<uint8_t> Fsb5From4(std::span<const uint8_t> fsb4, std::span<const uint8_t> like);
}
