// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GS/GSRegs.h"

static_assert(GIF_REG_A_D == 0xE);

// True when any 4-bit nibble of masked_regs equals GIF_REG_A_D. Cleared nibbles
// past nRegs are 0, become 0xE after the XOR, and so never match.
// needs proper testing
constexpr bool GifTagHasAD(u64 masked_regs)
{
	const u64 x = masked_regs ^ 0xEEEEEEEEEEEEEEEEULL;
	return ((x - 0x1111111111111111ULL) & ~x & 0x8888888888888888ULL) != 0;
}
