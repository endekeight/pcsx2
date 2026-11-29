// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include "GS/GS.h"
#include "GS/GSClut.h"
#include "GS/GSDump.h"
#include "GS/GSExtra.h"
#include "GS/GSPng.h"

#include <sys/mman.h>

Pcsx2Config::GSOptions GSConfig;

// GS.cpp:66-69. Test treats Null as hardware so UserHacks_AutoFlush is the switch
// IsAutoFlushEnabled reads (GSState.cpp:34-36).
bool GSIsHardwareRenderer()
{
	return true;
}

// GSLocalMemory.cpp:53. Host GS.cpp:1003 uses shm; test only needs anonymous RAM.
void* GSAllocateWrappedMemory(size_t size, size_t repeat)
{
	void* p = mmap(nullptr, size * repeat, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
	if (p == MAP_FAILED)
		return nullptr;
	return p;
}

void GSFreeWrappedMemory(void* ptr, size_t size, size_t repeat)
{
	if (ptr && ptr != MAP_FAILED)
		munmap(ptr, size * repeat);
}

// GSState.cpp:3993/4013/4357. Default DumpGSData is false; keep dumps off so
// GSLocalMemory::SaveBMP / GSPng::Save never run. Symbol still required to link.
bool Pcsx2Config::GSOptions::ShouldDump(u64, int) const
{
	return false;
}

// GSLocalMemory.cpp:647 via DumpTransferImages. Gated by ShouldDump; not called.
bool GSPng::Save(GSPng::Format, const std::string&, const u8*, int, int, int, int, bool)
{
	return false;
}

// GSState.cpp:5890. m_dump starts null (GSState.h:663); call is guarded.
GSDumpBase::GSDumpBase(std::string fn)
	: m_gs(nullptr)
	, m_filename(std::move(fn))
	, m_frames(0)
	, m_extra_frames(0)
{
}

GSDumpBase::~GSDumpBase() = default;

void GSDumpBase::ReadFIFO(u32)
{
}

void GSDumpBase::Transfer(int, const u8*, size_t)
{
}

// GSClut.cpp:482-507 touches g_gs_device. Do not compile that TU.
// GSState still constructs GSLocalMemory which owns a GSClut (GSLocalMemory.cpp:51).
// Test TEX0.PSM is PSMCT32 so ApplyTEX0 skips paletted reload (GSState.cpp:2959).
GSClut::GSClut(GSLocalMemory* mem)
	: m_mem(mem)
{
}

GSClut::~GSClut() = default;

void GSClut::Reset()
{
}

bool GSClut::InvalidateRange(u32, u32, bool)
{
	return false;
}

u8 GSClut::IsInvalid()
{
	return 0;
}

void GSClut::ClearDrawInvalidity()
{
}

u32 GSClut::GetCLUTCBP()
{
	return 0;
}

u32 GSClut::GetCLUTCPSM()
{
	return 0;
}

void GSClut::SetNextCLUTTEX0(u64)
{
}

bool GSClut::CanLoadCLUT(const GIFRegTEX0&, const bool)
{
	return false;
}

bool GSClut::WriteTest(const GIFRegTEX0&, const GIFRegTEXCLUT&)
{
	return false;
}

void GSClut::Write(const GIFRegTEX0&, const GIFRegTEXCLUT&)
{
}

void GSClut::GetAlphaMinMax32(int& amin, int& amax)
{
	amin = 0;
	amax = 255;
}
