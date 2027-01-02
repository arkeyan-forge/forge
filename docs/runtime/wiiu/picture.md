# The Wii U host's picture: GX2, the shaders, the textures

> **Purpose:** how do a Wii U game's GX2 calls become draws on the host, and where to look when a picture is wrong? · **Status:** current (2026-12-31) · **Tags:** [V]

The game's GX2 calls end in the draws the Xbox 360 host already makes (`gpu::Draw`, [runtime/gpu](../gpu/README.md)): one renderer for
Direct3D 12, Vulkan and Metal.

## The draws (`consoles/wiiu/gx2/`)
- A call is recorded in a stream of commands, in order, or in the display list its thread is recording: the game records its lists from several threads. A list the game brings in the console's own format (writes to the GPU's registers) is turned into our commands when it is called or copied: the depth range and the clip control, the only two seen (Swap Force's depth from 0 to w).
- `state.cpp` turns the console's registers into the host's states, `vertex_format.cpp` its vertex formats into floats, `targets.cpp` keeps the render
  targets, `display.cpp` the frame's end: the frame rate (`fps_limit`), the pause, the window's shape.
- The stencil's operations are in the console's own order, not the Xbox 360's. A wrong one leaves parts of old frames on the screen and lights nothing.
- `GX2CopyDisplayList` also takes a list the game wrote in the console's own packets (Trap Team, the depth range): `commands.cpp` reads the registers
  it knows.
- The TV's picture fills the window. The GamePad's takes its place when the game turns the TV's off, or says that it
  plays on the GamePad alone (`gx2::PlayOnGamePad`: Spyro's Adventure leaves the TV on, black).
- Beside the TV's, the GamePad's picture goes where the player wants it ([host/second_screen.md](../host/second_screen.md)):
  nowhere by default, in a corner, or in a window of its own. In a corner it shows only while it is another picture than the
  TV's. The targets do not tell, as a game may draw the same picture again in one of its own (Swap Force): both are drawn
  32 x 18 and read back (`same_picture.h`), and a change counts once it lasted 8 frames.
- What the games draw there: the TV's picture in the menus and films. In play, the Skylander's page (Spyro's Adventure,
  Swap Force), a swirl to look at (Trap Team), the quests (SuperChargers) or the level's goals (Imaginators), all but Trap
  Team's with buttons to touch.

## The shaders (`consoles/wiiu/latte/`, `tools/wiiu/`)
- `ArkeyanLatteRecomp` reads the programs from the game's executable and the packages of `wiiu_shaders` in its `game.txt`
  (SuperChargers' `shaders_cafe.pak`, Spyro's Adventure's `global.bld`, Trap Team's `bootstrap.bld`), translates them to HLSL and compiles them for the three
  renderers into `shader_cache.cpp`, as XenosRecomp does for the 360. A program is found at run time by the hash of its bytes.
- Two shaders can share a program and link its inputs to different outputs (the library's own surface copy and a shader of
  Spyro's Adventure). The second one's key also covers its registers (`linked_hash.h`), and the runtime looks for that key first.
- The game and its update have the same programs. The tool takes `update.pak` only for a game built with the update.
- A program does not say which inputs are integers: the draw does (`swappedTexcoords`).

## The textures (`consoles/wiiu/surface/`)
- `layout.cpp` computes a surface's sizes, `tiling.cpp` reads its tiles. The builder and the launcher use the same two files for the pictures they show.
- `texture_cache.cpp` keeps the textures, sees the memory the game writes again (`runtime/write_watch.h`), and gives the render target itself when the
  game reads one as a texture.
- A texel of 16 packed bits (565, 5551, 4444) is little-endian in memory, the wider formats are big-endian [V] (Trap Team's font: the letters, their outline and
  their shadow in the three channels of a 565 page).
- Not read: 3D and multisampled textures in memory, bank-swapped tiles (read without the swap). The game has none; each is logged.

## Finding a problem
- `[wiiu] gx2:` and `[wiiu] surface:` lines in the log first.
- `ARKEYAN_WIIU_CAPTURE=<folder> ARKEYAN_WIIU_CAPTURE_FRAME=<n>` writes the commands of frame n and each target; `ARKEYAN_WIIU_CAPTURE_DRAWS=1` adds a
  picture after every draw. `ARKEYAN_GPU_SNAPSHOT` works as on the other games.
- `ArkeyanWiiuSurfaceCheck <list of paks>` compares the sizes and the tiles with the game's own textures.
- Tests without the game: `ArkeyanWiiuGx2Test`, `ArkeyanLatteTest`, `ArkeyanLatteShadersTest`, `ArkeyanWiiuSurfaceTest`.
