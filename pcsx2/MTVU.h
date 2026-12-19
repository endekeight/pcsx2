// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#pragma once
#include "common/Threading.h"
#include "Vif.h"
#include "Vif_Dma.h"
#include "VUmicro.h"

#include <thread>

#define MTVU_LOG(...) do{} while(0)
//#define MTVU_LOG DevCon.WriteLn

// 1 puts every group of ring fields that a different thread writes on its own cache line;
// the class layout depends on it, so every translation unit that includes this header must see
// the same value (libpcsx2.a and its consumers); change the default here and rebuild all of them.
#ifndef MTVU_SPLIT_RING_LINES
#define MTVU_SPLIT_RING_LINES 1
#endif

// C78 M3: writes a VIF unpack's ring header with one write-position update; the ring format is unchanged.
#ifndef MTVU_UNPACK_LEAN_WRITE
#define MTVU_UNPACK_LEAN_WRITE 1
#endif

// Wakes the VU1 worker once per VIF1 transfer, or before any wait, instead of once per unpack;
// class layout depends on it, so every translation unit must see the same value.
#ifndef MTVU_NOTIFY_PER_TRANSFER
#define MTVU_NOTIFY_PER_TRANSFER 1
#endif

// Keeps an EE-side copy of the VU1 thread's read position, reloaded when it shows too little room or the ring wraps,
// so most reservations do not load a cache line the VU1 thread writes; class layout depends on it,
// so every translation unit must see the same value.
#ifndef MTVU_CACHED_READ_POS
#define MTVU_CACHED_READ_POS 1
#endif

#if MTVU_NOTIFY_PER_TRANSFER
#include "MTVUPendingKick.h"
#endif

#if MTVU_SPLIT_RING_LINES
#include <cstddef>
#endif

// Notes:
// - This class should only be accessed from the EE thread...
// - buffer_size must be power of 2
// - ring-buffer has no complete pending packets when read_pos==write_pos
class VU_Thread final {
	static const s32 buffer_size = (_1mb * 16) / sizeof(s32);

	u32 buffer[buffer_size];
	// Note: keep atomic on separate cache line to avoid CPU conflict
	alignas(__cachelinesize) std::atomic<int> m_ato_read_pos; // Only modified by VU thread
	alignas(__cachelinesize) std::atomic<int> m_ato_write_pos;    // Only modified by EE thread
#if MTVU_SPLIT_RING_LINES
	alignas(__cachelinesize) int m_read_pos; // temporary read pos (local to the VU thread)
	alignas(__cachelinesize) int m_write_pos; // temporary write pos (local to the EE thread)
#if MTVU_CACHED_READ_POS
	int m_cached_read_pos = 0; // past value of m_ato_read_pos (EE thread only)
	int m_reader_laps_behind = 0; // at most this many laps behind the writer (EE thread only)
#endif
#if MTVU_NOTIFY_PER_TRANSFER
	bool m_pending_kick = false; // EE thread only
#endif
	alignas(__cachelinesize) Threading::WorkSema semaEvent;
#else
	alignas(__cachelinesize) int  m_read_pos; // temporary read pos (local to the VU thread)
	int  m_write_pos; // temporary write pos (local to the EE thread)
#if MTVU_CACHED_READ_POS
	int m_cached_read_pos = 0; // past value of m_ato_read_pos (EE thread only)
	int m_reader_laps_behind = 0; // at most this many laps behind the writer (EE thread only)
#endif
#if MTVU_NOTIFY_PER_TRANSFER
	bool m_pending_kick = false; // EE thread only
#endif
	Threading::WorkSema semaEvent;
#endif
	std::atomic_bool m_shutdown_flag{false};

	Threading::Thread m_thread;

public:
#if MTVU_SPLIT_RING_LINES
	alignas(__cachelinesize) vifStruct vif; // starts a line, so the unpack state does not share one with semaEvent
#else
	alignas(16)  vifStruct        vif;
#endif
	alignas(16)  VIFregisters     vifRegs;
	Threading::UserspaceSemaphore semaXGkick;
	std::atomic<unsigned int> vuCycles[4]; // Used for VU cycle stealing hack
	u32 vuCycleIdx;  // Used for VU cycle stealing hack
	u32 vuFBRST;

	enum InterruptFlag {
		InterruptFlagFinish = 1 << 0,
		InterruptFlagSignal = 1 << 1,
		InterruptFlagLabel  = 1 << 2,
		InterruptFlagVUEBit = 1 << 3,
		InterruptFlagVUTBit = 1 << 4,
	};

	std::atomic<u32> mtvuInterrupts; // Used for GS Signal, Finish etc, plus VU End/T-Bit
	std::atomic<u64> gsLabel; // Used for GS Label command
	std::atomic<u64> gsSignal; // Used for GS Signal command

	VU_Thread();
	~VU_Thread();

	__fi const Threading::ThreadHandle& GetThreadHandle() const { return m_thread; }

	/// Returns true if the VU thread has been started.
	__fi bool IsOpen() const { return m_thread.Joinable(); }

	/// Ensures the VU thread is started.
	void Open();

	/// Shuts down the VU thread if it is currently running.
	void Close();

	void Reset();

	// Get MTVU to start processing its packets if it isn't already
	void KickStart();

#if MTVU_NOTIFY_PER_TRANSFER
	__fi void FlushKick() { MTVUPendingKick::Flush(semaEvent, m_pending_kick); }
	// EE thread only; used by the tests.
	__fi bool HasPendingKick() const { return m_pending_kick; }
#endif

	// Used for assertions...
	bool IsDone();

	// Waits till MTVU is done processing
	void WaitVU();

	void Get_MTVUChanges();

	void ExecuteVU(u32 vu_addr, u32 vif_top, u32 vif_itop, u32 fbrst);

	void VifUnpack(vifStruct& _vif, VIFregisters& _vifRegs, const u8* data, u32 size);

	// Writes to VU's Micro Memory (size in bytes)
	void WriteMicroMem(u32 vu_micro_addr, const void* data, u32 size);

	// Writes to VU's Data Memory (size in bytes)
	void WriteDataMem(u32 vu_data_addr, const void* data, u32 size);

	void WriteVIRegs(REG_VI* viRegs);

	void WriteVFRegs(VECTOR* vfRegs);

	void WriteCol(vifStruct& _vif);

	void WriteRow(vifStruct& _vif);

private:
	void ExecuteRingBuffer();

#if MTVU_CACHED_READ_POS
	void UpdateCachedReadPos(s32 readPos);
#endif
	void WaitOnSize(s32 size);
	void ReserveSpace(s32 size);

	s32 GetReadPos();
	s32 GetWritePos();

	u32* GetWritePtr();

	void CommitWritePos();
	void CommitReadPos();

	u32 Read();
	void Read(void* dest, u32 size);
	void ReadRegs(VIFregisters* dest);

	void Write(u32 val);
	void Write(const void* src, u32 size);
	void WriteRegs(VIFregisters* src);

	u32 Get_vuCycles();

#if MTVU_SPLIT_RING_LINES
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Winvalid-offsetof"
#endif
	// Verify that each ring field group starts on its own cache line in field order.
	static inline void CheckRingLayout()
	{
		static_assert(offsetof(VU_Thread, m_ato_read_pos) % __cachelinesize == 0,
			"m_ato_read_pos must start on a cache line boundary");
		static_assert(offsetof(VU_Thread, m_ato_write_pos) % __cachelinesize == 0,
			"m_ato_write_pos must start on a cache line boundary");
		static_assert(offsetof(VU_Thread, m_read_pos) % __cachelinesize == 0,
			"m_read_pos must start on a cache line boundary");
		static_assert(offsetof(VU_Thread, m_write_pos) % __cachelinesize == 0,
			"m_write_pos must start on a cache line boundary");
#if MTVU_CACHED_READ_POS
		static_assert(offsetof(VU_Thread, m_cached_read_pos) / __cachelinesize == offsetof(VU_Thread, m_write_pos) / __cachelinesize,
			"m_cached_read_pos must share the cache line of m_write_pos");
		static_assert(offsetof(VU_Thread, m_reader_laps_behind) / __cachelinesize == offsetof(VU_Thread, m_write_pos) / __cachelinesize,
			"m_reader_laps_behind must share the cache line of m_write_pos");
#endif
		static_assert(offsetof(VU_Thread, semaEvent) % __cachelinesize == 0,
			"semaEvent must start on a cache line boundary");
		static_assert(offsetof(VU_Thread, vif) % __cachelinesize == 0,
			"vif must start on a cache line boundary");

		static_assert(offsetof(VU_Thread, m_ato_read_pos) < offsetof(VU_Thread, m_ato_write_pos),
			"m_ato_read_pos must precede m_ato_write_pos");
		static_assert(offsetof(VU_Thread, m_ato_write_pos) < offsetof(VU_Thread, m_read_pos),
			"m_ato_write_pos must precede m_read_pos");
		static_assert(offsetof(VU_Thread, m_read_pos) < offsetof(VU_Thread, m_write_pos),
			"m_read_pos must precede m_write_pos");
		static_assert(offsetof(VU_Thread, m_write_pos) < offsetof(VU_Thread, semaEvent),
			"m_write_pos must precede semaEvent");
		static_assert(offsetof(VU_Thread, semaEvent) < offsetof(VU_Thread, m_shutdown_flag),
			"semaEvent must precede m_shutdown_flag");
		static_assert(offsetof(VU_Thread, semaEvent) < offsetof(VU_Thread, m_thread),
			"semaEvent must precede m_thread");
		static_assert(offsetof(VU_Thread, m_shutdown_flag) < offsetof(VU_Thread, vif),
			"m_shutdown_flag must precede vif");
		static_assert(offsetof(VU_Thread, m_thread) < offsetof(VU_Thread, vif),
			"m_thread must precede vif");
	}
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif
#endif
};

extern VU_Thread vu1Thread;
