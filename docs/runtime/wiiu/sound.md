# The Wii U host's sound: AX on the host

> **Purpose:** how does the host answer the Wii U's sound library (`snd_core`), and what does the game do with it? · **Status:** current (2026-12-25) · **Tags:** [V]

## What the game does
Two libraries linked in the game use AX, the console's sound library, which mixes voices in frames of 3 ms:
- **FMOD Ex** (`OutputWiiU`) starts AX at 32 kHz and mixes nearly everything itself: the banks are IMA ADPCM and MPEG,
  which AX cannot play. It adds its mix in AX's **final mix callback**, one for the TV and one for the GamePad
  (`dspFinalTVMix`, `dspFinalDRCMix`): 96 samples for each channel, 32 bits of 16-bit range. The callback also moves
  FMOD's read position, which its mixer thread follows: without it nothing plays. Sounds in the console's ADPCM or in
  PCM may take an AX voice of their own (`ChannelWiiU`).
- **Bink** (`RADSS_AX...`) gives each channel of a movie a looping 16-bit voice at 48 kHz, a ring it fills by the
  voice's position (`AXGetVoiceOffsets`) and the time (`OSGetTick`): the position must move evenly.

The game uses no effect bus (`AXRegisterAuxCallback` is only called to remove one), no reverb of `snd_user`, no volume
ramp, and asks for the linear converter everywhere. Its sound goes to the TV, or to the GamePad alone when the player
plays on it (`CCafeDrcManager::setDrcMode`): never to both.

## On the host (`consoles/wiiu/snd/`)
- `mixer.{h,cpp}`: a voice's data (ADPCM with its loop's state, 16-bit, 8-bit), its position, volumes and mix, into the
  six channels of a frame. The voices are mixed at **48 kHz**, not at the console's 32: a movie's samples come out
  untouched. The converter is a 32-tap filter: the games' speech is at 24 kHz, and a simpler one dulls it and adds a
  metallic grain above 12 kHz. A volume set without a ramp is reached over the frame, and a voice that stops
  fades over some 4 ms: neither clicks. A sound that ends is heard to its last sample: the converter gets the 16 inputs it
  is late by first (`Voice::tail`).
- FMOD's mix goes from 32 to 48 kHz through a 64-tap filter (`Upsampler`).
- **The microphone** (`MICInit` and the others, `system/exports_system.cpp`) opens and gives one silent sample, never a
  second. SuperChargers without its update records for its voice chat all the time, online or not; its update and
  Imaginators only while voice chat is on (`CCafeVoiceChatManager::updateState`). FMOD always lists two microphones,
  and leaves 104 bytes behind when a recording fails to start: while these calls failed, the game tried again every
  frame, filled `MP_SOUND` (6 MB) in a few minutes and stopped.
- `snd.cpp`: the calls, and the frame: the two callbacks, the voices, then the host's output, the Xbox 360 host's own
  (`runtime/host/audio.cpp`: stereo or 5.1, the device, the volume).
- The game mixes in stereo whatever `AXGetDeviceMode` answers (`CGameSound::initialize`), and its movies choose their
  stereo mix. Its callback copies the front pair to the back one when it is given six channels: it gets as many as the
  output has, or the stereo fold would play the copy too (4.6 dB louder than the movies).
- The GamePad's sound is played like the TV's; when the same sound goes to both, once.
- The callback starts from samples of 1 rather than 0: a game that mutes the console clears them, and the voices are
  then silenced too.
- **Pace**: a guest thread on the core that called `AXInit`, a frame every 3 ms, never two at once; the level of the
  output's queue (32 ms wanted) trims the period. A stall of over 30 ms is not caught up. Nothing is allocated in a
  frame.
- 128 voices, more than the game can ask for: none is ever taken back, so its drop callbacks are never called.

## Tests
`ArkeyanWiiuSndTest` (no game data, no device): the formats, loops, converters, volumes and routing on hand-made voices,
then the calls as the game makes them, on a thread, down to the output's samples.

In the game (2026-12-25, Windows, with the update): the two logo movies come out of the output with their files' samples
(main and voice tracks, constant position, 52 to 87 dB above the difference), then the menu's music; no block repeats
and the output never ran dry in 38 s. A track of a movie may start one frame (3 ms) after the other: the player starts
them one by one, unprotected, as on the console.
