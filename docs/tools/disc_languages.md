# Languages from another edition's disc

> **Purpose:** how `Arkeyan-Builder --languages` gives a game the languages of another edition of it, and how the game reads them · **Status:** current (2026-12-29) · **Tags:** [Alchemy] [SSA] [V]

Spyro's Adventure came out on the Wii U in Japan alone, in Japanese. The Wii edition is the same game on the same engine, with other
languages on its disc. A player who owns both gives the Wii disc once: the builder reads its texts, voices, movie sound and letters, and writes
what the Wii U edition needs beside the game. Neither the game's files nor the disc change. **Nothing of either disc is in the kit or in git**:
the kit has the code and `config/<game>/languages.json`, which holds names of files and texts, and a few messages written for this project.

    Arkeyan-Builder --iso <game> --out <game folder> [--kit <kit>] --languages <disc>    # after the build
    Arkeyan-Builder --iso <game> [--kit <kit>] [--jobs N] --languages <disc>|off         # the step alone; off removes them

A disc of another game, or of another console, is refused before the build starts. In an install, a failure of the step itself is
a warning: the game is there, in its own language. The step takes two to three minutes on sixteen threads and 1.1 GB for the European disc's six languages
(Dutch, English, French, German, Italian, Spanish: 15639 texts, 2102 spoken lines and 23 movies each) [V].

## The files: layers
`<game files>/languages/` (`datadir::GameFiles`) holds, each written by `disc::LayerWriter` (`runtime/disc/layer.h`):

| File | Holds |
|---|---|
| `base.layer` | what every added language needs, under the others |
| `text-<code>.layer` | one language's texts, letters and title picture |
| `voice-<code>.layer` | one language's spoken lines and the movies' sound |
| `names.json` | the levels' and awards' names in each language, for the launcher |

A layer is a list of game files with parts of them replaced, moved or added. The game goes on opening its own Japanese files; the reader
(`DiscFileSystem::AddLayer`, `runtime/vfs.h`) answers with the layers' bytes where there are some. So nothing in the game is
hooked for this, and with no layer, or with Japanese chosen, it reads its files as before. The folder is written as `languages.new`, the one it replaces leaves as `languages.old`, and it is renamed
once whole. `disc::LanguagesVersion` is in each file: another version's are not used, and the next install makes them again.

`[<game>] language=` and `voice_language=` choose the layers at the start (`disc::LayLanguages`); an empty voice is the text's.

## What the step does (`tools/arkeyan-builder/language_layers.cpp`)
- **Texts**: every archive has a `<LANGUAGE>.pak` with its texts by name. Each Japanese text gets the other language's of the same name. `same` in
  the recipe pairs the few that have another name; `messages` has those only the Wii U shows (the GamePad, the saves), written by us in each language.
  A text found nowhere stays Japanese and is in the step's notes.
- **Voices**: every sound of the game kept in a `japanese/` folder, wherever that folder is (levels, narrators, each character's own lines), gets the other
  disc's of the same path. The same ADPCM on both consoles, in an FSB4 bank on the Wii and FSB5 on the Wii U (`Fsb5From4`): the header is rewritten, the
  samples are copied. The lengths the scripts wait for are the other language's.
- **Movies**: each keeps its Wii U picture and gets the language's sound track.
- **Letters**: the Japanese font has no accents. The other edition's font takes its place, but for the buttons' pictures (`font.signs`): they stay where they
  are, whole rows of them, since the game knows the font by these rows to draw the buttons of the pad in use (`Atlas::rows` in
  `runtime/host/atlas_glyphs.h`). The kana go. A few texts name a button of the other console: they get the sign the game's own text has.
- **Names** (`names.json`, for the launcher): the levels' and the awards' names in each language, read through the layers just written. Discord and
  the achievements page use them.
- **Title**: the Japanese line under the logo is cleared (`title.clear`, rows of the picture).

## Limits
- A nickname typed in kana shows blank while the texts are in another language; it is not lost.
- With the voices of one language and the texts of another, a line's text can last longer or shorter than its voice.
- The sound is the disc's own. The voices are as good as the Japanese ones (24 kHz, the same ADPCM; in French 0.8 dB lower, the
  median of the 2201 lines), the movies' less: 32 kHz at about 115 kbit/s, for 48 kHz at about 190.
- The F3 menu has no Japanese: with Japanese chosen it is in English.
- Tried with the European disc alone [V]. Another region's Wii disc has the same ID start (`SSP`) and should give its own languages [?].

## Tests
`ArkeyanLanguageLayersTest`: made-up archives, sounds, a movie, a font and damaged discs, no game data. The formats (IGA 4 and IGZ 5) are in
`ArkeyanArtTest` and [game_art.md](../runtime/host/game_art.md). The launcher's side is in its own `docs/install.md`.
