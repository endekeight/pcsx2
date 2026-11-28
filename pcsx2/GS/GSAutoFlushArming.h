// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GS/GSRegs.h"

// Per-prim auto-flush template argument for SetPrimHandlers. Point lists keep
// auto flush armed as they do today. Sprites keep the caller's auto_flush.
// Every other prim drops auto flush when the setting is SpritesOnly.
// needs proper testing
constexpr bool GSArmAutoFlushForPrim(u32 prim, bool auto_flush, bool sprites_only)
{
	if (prim == GS_POINTLIST)
		return true;
	if (prim == GS_SPRITE)
		return auto_flush;
	return auto_flush && !sprites_only;
}
