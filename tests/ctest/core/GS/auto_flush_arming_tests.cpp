// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include "GS/GSAutoFlushArming.h"

#include <gtest/gtest.h>

TEST(AutoFlushArming, Table)
{
	static const u32 kPrims[] = {
		GS_POINTLIST,
		GS_LINELIST,
		GS_LINESTRIP,
		GS_TRIANGLELIST,
		GS_TRIANGLESTRIP,
		GS_TRIANGLEFAN,
		GS_SPRITE,
		GS_INVALID,
	};

	for (u32 prim : kPrims)
	{
		for (int auto_flush_i = 0; auto_flush_i < 2; auto_flush_i++)
		{
			for (int sprites_only_i = 0; sprites_only_i < 2; sprites_only_i++)
			{
				const bool auto_flush = auto_flush_i != 0;
				const bool sprites_only = sprites_only_i != 0;
				bool expected = auto_flush && !sprites_only;
				if (prim == GS_POINTLIST)
					expected = true;
				else if (prim == GS_SPRITE)
					expected = auto_flush;
				EXPECT_EQ(GSArmAutoFlushForPrim(prim, auto_flush, sprites_only), expected)
					<< "prim=" << prim << " auto_flush=" << auto_flush << " sprites_only=" << sprites_only;
			}
		}
	}
}
