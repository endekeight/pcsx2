// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#ifndef SPU2_NEON_MIX
#define SPU2_NEON_MIX 1
#endif

#if SPU2_NEON_MIX && (defined(__aarch64__) || defined(_M_ARM64))
#define SPU2_NEON_MIX_ACTIVE 1
#else
#define SPU2_NEON_MIX_ACTIVE 0
#endif
