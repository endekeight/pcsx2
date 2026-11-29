// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

// Host harness only. Pcsx2Defs.h __forceinline is always_inline without inline,
// so each TU that includes GSVertexBounds.h emits a strong symbol. One TU here.
#include "pcsx2/GS/GSState.cpp"
#include "pcsx2/GS/Renderers/Common/GSVertexTrace.cpp"
#include "pcsx2/GS/Renderers/Common/GSVertexTraceFMM.cpp"
#include "tests/ctest/core/GS/kick_autoflush_integration_tests.cpp"
#include "tests/ctest/core/GS/vertex_bounds_tests.cpp"
