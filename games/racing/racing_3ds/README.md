# Skylanders SuperChargers Racing (3DS)

The player kit installs the European edition, CTR-P-BL5P, from the player’s own decrypted dump.
See [3DS games](https://github.com/arkeyan-forge/forge/blob/main/docs/tools/arkeyan-builder.md#3ds-games) for installation.
The host uses [consoles/3ds](https://github.com/arkeyan-forge/forge/blob/main/docs/runtime/3ds/README.md); game.txt contains identification hashes only.

## 60 FPS
The game's step is the time its last frame took, from 1/60 s to 1/10 s, but its end of frame holds each picture for two
vertical blanks: a sleep up to 1/33 s, then two waits. [frame_rate.cpp](frame_rate.cpp) removes the sleep and the second
wait. No step is patched. The addresses are the European edition's, the only one the kit accepts (`code_sha256`).

| Checked in Pandercastle Skyride, steps of 1/60 s and 1/30 s in the same race | Result |
|---|---|
| Cruise speed of the player and of six of the seven rivals | the same within 1 % |
| Distance covered in a second of game time | the speed times the time, at both |
| Numbers in the game's memory that advance steadily | 258 of 281 follow the seconds, none the frames |

Not checked: 60 pictures a second shown in a race. On a computer busy with other work, drawing one race frame took the
thread that runs the GPU's commands about 27 ms, more than the 16.7 ms there are; the game then takes longer steps and
keeps its speed down to 10 FPS.
