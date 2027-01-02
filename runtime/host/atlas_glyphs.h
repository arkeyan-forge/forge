#pragma once

// Button glyphs that follow the device being played (docs/runtime/wii/remotes.md): the game's own pictures of the
// Classic Controller's buttons sit in cells of texture atlases (registered by the game, games/*/<id>/), redrawn after
// each decode for the style in use (host/glyph_draw.h): the player's pad (Xbox, PlayStation, Nintendo) or the
// keyboard's keys. The Classic's buttons come from the pad by position (remote.h), so each cell names the pad button
// that presses it.
#include "host/glyphs.h"
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

union SDL_Event;
struct SDL_Gamepad;

namespace wii::glyphs
{
    struct Atlas
    {
        uint64_t hash; // XXH3 of the texture's encoded bytes, as read from guest memory
        uint16_t width, height;
        std::span<const ::glyphs::Cell> cells;
        bool coverage = false; // an I8 page that holds the pictures' coverage, beside a colour page of the same layout
        bool flipped = false; // stored upside down
        bool over = false; // cells drawn over the game's pixels, not in cleared ones (an opaque model's texture)
        // RowsHash of the game's own page, 0: none. Also redraws a page whose other rows changed (an added language's letters).
        uint64_t rows = 0;
        uint32_t channels = 0xFFFFFFFF; // of a coverage page: the bits of an RGBA texel (red the lowest) that hold it
        // The letters of a white card, stored mirrored: its cells, given as the card is seen, are blanked, then drawn over.
        bool card = false;
    };

    // The game's atlases, kept by reference (a static initialiser of the game's code may call it). Then once SDL's
    // video is up (the keycaps need the keyboard's layout) and before the first frame, the `glyphs` setting ("auto":
    // the last device used; "wii": the game's own pictures; or a style: xboxone, playstation, playstation3, nintendo,
    // keyboard; "xbox" and "xbox360" draw the Xbox buttons).
    void Register(std::span<const Atlas> atlases);
    void Configure(std::string_view setting);

    // The keycaps' labels (host/glyph_draw.h's order), after Configure and when the player rebinds a key: the atlases
    // drawn with the old ones are drawn again.
    void SetKeycaps(std::span<const std::string> labels);

    // Every SDL event (`gamepad`: the one opened, or nullptr): with auto, a key press or a pad's button, stick or
    // trigger selects that device's style.
    void OnEvent(const SDL_Event& event, SDL_Gamepad* gamepad);
    ::glyphs::Style Current();
    bool Drawn(); // false while the game's own pictures are shown

    // Bumped on each change of style: a texture cache keeps a listed atlas only for the generation it was drawn for.
    uint32_t Generation();
    // A texture of this size may be a listed atlas (the decoders hash only those).
    bool Candidate(uint32_t width, uint32_t height);
    uint64_t Hash(const uint8_t* encoded, size_t size);
    // XXH3 of the decoded rows that hold the cells, from the first one's top to the last one's bottom.
    uint64_t RowsHash(std::span<const ::glyphs::Cell> cells, uint32_t width, uint32_t height, const uint8_t* rgba);
    // After a decode: when `hash` is a listed atlas and a style is drawn, its cells in `rgba` (R, G, B, A bytes) are
    // redrawn for the current style. True when it changed the pixels.
    bool Redraw(uint64_t hash, uint32_t width, uint32_t height, uint8_t* rgba);
    // The same on a copy `Larger` times as wide and high, for a console whose pictures are a few pixels wide. Empty when
    // there is nothing to redraw.
    inline constexpr uint32_t Larger = 4;
    std::vector<uint32_t> RedrawLarger(uint64_t hash, uint32_t width, uint32_t height, std::span<const uint32_t> rgba);
}
