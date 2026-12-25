#pragma once
// Stands in for the translation's own ppc_config.h where the host is compiled without a game (the unit tests).
#ifndef PPC_CONFIG_H_INCLUDED
#define PPC_CONFIG_H_INCLUDED

#define PPC_CONFIG_PAIRED_SINGLES

#define PPC_IMAGE_BASE 0x2000000ull
#define PPC_IMAGE_SIZE 0x5E000000ull
#define PPC_CODE_BASE 0x2000000ull
#define PPC_CODE_SIZE 0x2000000ull
#endif
