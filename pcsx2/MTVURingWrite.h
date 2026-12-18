// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "common/Pcsx2Types.h"

#include <cstring>

// Writes one MTVU_VIF_UNPACK packet at dst: the command word, `vif_copy_size` bytes from `vif_slice`, the six VIF registers
// as VIFregistersMTVU (cycle, mode, num, mask, top, itop), the data size, then `size` bytes of data. The layout and the bytes
// written match the separate Write() calls of VU_Thread::VifUnpack; bytes past the end of a partial last word are not written.
template <typename RegsMTVU, typename Regs>
inline u32 WriteVifUnpackPacket(u32* dst, u32 cmd, const void* vif_slice, u32 vif_copy_size, const Regs& regs, const void* data, u32 size)
{
	static_assert(alignof(RegsMTVU) <= alignof(u32), "RegsMTVU must fit u32 ring alignment");
	u32 pos = 0;
	dst[pos++] = cmd;
	std::memcpy(dst + pos, vif_slice, vif_copy_size);
	pos += (vif_copy_size + 3) >> 2;
	RegsMTVU* r = reinterpret_cast<RegsMTVU*>(dst + pos);
	r->cycle = regs.cycle;
	r->mode = regs.mode;
	r->num = regs.num;
	r->mask = regs.mask;
	r->top = regs.top;
	r->itop = regs.itop;
	pos += (sizeof(RegsMTVU) + 3) >> 2;
	dst[pos++] = size;
	std::memcpy(dst + pos, data, size);
	pos += (size + 3) >> 2;
	return pos;
}
