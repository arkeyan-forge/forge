# Each game's pictures from the player's disc: the provider and the rule

> **Purpose:** how are each game's logo, background, title icon, toy portraits and toy artworks read from the player's disc and cached? · **Status:** current (2026-12-23) · **Tags:** [Xbox] [Lux] [Alchemy] [SSA] [Giants] [SwapForce] [SuperChargers] [Android]

The game's own logo, background, title icon and toy portraits, read from the player's disc and cached in the game's
data folder, for the in-game Toy Box and for Arkeyan Launcher (game page, sidebar, Home, collection). One flow for every
game; what differs per game is one row of a table. **Nothing is shipped or downloaded**: the pictures exist only on the
player's machine, decoded from their own disc. [Xbox] for the texture decoding, [Lux] / [Alchemy] for the containers,
[SSA] / [Giants] for where each picture is.

## The code (`runtime/host/art/`, shared with Arkeyan Launcher)

| File | What |
|---|---|
| `xenos_texture.{h,cpp}` | [Xbox] Xenos texture bytes to RGBA: DXT1, DXT3, DXT5, A8R8G8B8, 8-bit; tiled (Xenia's `Tiled2D`, BSD) or linear (256-byte rows); 8-in-16 / 8-in-32 byte order; `FlipVertically`. [3DS] `DecodeCtrTexture`: the 3DS GPU's 14 formats by number (ETC1 and ETC1A4 through `etc1.h`), 8x8 tiles in Morton order. No runtime dependency. |
| `lux_images.{h,cpp}` | [Lux] the `strm` files (zlib) and their APKF texture packages, read by the GPU fetch constant each package carries (was `host/figures/figure_portraits.cpp`); `ForEachPackage` gives every texture package of any stream, a level's too, undecoded (Arkeyan-Builder's HD textures, [hd_textures.md](../../tools/hd_textures.md)). |
| `alchemy_archive.{h,cpp}` | [Alchemy] **one versioned reader**: IGA archives (entries, name table, chunked LZMA; also used by Arkeyan-Builder for Giants' shaders) and IGZ files (object tables, `igImage2`, format hashes), each version a row of a table (below). Formats: [games/giants/giants/docs/art.md](https://github.com/arkeyan-forge/giants/blob/main/giants/docs/art.md). |
| `unity_assets.{h,cpp}` | [Unity] a Unity 4 game's Android data (Cloud Patrol): the zip (stored or deflated members), the serialized files (format 9, either byte order, `.splitN` parts joined), a texture by name (RGBA4444, ARGB4444, RGB24, RGBA32, ETC1, PVRTC 4bpp) and a sound clip by name. `ArkeyanUnityAssetsTest`: synthetic files; with `CLOUDPATROL_OBB`, the game's own. |
| `pkz.{h,cpp}` | [Wii] a texture of a Goliath `.pkz` package by name (`PkzPicture`): its size and format from the package's index, CMPR colour and an I8 alpha through the GX decoder `wii/gx_texture.h`. [3DS] Racing 3DS's packages: stored in zlib pieces (magic `B0B1BEBA`, 0x8000-byte pieces, each a stream cut with no last block, a table of each piece's unpacked end), then the same chunks little-endian (a chunk's size at +8), the description `{u16 width, u16 height, u8 levels, u8 format}`, the pixels in the 3DS GPU's layout, rows bottom first. |
| `ctr_disc.h` | [3DS] `art::ReadFrom(const disc::CtrTitle&)`: a 3DS dump's RomFS by path from its root, any case, and its ExeFS icon as `exefs/icon`, as the readers read a disc. |
| `game_art.{h,cpp}` | The provider: `art::Extract(game, disc, titleIconPng, parts)`, `art::ReadLogo` (the logo alone, uncached: Arkeyan-Builder's icon), `art::WriteScenes` (the scenes into a given folder, uncached: a Wii game's, for the launcher), the cache folders, and the interpreter of the per-game manifests. |
| `games/*/<id>/art.json` | **The manifest**: where the game keeps its logo, background and portraits (names only, no game data), built in (`common/cmake/join_json.cmake` + `embed_file.cmake`; Arkeyan Launcher gets them as resources/games/(id)/art.json). |
| `art_test.cpp` | `ArkeyanArtTest`: every reader on synthetic fixtures; with `SSA_ISO` / `GIANTS_ISO`, the whole extraction of each disc. |

A malformed disc fails cleanly, never ends the launcher: file sizes from the disc's directory are checked (512 MB at most)
before anything is allocated, an IGA entry's offset and size must fit the archive (a compressed entry gives at most 32 KB
per chunk it can hold), `lux::Inflate` stops at 512 MB of output, and `Extract`, `ExtractScenes`, `WriteScenes` and `ReadLogo` catch
what is left (`std::bad_alloc`), log `[art] <game>: ... not read` and return nothing. `ArkeyanArtTest` checks crafted archives,
streams and a disc claiming 1 TB files.

The game's main menu theme comes from the same disc at the same moment, decoded by the kit's Arkeyan-Builder: [game_music.md](game_music.md).

`tools/sync_launcher.sh` copies the readers to Arkeyan Launcher's `src/shared/art/`, and the manifests, and `host/dir_list.h`
(`ListDirectory(folder, error)`: the entries of one folder, never throwing: a range-for over `directory_iterator(path, error)` checks
the error only when the iterator is built, and `operator++` throws when a later read fails, a folder the system refuses to list or
one that vanishes mid-walk; that crashed Arkeyan Launcher 0.4.1 at start on macOS). Walks of shared code use it, or `increment(error)`.

## The versions of the Alchemy formats

| Format | Version | Games | Status |
|---|---|---|---|
| IGA | 4 | Spyro's Adventure, Wii; the four 3DS Alchemy games | [V] every archive of its disc and of the Spyro's Adventure, Giants, Swap Force and Trap Team 3DS dumps (2026-12-25): little-endian, v8 with a header 4 bytes shorter (0x30), 12-byte entries `{offset, size, mode}`, name table at 0x18 / size 0x1C, chunks 0x800-aligned with **big-endian** u16 sizes, every compressed one LZMA whatever the mode says (**1** on the Wii) |
| IGA | 8 | Giants | [V] every archive of its disc: header 0x34, entry count at 0x0C, name table at 0x1C (u32) / size 0x20, entries `{offset, size, mode}`, mode `0xFFFFFFFF` stored, top 4 bits 2 = chunked LZMA |
| IGA | 10 | Swap Force | [V] every archive of its disc: **big-endian** (magic reads `\x1aAGI`), header 0x38, name table at 0x2C / size 0x30, 16-byte entries `{?, offset, size, mode}`, chunks 0x800-aligned, their u16 sizes still little-endian ([its art.md](https://github.com/arkeyan-forge/swap-force/blob/main/swapforce/docs/art.md#formats-alchemy-swapforce-v)); replaced the little-endian v10 row of public descriptions on 2026-10-27 |
| IGA | 10 | Battlegrounds | [V] its Android data file and the archives in it: **little-endian**, v11's header and entries, chunks 0x20-aligned |
| IGA | 11 | Trap Team | [V] all 1916 archives (.arc and .bld) of its disc open, and all 48132 entries unpack to their size (2026-10-30; each starts `IGZ\x01` or `FSB5`): **little-endian**, header 0x38, table size at 8 (20 bytes per entry, more when it holds the chunk table), name table at 0x28 (u64) / size 0x30, 16-byte entries `{offset, ?, size, mode}`, chunks 0x100-aligned, mode `0xFFFFFFFF` stored or `0x2000000n` chunked LZMA as in v8. The second word is no size or offset we use (multiples of 0x100, or `0xFFFFFF00`) [?]; the mode's low bits, the header words at 0x10 and 0x14 and the table of u16 chunk offsets after the entries (bit 15 set, in 0x100 units) are not used [?]; only LZMA is decoded, which is all the disc has |
| IGA | 11 | SuperChargers | [V] its archives open (2026-11-04: `shaders_xenon.pak` 105 entries, the UI and collection archives): **big-endian** (magic `\x1aAGI`), header 0x38, the name table's 64-bit position **high word first** at 0x28, size at 0x30, Swap Force's 16-byte entries `{?, offset, size, mode}`, chunks 0x800-aligned; entry names are build paths with `/` (`IgaArchive::Find` takes either separator) |
| IGA | 11 | Imaginators | [V] 4959 of its 4995 `.pak` archives open (2026-11-05), and 130157 of 130158 IGZ entries unpack: SuperChargers' layout, but most entries (the level textures among them) have the mode's top 4 bits **1 = raw deflate**: chunks `[u16 n][n bytes of deflate]` giving 0x8000 bytes each, the next chunk at a multiple of 16 after the last, though sometimes one or two 16-byte steps later; the reader takes the first of those whose deflate gives the next chunk's size exactly (the rule behind the extra steps is not known [?]). `lux::InflateRaw` decodes them |
| IGZ | 5 | Spyro's Adventure, Wii | [V] every archive of its disc: v6 with a shorter `igImage2`, a memory handle's kind in its top 8 bits |
| IGZ | 6 | Giants | [V] sections `{offset, size, alignment, id}`, section 0 with its own header, numbered fixups (0 types, 2 external ids, 5 objects, 0xA handles), pointer pool in the top 8 bits |
| IGZ | 5 | the 3DS Alchemy games | [V] Giants 3DS's 1413 IGZ files, about 9100 pictures (2026-12-25): the Wii's v5 but **little-endian** and with v6's `igImage2` (the byte order tells the two apart), a memory handle's size in its low 24 bits (v6: 28); the pictures in the 3DS GPU's formats, by hash: `749219C2` ETC1, `EFA06A13` ETC1A4, `50FB8068` RGB8, `B75CBA0D` RGBA8, `A207E0D6` RGBA4 (from each picture's bytes per texel and mip levels), rows bottom first as the GPU reads them, so the right way up, unlike the consoles' |
| IGZ | 7 | Swap Force | [V] every picture ArkeyanArtTest reads from its disc (2026-10-27): sections at **0x14** `{?, offset, size, alignment}`, tagged fixups `{tag, count, length, data start}` with the tags **stored byte-swapped** (`TMET` reads `TEMT`), pool in the top 5 bits, memory handles in `TMHN` `{kind<<24 \| size, pool<<27 \| offset}`, `igImage2` as v6 (width/height +0x30, format +0x3C, handle +0x48) but its name (+0x08) an index in the strings (`TSTR`); a material names its texture in `TDEP` ([its art.md](https://github.com/arkeyan-forge/swap-force/blob/main/swapforce/docs/art.md#formats-alchemy-swapforce-v)) |
| IGZ | 7 | Battlegrounds | [V] **little-endian** (magic `\x01ZGI`), Swap Force's layout; a picture's width is the low half of its size word; plain rows: `47257313` R8G8B8A8, `1C628066` R8G8B8, `A2095DF0` ETC1 |
| IGZ | 8 | Trap Team | [V] its pictures and shaders (2026-10-30): the layout of v7 (sections at 0x14, tags stored byte-swapped, `TMHN` handles, `igImage2` as v6) with one difference: **every name in the types and strings records is padded to 2 bytes**; a file may have no `TSTR` at all: a picture's name is then empty and the archive entry's source path names it (`level.bld` has none) (a reader that steps `length + 1` reads an empty name between two, and every class index is off by one). All 61 streamed trap pictures, the 288 toy portraits and the 92 villain pictures decode ([its art.md](https://github.com/arkeyan-forge/trap-team/blob/main/trapteam/docs/art.md)); the objects of the big `level.bld` entries (7374 in the collection screen) decode with the right class names, their pictures carry no name [?] |
| IGZ | 9 | SuperChargers | [V] its shaders and pictures (2026-11-04): Trap Team's v8 layout (sections at 0x14, tags stored byte-swapped, `TMHN`, types padded to 2 bytes) with three changes: a packed object distance is the distance itself (v6-v8: minus 4), igImage2's size, format and handle are 4 bytes later (+0x34, +0x40, +0x4C), the dependencies' strings are not padded. The public descriptions' v9 (tags not swapped, sections at 0x10, `RHND`) is not what this disc holds |

`IgaVersions()` / `IgzVersions()` list them with `verified`; `Version()` / `Verified()` tell which one a file is; a
version not in the tables is refused, not guessed. Each version reads a synthetic fixture built from its row in
`ArkeyanArtTest` (that checks the reader follows the table, not that the table matches a real disc). To confirm a [?] row:
open one archive of that game's disc and compare.

## The manifests

```json
{ "format": 1, "game": "giants", "engine": "alchemy",
  "logo": { "archive": "level/Title.bld", "entry": "level.bld", "picture": "giantslogo/rig/textures/spritelogo.png",
            "compose": "sprite_sheet_logo", "plate": "giantslogo/rig/textures/title_giants_3d.png" },
  "background": { "archive": "permanent/global.arc", "entry": "ui_levelfullscreen/mainmenu.png" },
  "portraits": { "archive": "misc/UI_Collection_Champions.bld", "entry": "level.bld", "folder": "/collections/sky2/portraits/" },
  "artworks": { "archive": "misc/PvP_MainControl.arc", "folder": "/ui_pvp_sprites/" } }
```
Swap Force's ([games/swap-force/swapforce/art.json](https://github.com/arkeyan-forge/swap-force/blob/main/swapforce/art.json)) reads its portraits and artworks through
material instances instead (`"materials": [{archive, folder, ending}]`, below).
- A picture is `{stream, picture}` [Lux] (a `strm` file of UI images, the picture's name) or `{archive, entry, picture}`
  [Alchemy: the IGA file, a fragment of the IGZ entry's name, the end of the picture's source path; no `picture`: the
  entry's first]. `compose` names a composition step coded once ("sprite_sheet_logo": Giants' logo sheet, below);
  `plate` is the second picture it uses. `size` is `[width, height]`: what the picture is drawn at, when its texture has
  other proportions (Lost Islands keeps a square logo and draws it twice as wide).
- Portraits: [Lux] `stream`, `pictures` (patterns, `{name}` = the catalogue's internal `names`, lower case) and
  `images: true` (the catalogue's `images`); [Alchemy] every square picture of the entry under `folder`, its subfolders
  included, named as on the disc, done when every catalogue `portraits` file is there; or [Alchemy] (IGZ v7) `materials`: a list of
  `{archive, folder, ending}`, every entry of `archive` whose name starts with `folder` (and ends with `ending`) is a
  material instance that names its texture (`TDEP`: `textures:/<name>.igz`, the entry `textures\<name>.igz` of the
  same archive); the texture's picture is written as `<material>.png` (Swap Force: `collection_zook_normal.png`, the
  name its toy data gives).
- [Alchemy] `streams` (portraits): a list of `{archive, folder}`: every entry of `archive` whose name has `folder` then `.png` is one picture
  (its own IGZ), written under the last part of that path (`<portraits>/216_12291.png`). Trap Team's: the collection screen's toys
  (`<type>_<variant>_<name>`, year folders), its traps and the villain vault's two pictures per villain.
- Upgrades (not pictures; the same manifest, read by `host/art/game_text.cpp` into `<data>/<Game>/upgrades.json`):
  [Lux] `{stream, text, languages}` (`global.str`'s records, `text/{language}/global.lxb`); [Alchemy] Giants and Trap
  Team `{costs: {archive, set}, macros, languages, archives: {"<toy type>": "character/<model>.bld"}}`, Swap Force and
  later `{reader: "igx" | "igz", keeps_other_path, archives: {"<toy type>": "archives/<model>.pak"}}`.
  [collection.md](collection.md#upgrades).
- `awards` (names, for the achievements of a Wii U game): `{archive, entry, languages, titles}`, `titles` the start of the
  text keys that name them, `Accolade_Title_(01)_Captain`: the number plus one is the achievement's, the rest its
  English name when the disc has none (SSA Wii U). SuperChargers' Wii U edition names its awards' data instead.
- Artworks [Alchemy]: every entry of `archive` under `folder` is one picture (a streamed texture: its own IGZ),
  written as `<portraits>/artworks/<name>.png`, `<name>` from the entry's path (`ui_pvp_sprites/eruptorseries2.png/0x....igz`);
  or `materials` as for the portraits (the swappers' halves of Swap Force, whose catalogue has `halves` alone); done when every
  catalogue `artworks` and `halves` file is there (so a cache made before the halves is completed at the next disc check).
- `icons` (2026-11-20): the cards' corner icons, `{"<key>": picture}` with a picture as for the logo (`{stream, picture}`
  [Lux]; `{archive, entry, picture}` [Alchemy], `picture` the end of the source path, else the entry's first). Keys:
  `element_<element id>`; the type slot's `swap_<movement>` (the catalogue's `swap_type`), `class_<battle class>` (a
  Sensei's `battle_class`, a made creation crystal's), `ride_<land|sea|sky>` (a vehicle's or a SuperCharger's `ride`),
  `type_trapmaster`, `type_giant`, `type_mini`. The category is also written as text (`CategoryTitle`: `Giant · Level
  15`). `"tint"`: `white` draws the shape in white (Giants' pet mask), `glyph` keeps the light glyph of a dark badge alone,
  in white (Imaginators' class icons: about 70 % of each badge is near black, the glyph near white; the badge's lit rim,
  past 0.63 of the half-size, and the frame's grey highlights inside it, from 0.45 out with a chroma under 96, are left
  out), `element` gives a grey mask its element's colour (Giants' element icons: one grey picture the game
  colours per element), `black` draws the shape in black, alpha kept. `"under": {archive, entry}`: a plate the picture
  is drawn on, scaled to its size (Swap Force's movement symbols on the swap-zone HUD's yellow hexagon,
  `juicestandard_turbo_hud_bg` of `archives/juicedomain_permanent.pak`). Written as `<portraits>/icons/<key>.png`; `collection::ElementIconPath` /
  `TypeIconPath` take the viewed game's, else the newest game's that has one. Arkeyan-Builder reads them when it builds
  a game, the Toy Box when it first opens (and looks again once a second for a missing one).
  Each disc's: SSA's eight `elementicon*` and `elementiconpet` (`uigameimage.str`); Giants' `elementalicons/<element>_64.png`
  and `pet_64.png` (`permanent/global.bld`) and the Giant gates' badge `icon_giant.png` (only in level archives:
  `level/level_200.bld`); Swap Force's `juicestandard_dn_<element>_10` and the swap-zone HUD's eight movement icons
  `juicestandard_turbo_hud_<type>_*` (`archives/permanent.pak`); SuperChargers' `ElementalIcons!DN_<Element>`
  (`permanent.pak`) and the collection's ride set `CharactersCollection_Vehicle{Land,Swim,Flight}`
  (`juicedomain_permanent.pak`); Imaginators' `MenuComponents!ElementIcon_<Element>` and `ClassIcon_<X>`
  (`juicedomain_permanent.pak`), the classes paired by the game's own `CCYOSCharClassMaterialTable`
  (`ui/CharacterBar.igz`, keys 1-10 = Sword, Archer, Pistol, Thrown, Fist, Club, Mage, Blades, Doubler, Bazooka; 11
  Kaos', with `ElementIcon_Kaos` for his element), which agrees with `LooseData/CYOSClassDataList.igz` [V]. Not used:
  Imaginators' `ClassIcon_Sensei` (a Sensei shows its class); no disc has a SuperCharger mark (names searched,
  2026-11-20).
  **Trap Team**: its pictures in `.bld` archives carry no name (the `igImage2` objects' names live elsewhere in the
  IGZ), so an icon there is given by its texture's pack hash (`"hash"`, the name the texture dump gives it:
  [texture_packs.md](../gpu/texture_packs.md)) and `"crop": [x, y, width, height]` measured on that dump (its rows run
  bottom-up from `DecodePicture`'s, so the cut is taken from the other end and stays the dump's way up), cut to a disc
  of its larger side: `art::ExtractHashedIcons`, which
  only Arkeyan-Builder runs (it hashes with the HD step's `hdtex::SourceOf`); `Extract` leaves these. The Trap Masters'
  T (`type_trapmaster`): Jawbreaker's back plate, texture `6f4b30cc7a1007e1` (1024x1024) of
  `character/470_tech_bruteforce.bld`, cut at 311, 764, 64x55 (measured on the dump, 2026-11-20). Its element icons
  (`elementalIcons/<element>_64.png` in `permanent/global.bld`) are not read yet: a hash each would do; meanwhile Trap
  Team's cards use another installed game's, else the element's colour.
- `hats` (2026-11-28) [Alchemy]: the hats' icons, `{"materials": [{archive, folder}]}` as the portraits' materials,
  written as `<portraits>/hats/<material>.png` (lower case, the name the catalogue's `hat_icons` gives each hat) and found
  by `collection::HatIconPath` in the newest game's folder that has the hat's. Done when every hat of the game's catalogue
  `hats` has its file. Swap Force's 147 (`archives/collectibleicons.pak`, `materialinstances\haticon_*`, 160 px) and
  SuperChargers' 266 (`archives/collectibletrackericons.pak`), the same material names; Giants and Trap Team keep theirs in
  unnamed `.bld` pictures and Imaginators' disc has 3: those games show the other discs' icons, else the names alone.
  Arkeyan-Builder reads them when it builds a game (with the cards' icons), the Toy Box when it first opens.
- `UpgradeIcons` (2026-12-18): the upgrades' pictures `upgrades.json` names (`"icon"`, and the creation
  crystals' `"crystal_classes"` and `"crystal_elements"`: collection.md "Upgrades"), after part `Upgrades`. The material
  file `<file>.igz` is an entry of `archives/<file>.pak` (Swap Force's `eruptor_abilityupgrades.pak`), else of the
  archive named after the longest start of its name cut at a `_` (Imaginators' shared
  `archives/cyos_primarypowersupgrade.pak`), its texture another (`MaterialTextures`): the root list and the name list hold the
  materials in the same order and each material's texture object follows it in the file. v7 (Swap Force): an
  `igTextureAttr2` whose word 15 indexes the EXID pairs, the second word the engine's name hash (FNV-1a of the lower-case
  name) of a `textures:/` dependency; v9 (SuperChargers, Imaginators): an `igGraphicsTexture` whose word 4 indexes the
  EXNM pairs with the top bit, the first word the texture's name. Landscape pictures, about 1.4:1 (Swap Force 368x256,
  the later games 248x172). 996, 1769 and 2251 pictures (Imaginators' 110 crystal ones included); a few materials are
  missing on the discs (Hex's Upgrade4, Prism Break's first skills...): those upgrades keep their text alone. Giants and
  Trap Team: the pose `<texture>` of `character/<archive>.arc` (512x360), 612 and 1378 pictures. SSA [Lux]: the
  texture of `models/characters/minionsmonsters/<stream>.str` (`"picture_stream"`), found by its package since a
  character stream nests its records as a level's does (256x256), 352 pictures. A `read` file (`version=`) marks the
  folder done.
- Dashboard art (2026-11-05): every disc has at its root `nxeart`, an STFS package (`art/stfs.h`) holding the dashboard's
  1920x1080 backdrop `nxebg.jpg` and its tile `nxeslot.jpg`. A picture `{package, file}` reads one of them (JPEG or PNG, stb);
  `scenes` groups take `{package, names}` too. SuperChargers' clouds and Imaginators' night sky come from there (both discs) [V].
- Wii `.pkz` (2026-12-04): SuperChargers Racing (Goliath engine) keeps its menus' textures in `files/Data/*.pkz`, a tree
  of chunks (type, version, flags, size) where each resource carries its name. A picture `{pkz, picture}` names the
  package and the texture; a scene group `{pkz, names}` the textures of one package. Racing's logo is
  `ICON_GameTitle_DA` in `FrontScreen.pkz` (512x256, CMPR then an I8 alpha: transparent around it); its scenes are its
  21 races' loading screens, `MENU_LoadingRace_<race>_D` in `Common.pkz` (640x480, the Wii's own size), and it has no
  background (`games/racing/racing/art.json`) [V]. Arkeyan Launcher (0.10.0) reads them from the RVZ itself at the disc
  check; the builder's `--logo` and `--scenes` remain ([arkeyan-builder.md](../../tools/arkeyan-builder.md)), and its
  icon is fitted from that logo, as an Xbox game's.
  Not used: the channel banner (`opening.bnr`, the logo on a sky) and the front screen's own backdrop.
  Portraits (2026-12-09): `"portraits": {"pkz"}`, the textures the catalogue's `portraits` names for the game, read in
  one pass (`art::PkzPictures`) and written under their disc names. Racing's `FrontScreen.pkz` holds 647
  `ICON_Portrait_<name>[_<deco>][_Large]_DA` (64 or 128 px, `_Large` 256 or 512 px; vehicles `Vehicle_<model>`, 64 px);
  the catalogue maps 342 to a toy or variant, the `_Large` one when there is one. A vehicle model the name does not
  settle is the element's other SuperChargers vehicle (two per element). The SuperChargers have code names (`InkGirl` Splat, `Nitro` Spitfire,
  `Peacock` Stormblade); those and a few decos were matched on the pictures. Dark Spyro is `Spyro_Large_DArk_Large_DA`. Figures Racing has no picture of keep their
  name alone in the Toy Box [V].
- More compositions: `light_on_black` (a logo drawn opaque on black made transparent, `art::LightOnBlack`) and `feather`
  (a picture fading out from an ellipse to its edges, `art::Feather`: Imaginators' dashboard tile over its own sky);
  `without_glow` (`art::WithoutGlow`: Battlegrounds' logo without the white glow painted around it); `title_cut`
  (`art::TitleCut`: Imaginators' title screen logo cut along its letters and their 3D sides, with an even white outline in
  place of the burst of light); `opaque` (a picture whose alpha is not a mask: Imaginators on Wii U); `without_backdrop` (`art::WithoutBackdrop`: a 3DS title model's logo on a flat white or
  black backdrop, the backdrop joined to the edges made transparent).
- A `scenes` group with `archive` and `entry` [Alchemy] takes its `names` as pictures of that entry (the ends of their
  source paths), as a logo is read; a group's `crop` cuts each of its scenes (Trap Team 3DS: one loading screen per
  archive, 320x240 in a 512x256 texture).
- `crop`: `[x, y, width, height]` of the picture as decoded (a 3DS loading screen's 400x240 top screen in its 512x256
  texture).
- Portraits `"by_type": true` [3DS] (`TypedPortraits`): each plain toy's portrait written as `<type>.png`, whatever
  the disc names it (a toy is found by its display name, a game's internal name or its plain portrait's name, letters
  and digits only): `pkz` (Racing), `archives` (Swap Force, Trap Team: `character/<type>_<name>.bld`, the shortest name
  of a type, its shortest picture under `folder`) or `archive` + `entry` (Spyro's Adventure, Giants: the toy's name
  between `folder` and `ending`). Square textures, cut to what they show; a swapper's half is a 256x128 strip (tops in
  `character/2xxx_*.bld`, bottoms in `half_archives`, `section/1xxx_*.bld`), put uncut where it sits in the 256x256
  square, the bottom 40 rows higher than half-way (its strip starts with an empty margin of 16 to 29 rows the top
  covers), so that any top and bottom join (`JoinHalves`). A whole swapper's picture (Racing's) is no half: dropped.
- `title_icon` [3DS]: the SMDH file whose large icon (48x48, RGB565 at 0x24C0) is written as `title_icon.png`
  (`"exefs/icon"`: the dump's own, `ctr_disc.h`); the launcher shows it on the game's card.
- `levels` (`art::LevelNames`, `art::Parts::LevelNames`): where a game's level names are, written to
  `<data>/<Game>/levels.json`. Only Arkeyan Launcher's `art.json` files have this part yet; the code is the same in both.
- [V] the manifests give the same 210 files as the per-game code they replaced, byte for byte (both discs, 2026-10-26). The disc is read through
`art::Disc` (two callbacks: a file's size, a range of it): the runtime's and Arkeyan Launcher's `DiscFileSystem` both fit
(`art::ReadFrom(disc)`), so the files need neither's headers.

## What each game gives

| Game | Logo | Background | Portraits (`<data>/<Game>/portraits/`) |
|---|---|---|---|
| SSA [Lux] | `uiimage.str`: `skylanderslogo` (1024x512, DXT5) | `uiimage.str`: `fullscreen_000` (512x512, the painted Skylands sky) | `uigameimage.str`: `toy_<name>_hud.png` (128 px), `<name>_vs.png` (512 px) of the catalogue's `names`, its `images` (items, 64 px) and `kind_pictures` (3 family icons, 128 px): 81 files |
| Giants [Alchemy] | composed from `level/Title.bld`'s sprite sheet: arch, word, 8 medallions, TM, on a rebuilt dark blue plate (1033x541) | `permanent/global.arc`: `ui_levelfullscreen/mainmenu.png` (1600x960) | `misc/UI_Collection_Champions.bld`: `<name>.png` (256 px, the collection screen's): 123 files; artworks: `misc/PvP_MainControl.arc`: `artworks/<name>.png` (the versus screen's, about 1000x960, not square): 99 files |
| Swap Force [Alchemy] | `archives/defaultloadscreen.pak`: `juicestandard_title_00` (872x400, 32-bit lossless: the full title logo, `ui\Loading\Title.tga`; the DXT5 copy `_10` and every other logo on the disc are the same size) | `archives/juicedomain_frontend.pak`: `juicestandard_mainmenu_background_10` (1280x720, the main menu's sky) | `archives/toycollectionimages.pak`: the collection icons `collection_<toy>_<deco>.png` (192 px) and the UFO Hat's icon (`collectibleicons.pak`, 160 px): 209 files; artworks: the swappers' halves alone (`characterillustrations.pak`: `artworks/<toy>{body,top,legs}_wii_material.png`, 256, 512 or 1024 px frames, on transparency: 51 files) |

| Trap Team [Alchemy] | `permanent/global.arc`: `ui_sky4/titlelogo/titlelogo_001.png` (683x341, DXT5, on transparency: the title logo) | the same archive: `ui_sky4/screens/loadingscreen/textures/levelload_313.png` (1280x720, the title's loading picture) | `misc/UI_Collection_Champions.arc` (288 toys of the four games, 128 px, `<type>_<variant>_<name>.png`: the variant id a figure carries), `misc/ui_collection_traps.arc` (60 traps, `<type>_<variant>.png`), `misc/ui_villainvault_stream.arc` (46 villains, `<id>_villaincaptured.png` and `<id>_villainescaped.png`, 171 px): 441 files (345 toys and traps, 92 villains, the trap screen's two backgrounds), no artworks |

| The 3DS games (`ssa_3ds`, `giants_3ds`, `swapforce_3ds`, `trapteam_3ds` [Alchemy], `racing_3ds` [Goliath]) | the title model's texture, its backdrop removed (`level/Title.bld`: `skylanders_logo_fc`, `skylanders2_logo_fc`, `skylanders3_logo`; Trap Team's `skylanders4_logofull` in `permanent/bootstrap.bld` has its own alpha; Racing's `ICON_GameTitle_DA` in `Data/FrontScreen.pkz`) | `permanent/bootstrap.bld`'s top-screen loading sky, cropped to 400x240 (none for Racing) | by toy type (above): Spyro's Adventure 32 (`level/_3ds_HUB.bld`, the character viewer's `skylander_<name>_have`), Giants 44 (`level/_3ds_HUB_02.bld`), Swap Force 68 and Trap Team 120 (`portrait_<name>` of each `character/` archive), Racing 167 (`ICON_Portrait_*`, the Wii catalogue's names); `title_icon.png` from the dump's SMDH; scenes: Trap Team's 38 level loading screens (`loading_screen/LoadingScreens_*.bld`, the two showing a character left out), Racing's 21 race loading screens (`Data/Common.pkz`, `MENU_LoadingRace_*_D[3DS]`) |

Each: `title_icon.png` is the dashboard icon of `default.xex` (its XDBF resource), written when the caller passes it
(Arkeyan Launcher does; the game doesn't need it). Details and formats: [figures.md](figures.md) (SSA's UI image records),
[games/giants/giants/docs/art.md](https://github.com/arkeyan-forge/giants/blob/main/giants/docs/art.md) (Giants), [games/swap-force/swapforce/docs/art.md](https://github.com/arkeyan-forge/swap-force/blob/main/swapforce/docs/art.md) (Swap Force).

## Unity: Cloud Patrol
A manifest part with `"unity"` names a serialized file in the game's OBB and `"picture"` a texture (class 28) in it:
- Logo: `assets/bin/Data/714689294234e448f8a78cd61409f04c`, `SkylandersLogo_Green_Med`: 1024x1024 PVRTC 4bpp, stored
  square and drawn at 2:1 (`"size": [1024, 512]`), the shape the game shows it in.
- Background: `assets/bin/Data/sharedassets76.assets`, `Sky-Cloudy` (1024x512).
- The title theme is in the same file: [game_music.md](game_music.md).

A texture's fields after its name: width, height, complete size, format, flags, 8 ints (image count, dimension,
sampler, lightmap format, colour space), the data size, the data; rows bottom first. PVRTC 4bpp: 8-byte blocks in
Morton order (y bits on the even positions), modulation word then colour word, colours blended between the four nearest
block centres. [V] both pictures decode equal (within 1) to an independent decoder's, checked by eye (2026-12-23).

## The cache

```
<data>/<Game>/launcher-cache/      logo.png, background.png, title_icon.png, manifest.ini (version=, what was found)
<data>/<Game>/portraits/           the toys' pictures, named as on the disc
<data>/<Game>/portraits/artworks/  the large ones (Giants), named as on the disc
<data>/<Game>/portraits/icons/     the cards' element and type icons, <key>.png
<data>/<Game>/portraits/hats/      the hats' icons, <material>.png (catalogue "hat_icons")
<data>/<Game>/portraits/upgrades/  the upgrades' pictures, <file>.<material>.png in lower case (upgrades.json "icon")
```
- `<data>` is the shared data folder (`datadir.h`, `ARKEYAN_DATA` for tests); `ARKEYAN_PORTRAITS` overrides the
  portraits folder (tests).
- **Kept:** a second `Extract` reads nothing when everything is there (0.00 s). `manifest.ini`'s `version` is
  `CacheVersion` in `game_art.cpp`: bump it when a picture is read or composed differently, and the logo and background
  are made again. Portraits are only ever added (a missing one is decoded again).
- Files are written as `<name>.part` then renamed: an interrupted run leaves no truncated PNG.
- Before 0.4 Arkeyan Launcher kept its cache in `<data>/SSA/launcher-cache/<title id>/` for every game: those folders are
  removed on the next extraction.
- Deleting either folder is always safe.

Who extracts: Arkeyan Launcher after a disc is verified (everything, on the check's worker thread: SSA 1.2 s, Giants 1.8-2.1 s
on an M1 Pro); the game when its Toy Box first opens (portraits only, the same folder: if the launcher already did, it
finds them all). The swappers' halves (artworks) are only read by the launcher: a game started on its own from a disc, with no
launcher check before, shows a swapper as its top's round portrait with the bottom in a corner, until the launcher has read the disc
(`tools/regress/swapper_toybox.sh` takes `SWAPPER_ART_DATA` for that). `CacheVersion` 4 (2026-10-27): Swap Force's logo comes from
its 32-bit picture.

## The rule for a toy's picture

`collection::PortraitPath(gameId, toy, variant, large)` (`host/collection/icons.h`), and `collection::Portrait(...)` for
the picture itself (resized, with the variant's badge):

The games are searched in one order per card (toy type and variant id): the card's own choice, then the choice for
every figure, then **the figure's original game** (`Catalogue::Origin`: the toy's game, or for a variant the later game
whose year the id's high nibble gives, 1: Giants, 2: Swap Force...), the games released after it (nearest first) and
the ones before it (nearest first). The choice for every figure is "origin" (the default), "newest" (the newest game
first, the rule before 2026-11-18) or one game. In that order:

0. **the player's own picture** of the card, when they chose one, before everything;
1. **the card's chosen game**, its variant picture then its plain one (the player asked for that game's picture);
2. **the variant's own picture**, in the order above;
3. **else the plain toy's picture**, in the same order, and after every game's, a 3DS game's portrait of the plain toy
   (`<data>/<Game>/portraits/<type>.png`, the games of the catalogue's `typed_portraits` in that order, the newest
   first: Spyro's Adventure's and Giants' are small cards with their backdrop, the later games' cut-outs; a 3DS game
   is no catalogue game, so it never wins over a console game's picture; a 3DS half is joined like a console one);
4. **else the toy family's picture**, in the same order (`collection::GameKindPicturePath`, catalogue
   `games[].kind_pictures`): SSA's potion for magic items, compass for adventure packs and paw for minis;
5. **else the generated icon**, through `collection::GeneratedIcon` or Arkeyan Launcher's `figures::GenerateIcon`.

Only existing files in the player's caches count; a chosen game without a picture of the card falls back to the next
in the order. The viewed `gameId` does not affect selection; it remains in the API for caller compatibility. A
variant's dedicated picture from any game wins over plain art: its appearance identifies that version. Known figure
records pass their actual variant id through the UI and its image caches; the kind alone is used only when the id is
unavailable.

**The choices** live in the collection folder, so they travel with it (a portable pack copies the folder's files):
`pictures/pictures.json` (`{"default": "newest" | "<game id>", "cards": {"<type>:<variant>": "<game id>" | "own"},
"revision": n}`, no `default` for the original game) and the own pictures `pictures/<type>-<variant>.png`, made square
(transparent margins) and at most 512 px (`SetOwnPicture`, from an image the caller decoded). The launcher and the
game read the same file: it is looked at again at most once a second, and `collection::PictureGeneration()` changes
when a choice or an own picture changes, so a cache of decoded pictures (the Toy Box's, the launcher's) is dropped
and a choice made in the launcher shows in a running game's Toy Box within a second. A swapper with an own picture
on either half is not joined: the top's picture with the bottom small in a corner.

**The best picture** (`collection::BestPicturePath`) uses the same selector as `PortraitPath`: within each game it
prefers artwork to a portrait. `PortraitPath` prefers a portrait (SSA's larger versus portrait when `large`), with artwork
as a fallback. The game order takes precedence over size: a later game's plain artwork never beats an earlier game's plain portrait.
Trap Team's and Swap Force's portraits are rounded squares, the other games' discs: `collection::RoundTile` cuts a
picture that fills its visible box (90 % of it opaque; a disc fills 79 %) to the disc inside that box, and leaves a disc
or a cut-out figure as it is, so a card shows every game's portrait round, as the Toy Box does.
Both icon sizes therefore choose the same game and version. This changes lookup only: existing PNG names, extraction
and `CacheVersion` stay unchanged; no re-extraction is needed. Missing art can be added by the normal disc check.

### Picture lookup audit

| Surface / API | Selection and fallback |
|---|---|
| Launcher Collection cards, seats, half chooser, bottom inset and Add a figure | `CollectionPage::Icon` / `DrawIcon` → `PortraitPath`; PNG load failure → `figures::GenerateIcon` |
| Launcher game-page portal panel, figure sheets and version rows | `DrawPicture` → `BestPicturePath`; fallback → `DrawIcon` |
| Toy Box cards, seats, wheel, management and half chooser | `FigurePortrait` / `Portrait` → `IconOf` → `collection::Portrait` → `PortraitPath`; fallback → `GeneratedIcon` |
| Toy Box figure sheets and version rows | `ArtworkPicture` → `BestPicturePath`; portrait fallback uses the same selector and exact variant |
| Library icons at every size | `Icon`, `Portrait`, `DiscImagePath` → `PortraitPath` |
| Swapper composites in both apps | `SwapperPicture` → the shared selector restricted to genuine half files → `JoinHalves`; incomplete pairs use the two individual icons |
| Individual swapper halves | `HalfPicturePath`, `PortraitPath`, `BestPicturePath`: own half art, then whole-figure art, then generated icon; a bottom can use its matching top's whole picture |
| Low-level per-game reads | `GamePortraitPath` and `GameKindPicturePath` intentionally inspect only the requested cache; they do not choose art across games |
| Villains | `VillainPicturePath` keeps Trap Team's captured/escaped state pictures; these are not interchangeable toy portraits |
| A trap holding a villain | `TrapPicture`: the trap's picture with the villain's captured picture small at its bottom, centred (Toy Box: `IconOf`, keyed by the villain too) |
| Traps, magic items and other families | The ordinary shared selector preserves their own variant pictures, then plain art, family glyph and generated fallback |

Previously the launcher and Toy Box already agreed when they called the same API. However, portraits used the viewed
game first, then oldest first; large pictures used a separate search; halves searched oldest first and could choose a
plain half before another game's variant. All cross-game toy selection now goes through `PicturePath` in `icons.cpp`.
No toy family needs an exception to the fallback rule. Synthetic caches in `ArkeyanCollectionTest` and the launcher's
no-disc tests cover recency, variants, sizes, missing art and incomplete swappers.

**A swapper's picture** (Swap Force: a top and a bottom, two toys): the swap screen's, its two halves joined at the waist, the same in
Arkeyan Launcher and the Toy Box. The catalogue's `halves` (keys as `portraits`: `"2004"`, `"2004:0x2402"`) name each half's
picture in `<portraits>/artworks/` (the variant's own before the plain half, newest cache first; a top is `<toy>body`,
`<toy>`, or `<deco><toy>top`, a bottom `<toy>legs`: 50 entries, all 16 swappers and their 9 other versions).
Each half is drawn in place on one shared square frame (256, 512 or 1024 px, depending on the toy), so laying a top's
frame over a bottom's frame gives the whole figure, waist joined, same scale: [V] for all 16 swappers, their 9 other
versions and mixed pairs. `collection::SwapperPicture(top, topVariant, bottom, bottomVariant)` loads both and
`JoinHalves` brings both frames to the larger one's size (`Resize`), composites the top over the bottom (straight alpha)
and cuts the result to its visible box (alpha above 8); a half is never cropped or rescaled on its own. Empty when a half
has no genuine half picture or no visible pixel, and the caller then draws the top's picture with the bottom small in a corner.
Whole-figure fallbacks are never joined at the waist. A dedicated variant picture also wins over a composite made
from plain halves: the caller uses the individual variant pictures instead. An individual half uses `HalfPicturePath`: its own half picture,
then the newest whole-figure artwork or portrait (a bottom may use its matching top's entry, needed because Trap Team
lists tops only), then the generated icon. One missing half never suppresses the other's icon. Pure
image logic, tested on synthetic images (`ArkeyanCollectionTest`, `TestSwapperPicture`). Any top and any bottom work,
matched or mixed. (Until 2026-10-28 the halves were cropped and stacked at the wider one's width: a gap at the waist and
two scales.)

**A trap holding a villain** (Trap Team): `collection::TrapPicture(trap, variant, villain, path)` takes the trap's
picture (`path`, from `PortraitPath` or `BestPicturePath`) and lays the villain's captured picture (`VillainPicturePath`,
cut to its visible box) at its bottom: fitted into a box of 0.34 of the picture, centred across and at 0.76 down, so its corners
stay inside the circle the Toy Box crops its portraits to. `villain` is the id the trap stores (1-46), found among its
own game's `villains`. Empty for an empty trap, a villain with no picture cached, another toy or a card with its own
picture: the caller keeps the trap's picture. The disc has no smaller villain icon, and where the game draws the
villain on each of the 60 trap shapes is not known, so the corner is ours, not the game's. Tested on synthetic images
(`ArkeyanPictureLookupTest`, `TestTrapPicture`).

When only a variant's kind is known (the Toy Box's cards, the collection's), `collection::VariantFor(toy, kind)` picks
the toy's one variant of that kind. `large` asks for the game's biggest picture (SSA's 512 px "versus" art; Giants has
one size). The catalogue says which picture is which toy: SSA's `names` and `images`, Giants' `portraits`
(`"<type>"` or `"<type>:<variant id>"` to a file name; [collection.md](collection.md)).

Where it is used: the in-game Toy Box (`toybox/draw.cpp`, the game being played first), Arkeyan Launcher's collection (the
game shown first). A later design pass can build on `PortraitPath` / `Portrait` without knowing any game.

## The app icon
**Every game's icon is its own disc title logo**, made on the player's machine, never from git.
SSA, Giants, Swap Force and Trap Team use the same crop, transparent background and proportional margin.
Arkeyan-Builder renders each size from the original disc art, using `FitLogoIcon` in `tools/arkeyan-builder/game_icon.cpp`.
The recipe and all generated formats are documented in [Arkeyan-Builder](../../tools/arkeyan-builder.md#running-arkeyan-builder).

- `game_icon.png` (512 px) is used for the Windows and Linux window icon and Linux desktop shortcuts.
- `game_icon.ico` holds seven sizes, 16 through 256 px, embedded by `ExecutableResources` using windres.
  Windows desktop shortcuts reuse these bytes.
- `game_icon.icns` holds 16 through 1024 px plus Retina entries, copied into the macOS bundle before signing.
  macOS desktop shortcuts reuse these bytes. No platform image conversion tools are required.
- With no readable logo, the disc's title icon is fitted by the same rule. With neither, the build logs why
  platform defaults apply; a stale family from a different disc is removed.
- `Arkeyan-Builder --iso <disc> --kit <kit> --out <private folder> --icon-only` makes only the icon family and stops.
  The disc and recipe are cached in `arkeyan-work/icon/game_icon.key`.

`ArkeyanBuilderTest` checks generated PNGs, every ICO/ICNS entry, centring, margins and transparency using
synthetic art only. Actual disc logo extraction, Explorer/taskbar and Dock caches, X11 and Wayland desktop
integration still need a manual run on each system. Wayland compositor icon matching also depends on the
runtime's application id and desktop registration; a loose desktop entry alone may not supply the taskbar icon.

## Adding a game
A manifest `games/*/<id>/art.json` (where the pictures are), the toys' picture names in the catalogue (`portraits`, or
`names`/`images`), a `TestDisc` line in `art_test.cpp`; then `tools/sync_launcher.sh`. No code, unless its archives
are of a version the tables mark [?] and turn out different (fix the row), or its logo needs a new composition step.

## Verify
- `ArkeyanArtTest` (in `tools/test_all.sh`, both builds): 128 checks without a disc (every format version's fixture, IGZ
  v7's names, dependencies and linear DXT5, the manifests); with `SSA_ISO` 144, `GIANTS_ISO` 158, `SWAPFORCE_ISO` 138, all three 184;
  with the discs, logos, backgrounds, title icons, 78, 123 and 209 portraits, Giants' 99 artworks and Swap Force's 51 swapper halves, the joined pictures of all 16 swappers, every toy the catalogue names has its picture, every portrait and artwork it
  maps is on the disc, and the best picture of Series 2 Eruptor is its artwork (1475x960), of Series 2 Zook its
  collection icon (192x192); every toy a game reads has a picture from that disc alone (its own or its family's).
- Counts (2026-10-26): SSA, 78 files, no variant has a picture of its own (Dark Spyro and the Legendaries are toy types);
  Giants, 123 portraits (57 variants with their own) and 99 artworks (56 variants with their own); 133 portrait and 109
  artwork mappings in the catalogue (a picture can serve two ids: Giants shows its Series 2 picture for a later
  repose); Swap Force, 209 portraits (100 variants with their own) and 51 swapper halves, 233
  portrait and 50 half mappings, 4 s the first time ([its art.md](https://github.com/arkeyan-forge/swap-force/blob/main/swapforce/docs/art.md)). The first Giants extraction takes about 10 s (the artworks: 8 s, 60 MB); later ones read nothing. The
  artworks are their own part (`art::Artworks`, in `art::All`): Arkeyan Launcher reads them while it checks the disc (its
  worker thread); the in-game Toy Box asks for `art::Portraits` only, so its first opening does not wait for them.
- Arkeyan Launcher's `ArkeyanLauncherTest` with `ARKEYAN_LAUNCHER_TEST_GIANTS_ISO`: the same through the launcher's provider, and the
  rule (Eruptor on each game, LightCore Eruptor, Jet-Vac on SSA).
- A game run: `[toybox] 123 portraits in <data>/Giants/portraits` (81 for SSA) when the Toy Box first opens.
