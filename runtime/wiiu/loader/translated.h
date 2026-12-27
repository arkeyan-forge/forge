// Forced into every translated file (runtime/wiiu/CMakeLists.txt): the indirect calls are checked, and the compiler's
// traps say where they are.
#pragma once
#include "../../../ArkeyanRecompLib/indirect_call_guard.h"

extern "C" void wiiu_trap(PPCContext& ctx, uint32_t address);
#define PPC_TRAP(address) wiiu_trap(ctx, address)
