#pragma once

// printf and scanf on the guest's arguments, shared by the C library's files (libc.cpp, files.cpp, ndk.cpp).
#include "guest.h"
#include <string>

namespace android
{
    std::string Format(const char* format, VarArgs& arguments);
    int Scan(const char* text, const char* format, VarArgs& arguments);

    // The C library's objects the game imports (_ctype_, __stack_chk_guard...): fills the one called `name`.
    void FillLibraryData(const char* name, uint32_t address);
}
