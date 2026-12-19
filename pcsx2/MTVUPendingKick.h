// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "common/Threading.h"

namespace MTVUPendingKick
{
	// All functions must be called from the EE thread only.
	inline void Kick(Threading::WorkSema& sema, bool& pending)
	{
		pending = false;
#if MTVU_NOTIFY_ONLY_WHEN_NEEDED
		sema.NotifyOfWorkIfNeeded();
#else
		sema.NotifyOfWork();
#endif
	}

	inline void Defer(bool& pending)
	{
		pending = true;
	}

	inline void Flush(Threading::WorkSema& sema, bool& pending)
	{
		if (pending)
			Kick(sema, pending);
	}

	// WaitForEmpty must flush pending work first: the semaphore reports "empty"
	// for a sleeping worker even when the ring holds committed work.
	inline bool WaitForEmpty(Threading::WorkSema& sema, bool& pending)
	{
		Flush(sema, pending);
		return sema.WaitForEmpty();
	}
} // namespace MTVUPendingKick
