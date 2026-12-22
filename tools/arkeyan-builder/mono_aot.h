#pragma once

#include <string>

// Mono's ahead-of-time compiler writes ARM assembly for GNU as (asmonly). The kit assembles it with LLVM instead.
namespace arkeyan_builder
{
    // The same code, ready for LLVM's assembler and for ArmRecomp:
    // - each entry of a table of identical stubs (a function symbol without a size, then entries of the same bytes,
    //   each followed by a data word) gets a sized function symbol of its own, spanning its instructions only: the
    //   translator then takes each for a function, and the word after it for data;
    // - each section's subsections are put in order, as GNU as lays them out: LLVM's assembler has none.
    std::string PrepareMonoAssembly(const std::string& text);
}
