#pragma once

#include <cstdint>
#include <vector>

// Reads the title's achievements and the player's unlocks. Called once, before the title starts: after LoadXex (the list
// comes from the image it decrypted into guest memory: decrypting `xex` again takes 200 ms) and the text language.
void LoadAchievements(const std::vector<uint8_t>& xex);
