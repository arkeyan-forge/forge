#pragma once

// macOS, a game started before its shaders are ready (gpu/metal_shaders.h): without Arkeyan Launcher after a macOS
// update. The game waits for them with a message in its window. On the host's main thread, after CreateDisplayWindow;
// returns at once when they are ready, and when the player closes the window (the host's own loop then reads it).
namespace shaderwait
{
    void Wait(bool french);
}
