// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include <gtest/gtest.h>

#include "common/HostSys.h"
#include "pcsx2/Common.h"
#include "pcsx2/Config.h"
#include "pcsx2/Dmac.h"
#include "pcsx2/GS.h"
#include "pcsx2/Gif.h"
#include "pcsx2/Gif_Unit.h"
#include "pcsx2/MTVU.h"
#include "pcsx2/MemoryTypes.h"
#include "pcsx2/R5900.h"
#include "pcsx2/SaveState.h"
#include "pcsx2/VU.h"
#include "pcsx2/VUmicro.h"
#include "pcsx2/Vif.h"
#include "pcsx2/Vif_Dma.h"
#include "pcsx2/Vif_Dynarec.h"

namespace MTVUThreadTest
{
	using UnpackCallback = void (*)(const u8* data, u32 num, bool isFill);
	static UnpackCallback g_unpack_callback = nullptr;

	void SetUnpackCallback(UnpackCallback cb)
	{
		g_unpack_callback = cb;
	}
} // namespace MTVUThreadTest

// Pcsx2Config constructors needed to instantiate EmuConfig without Pcsx2Config.cpp.
TraceLogsEE::TraceLogsEE() {}
TraceLogsIOP::TraceLogsIOP() {}
TraceLogsMISC::TraceLogsMISC() {}
const char* Pcsx2Config::GSOptions::DEFAULT_CAPTURE_CONTAINER = "mp4";
const char* Pcsx2Config::GSOptions::AspectRatioNames[] = {"4:3", "16:9", nullptr};

Pcsx2Config::CpuOptions::CpuOptions() {}
Pcsx2Config::GSOptions::GSOptions() {}
Pcsx2Config::SPU2Options::SPU2Options() {}
Pcsx2Config::PadOptions::PadOptions() {}
Pcsx2Config::AchievementsOptions::AchievementsOptions() {}
Pcsx2Config::SavestateOptions::SavestateOptions() {}
Pcsx2Config::USBOptions::USBOptions() {}
Pcsx2Config::DEV9Options::DEV9Options() {}
Pcsx2Config::GamefixOptions::GamefixOptions() {}
Pcsx2Config::FilenameOptions::FilenameOptions() {}
Pcsx2Config::ProfilerOptions::ProfilerOptions() {}
Pcsx2Config::SpeedhackOptions::SpeedhackOptions() {}
Pcsx2Config::RecompilerOptions::RecompilerOptions() {}
Pcsx2Config::EmulationSpeedOptions::EmulationSpeedOptions() {}
TraceLogFilters::TraceLogFilters() {}
Pcsx2Config::Pcsx2Config() {}
Pcsx2Config EmuConfig;

BaseVUmicroCPU* CpuVU1 = nullptr;
alignas(16) cpuRegistersPack _cpuRegistersPack{};
alignas(__pagealignsize) u8 eeHw[Ps2MemSize::Hardware]{};
alignas(16) u8 g_RealGSMem[Ps2MemSize::GSregs]{};
Gif_Unit gifUnit;
alignas(16) vifStruct vif0{}, vif1{};
VURegs vuRegs[2]{};

bool C18_EXEC_WEIGHT = false;
u64 c18_counts[C18_COUNT_MAX]{};
u32 g_vif0Cycles = 0;
u32 g_vif1Cycles = 0;

template <>
void dVifUnpack<1>(const u8* data, bool isFill)
{
	if (MTVUThreadTest::g_unpack_callback)
		MTVUThreadTest::g_unpack_callback(data, vu1Thread.vifRegs.num, isFill);
	else
		ADD_FAILURE() << "dVifUnpack<1> called without a test recorder";
}

void Gif_FinishIRQ()
{
	ADD_FAILURE() << "Unexpected call to Gif_FinishIRQ";
}

bool Gif_HandlerAD(u8* pMem)
{
	(void)pMem;
	ADD_FAILURE() << "Unexpected call to Gif_HandlerAD";
	return false;
}

void Gif_MTGS_Wait(bool isMTVU)
{
	(void)isMTVU;
	ADD_FAILURE() << "Unexpected call to Gif_MTGS_Wait";
}

PageFaultHandler::HandlerResult PageFaultHandler::HandlePageFault(void* exception_pc, void* fault_address, bool is_write)
{
	(void)exception_pc;
	(void)fault_address;
	(void)is_write;
	return PageFaultHandler::HandlerResult::ExecuteNextHandler;
}

void Gif_HandlerAD_MTVU(u8* pMem)
{
	(void)pMem;
	ADD_FAILURE() << "Unexpected call to Gif_HandlerAD_MTVU";
}

void gifCheckPathStatus(bool calledFromGIF)
{
	(void)calledFromGIF;
	ADD_FAILURE() << "Unexpected call to gifCheckPathStatus";
}

void Gif_AddGSPacketMTVU(GS_Packet& gsPack, GIF_PATH path)
{
	(void)gsPack;
	(void)path;
	ADD_FAILURE() << "Unexpected call to Gif_AddGSPacketMTVU";
}

void Gif_AddBlankGSPacket(u32 size, GIF_PATH path)
{
	(void)size;
	(void)path;
	ADD_FAILURE() << "Unexpected call to Gif_AddBlankGSPacket";
}

void Gif_AddCompletedGSPacket(GS_Packet& gsPack, GIF_PATH path)
{
	(void)gsPack;
	(void)path;
	ADD_FAILURE() << "Unexpected call to Gif_AddCompletedGSPacket";
}

void gsIrq()
{
	ADD_FAILURE() << "Unexpected call to gsIrq";
}

void CPU_INT(EE_EventType n, s32 ecycle)
{
	(void)n;
	(void)ecycle;
	ADD_FAILURE() << "Unexpected call to CPU_INT";
}

void hwIntcIrq(int n)
{
	(void)n;
	ADD_FAILURE() << "Unexpected call to hwIntcIrq";
}

bool SaveStateBase::FreezeTag(const char* src)
{
	(void)src;
	ADD_FAILURE() << "Unexpected call to SaveStateBase::FreezeTag";
	return false;
}

void vifExecQueue(int idx)
{
	(void)idx;
}

void hwDmacSrcTadrInc(DMACh& dma)
{
	(void)dma;
	ADD_FAILURE() << "Unexpected call to hwDmacSrcTadrInc";
}

namespace
{
	int TestVif1UnpackCmd(int pass, const u32* data)
	{
		if (pass != 0)
		{
			ADD_FAILURE() << "Unexpected VIF1 unpack pass " << pass;
			vif1.cmd = 0;
			return 1;
		}
		const u32 cmd_word = data[0];
		const u32 num = (cmd_word >> 16) & 0xffu;
		const u32 payload_words = cmd_word & 0xffffu;
		vif1Regs.num = num;
		vu1Thread.VifUnpack(vif1, vif1Regs, reinterpret_cast<const u8*>(data + 1), payload_words * sizeof(u32));
		vif1.cmd = 0;
		return static_cast<int>(1 + payload_words);
	}

	int TestVif1NoopCmd(int pass, const u32* data)
	{
		(void)data;
		if (pass != 0)
			ADD_FAILURE() << "Unexpected VIF1 noop pass " << pass;
		vif1.cmd = 0;
		return 1;
	}

	int TestVifUnexpectedCmd(int pass, const u32* data)
	{
		(void)pass;
		(void)data;
		ADD_FAILURE() << "Unexpected VIF command handler invoked";
		vif0.cmd = 0;
		vif1.cmd = 0;
		return 1;
	}
} // namespace

#define MTVU_TEST_UNEXPECTED_8 \
	TestVifUnexpectedCmd, TestVifUnexpectedCmd, TestVifUnexpectedCmd, TestVifUnexpectedCmd, \
		TestVifUnexpectedCmd, TestVifUnexpectedCmd, TestVifUnexpectedCmd, TestVifUnexpectedCmd
#define MTVU_TEST_UNEXPECTED_32 \
	MTVU_TEST_UNEXPECTED_8, MTVU_TEST_UNEXPECTED_8, MTVU_TEST_UNEXPECTED_8, MTVU_TEST_UNEXPECTED_8
#define MTVU_TEST_UNEXPECTED_64 \
	MTVU_TEST_UNEXPECTED_32, MTVU_TEST_UNEXPECTED_32

alignas(16) const Fnptr_VifCmdHandler vifCmdHandler[2][128] = {
	{
		MTVU_TEST_UNEXPECTED_64,
		MTVU_TEST_UNEXPECTED_64,
	},
	{
		MTVU_TEST_UNEXPECTED_64,
		MTVU_TEST_UNEXPECTED_32,
		// 0x60: test unpack; 0x61: test noop; 0x62..0x67: unexpected
		TestVif1UnpackCmd,
		TestVif1NoopCmd,
		TestVifUnexpectedCmd,
		TestVifUnexpectedCmd,
		TestVifUnexpectedCmd,
		TestVifUnexpectedCmd,
		TestVifUnexpectedCmd,
		TestVifUnexpectedCmd,
		// 0x68..0x7F: unexpected (24 entries)
		MTVU_TEST_UNEXPECTED_8,
		MTVU_TEST_UNEXPECTED_8,
		MTVU_TEST_UNEXPECTED_8,
	},
};

#undef MTVU_TEST_UNEXPECTED_64
#undef MTVU_TEST_UNEXPECTED_32
#undef MTVU_TEST_UNEXPECTED_8
