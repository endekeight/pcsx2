// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include <gtest/gtest.h>
#include <gtest/gtest-spi.h>

#include "pcsx2/Common.h"
#include "pcsx2/Config.h"
#include "pcsx2/Dmac.h"
#include "pcsx2/Gif_Unit.h"
#include "pcsx2/MTVU.h"
#include "pcsx2/R5900.h"
#include "pcsx2/VU.h"
#include "pcsx2/VUmicro.h"
#include "pcsx2/Vif.h"
#include "pcsx2/Vif_Dma.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <thread>
#include <vector>

namespace MTVUThreadTest
{
	using UnpackCallback = void (*)(const u8* data, u32 num, bool isFill);
	void SetUnpackCallback(UnpackCallback cb);
} // namespace MTVUThreadTest

namespace
{
	constexpr std::chrono::seconds kWatchdogTimeout(2);
	constexpr std::chrono::milliseconds kSleepWait(50);
	constexpr u32 kCmdUnpack = 0x60u;

	constexpr u32 MakeUnpackCmd(u32 num, u32 payload_words)
	{
		return (kCmdUnpack << 24) | ((num & 0xffu) << 16) | (payload_words & 0xffffu);
	}

	constexpr u32 PatternWord(u32 seq, u32 word_index)
	{
		return (seq * 0x9e3779b9u) ^ (word_index * 0x85ebca6bu);
	}

	struct FlushUnpackRecorder
	{
		std::atomic<u64> count{0};
		std::atomic<bool> data_error{false};
		std::atomic<u32> expected_seq{0};
		std::atomic<bool> verify_pattern{false};

		// Reset only when the worker thread is idle or closed.
		void Reset(bool check_pattern = false)
		{
			count.store(0, std::memory_order_relaxed);
			data_error.store(false, std::memory_order_relaxed);
			expected_seq.store(0, std::memory_order_relaxed);
			verify_pattern.store(check_pattern, std::memory_order_relaxed);
		}

		void Record(const u8* data, u32 num, bool isFill)
		{
			(void)num;
			(void)isFill;

			u32 seq = 0;
			std::memcpy(&seq, data, sizeof(seq));

			const u32 want_seq = expected_seq.load(std::memory_order_relaxed);
			if (seq != want_seq)
				data_error.store(true, std::memory_order_release);
			expected_seq.store(want_seq + 1, std::memory_order_relaxed);

			if (verify_pattern.load(std::memory_order_relaxed))
			{
				u32 payload_words = 0;
				std::memcpy(&payload_words, data + sizeof(u32), sizeof(payload_words));
				if (payload_words < 2)
				{
					data_error.store(true, std::memory_order_release);
				}
				else
				{
					for (u32 i = 2; i < payload_words; ++i)
					{
						u32 word = 0;
						std::memcpy(&word, data + i * sizeof(u32), sizeof(word));
						if (word != PatternWord(seq, i))
						{
							data_error.store(true, std::memory_order_release);
							break;
						}
					}
				}
			}

			count.fetch_add(1, std::memory_order_release);
		}
	};

	FlushUnpackRecorder* g_flush_recorder = nullptr;
	std::atomic<bool> g_unpack_gate{true};

	// Globals used inside EXPECT_NONFATAL_FAILURE, which forbids local captures.
	u32 g_dma_transfer_words[4]{};
	bool g_dma_transfer_ok = false;

	void OnFlushUnpack(const u8* data, u32 num, bool isFill)
	{
		if (!g_unpack_gate.load(std::memory_order_acquire))
		{
			const auto deadline = std::chrono::steady_clock::now() + kWatchdogTimeout;
			while (!g_unpack_gate.load(std::memory_order_acquire))
			{
				if (std::chrono::steady_clock::now() >= deadline)
					break;
				std::this_thread::sleep_for(std::chrono::milliseconds(1));
			}
		}

		if (g_flush_recorder)
			g_flush_recorder->Record(data, num, isFill);
	}

	class TestVUmicroCPU final : public BaseVUmicroCPU
	{
	public:
		std::atomic<u32> execute_count{0};
		std::atomic<u64> unpacks_at_execute{0};
		std::atomic<u32> last_start_pc{0};
		std::atomic<u32> clear_count{0};
		std::atomic<u32> last_clear_addr{0};
		std::atomic<u32> last_clear_size{0};

		const char* GetShortName() const override { return "testVU1"; }
		const char* GetLongName() const override { return "Test VU1"; }
		void Shutdown() override {}
		void Reset() override {}

		void SetStartPC(u32 startPC) override
		{
			last_start_pc.store(startPC, std::memory_order_release);
		}

		void Execute(u32 cycles) override
		{
			(void)cycles;
			const u64 unpacks = g_flush_recorder ? g_flush_recorder->count.load(std::memory_order_acquire) : 0;
			unpacks_at_execute.store(unpacks, std::memory_order_release);
			execute_count.fetch_add(1, std::memory_order_release);
		}

		void Step() override {}

		void Clear(u32 addr, u32 size) override
		{
			last_clear_addr.store(addr, std::memory_order_release);
			last_clear_size.store(size, std::memory_order_release);
			clear_count.fetch_add(1, std::memory_order_release);
		}
	};

	class ScopedWaitWatchdog
	{
	public:
		explicit ScopedWaitWatchdog(const char* message = "Wait timed out after 2s (lost wake-up)")
		{
			m_thread = std::thread([this, message]() {
				std::unique_lock<std::mutex> lock(m_mutex);
				if (!m_cv.wait_for(lock, kWatchdogTimeout, [this]() { return m_done; }))
				{
					m_timed_out.store(true, std::memory_order_release);
					ADD_FAILURE() << message;
					vu1Thread.KickStart();
				}
			});
		}

		~ScopedWaitWatchdog()
		{
			{
				std::lock_guard<std::mutex> lock(m_mutex);
				m_done = true;
			}
			m_cv.notify_one();
			m_thread.join();
		}

		bool TimedOut() const { return m_timed_out.load(std::memory_order_acquire); }

	private:
		std::mutex m_mutex;
		std::condition_variable m_cv;
		bool m_done = false;
		std::atomic<bool> m_timed_out{false};
		std::thread m_thread;
	};

	class MTVUThreadFlush : public ::testing::Test
	{
	protected:
		FlushUnpackRecorder recorder;
		TestVUmicroCPU test_cpu;
		std::vector<u8> vu1_mem;
		std::vector<u8> vu1_micro;

		BaseVUmicroCPU* saved_cpu_vu1 = nullptr;
		bool saved_vu1_instant = false;
		tGIF_STAT saved_gif_stat{0};
		u32 saved_ee_cycle_skip = 0;

		void SetUp() override
		{
			saved_cpu_vu1 = CpuVU1;
			saved_vu1_instant = EmuConfig.Speedhacks.vu1Instant;
			saved_gif_stat = gifUnit.stat;
			saved_ee_cycle_skip = EmuConfig.Speedhacks.EECycleSkip;

			vif1 = {};
			vif1Regs = {};
			vif1ch = {};
			g_vif1Cycles = 0;
			VU0 = {};
			VU1 = {};
			cpuRegs = {};

			vu1_mem.assign(VU1_MEMSIZE, 0);
			vu1_micro.assign(VU1_PROGSIZE, 0);
			VU1.Mem = vu1_mem.data();
			VU1.Micro = vu1_micro.data();
			CpuVU1 = &test_cpu;

			g_unpack_gate.store(true, std::memory_order_release);
			recorder.Reset(false);
			g_flush_recorder = &recorder;
			MTVUThreadTest::SetUnpackCallback(&OnFlushUnpack);

			vu1Thread.Open();
			SleepAfterDrain();
		}

		void TearDown() override
		{
			g_unpack_gate.store(true, std::memory_order_release);
			if (!WaitUntil([]() { return vu1Thread.IsDone(); }))
			{
				ADD_FAILURE() << "Worker did not drain ring before TearDown";
				vu1Thread.KickStart();
			}
			vu1Thread.Close();
			MTVUThreadTest::SetUnpackCallback(nullptr);
			g_flush_recorder = nullptr;

			CpuVU1 = saved_cpu_vu1;
			EmuConfig.Speedhacks.vu1Instant = saved_vu1_instant;
			EmuConfig.Speedhacks.EECycleSkip = saved_ee_cycle_skip;
			gifUnit.stat = saved_gif_stat;
			gifUnit.gifPath[GIF_PATH_1].mtvu.Reset();
			gifUnit.gifPath[GIF_PATH_1].readAmount.store(0, std::memory_order_relaxed);
			VU1 = {};
			VU0 = {};
			vif1ch = {};
			vif1 = {};
			vif1Regs = {};
			cpuRegs = {};
		}

		template <typename Pred>
		bool WaitUntil(Pred pred)
		{
			const auto deadline = std::chrono::steady_clock::now() + kWatchdogTimeout;
			while (!pred())
			{
				if (std::chrono::steady_clock::now() >= deadline)
				{
					vu1Thread.KickStart();
					return false;
				}
				std::this_thread::sleep_for(std::chrono::milliseconds(1));
			}
			return true;
		}

		bool WaitVUWatched()
		{
			ScopedWaitWatchdog watchdog("WaitVU timed out after 2s (lost wake-up)");
			vu1Thread.WaitVU();
			return !watchdog.TimedOut();
		}

		void SleepAfterDrain()
		{
			ASSERT_TRUE(WaitUntil([]() { return vu1Thread.IsDone(); }));
			std::this_thread::sleep_for(kSleepWait);
		}

		void ExpectPendingKick([[maybe_unused]] bool expected)
		{
#if MTVU_NOTIFY_PER_TRANSFER
			EXPECT_EQ(vu1Thread.HasPendingKick(), expected);
#endif
		}

		void FlushKickIfDeferred()
		{
#if MTVU_NOTIFY_PER_TRANSFER
			vu1Thread.FlushKick();
#endif
		}

		void QueueTwoUnpacks()
		{
			for (u32 seq = 0; seq < 2; ++seq)
			{
				vif1Regs.num = 1;
				vu1Thread.VifUnpack(vif1, vif1Regs, reinterpret_cast<const u8*>(&seq), sizeof(seq));
			}
			ExpectPendingKick(true);
		}

		void WaitForFlush(u64 expected_count = 2)
		{
			EXPECT_TRUE(WaitUntil([this, expected_count]() {
				return recorder.count.load(std::memory_order_acquire) == expected_count && vu1Thread.IsDone();
			}));
			EXPECT_FALSE(recorder.data_error.load(std::memory_order_acquire));
		}
	};
} // namespace

TEST_F(MTVUThreadFlush, WriteCol)
{
	QueueTwoUnpacks();

	u128 expected_col;
	expected_col.lo = 0x1122334455667788ULL;
	expected_col.hi = 0x99aabbccddeeff00ULL;
	vif1.MaskCol = expected_col;
	vu1Thread.WriteCol(vif1);

	ExpectPendingKick(false);
	WaitForFlush();
	EXPECT_EQ(std::memcmp(&vu1Thread.vif.MaskCol, &expected_col, sizeof(u128)), 0);
}

TEST_F(MTVUThreadFlush, WriteRow)
{
	QueueTwoUnpacks();

	u128 expected_row;
	expected_row.lo = 0x0123456789abcdefULL;
	expected_row.hi = 0xfedcba9876543210ULL;
	vif1.MaskRow = expected_row;
	vu1Thread.WriteRow(vif1);

	ExpectPendingKick(false);
	WaitForFlush();
	EXPECT_EQ(std::memcmp(&vu1Thread.vif.MaskRow, &expected_row, sizeof(u128)), 0);
}

TEST_F(MTVUThreadFlush, WriteMicroMem)
{
	QueueTwoUnpacks();

	constexpr u32 offset = 0x40u;
	constexpr u32 payload[4] = {0xdeadbeefu, 0xcafebabeu, 0x13572468u, 0x24681357u};
	vu1Thread.WriteMicroMem(offset, payload, sizeof(payload));

	ExpectPendingKick(false);
	WaitForFlush();
	EXPECT_EQ(std::memcmp(VU1.Micro + offset, payload, sizeof(payload)), 0);
	EXPECT_EQ(test_cpu.clear_count.load(std::memory_order_acquire), 1u);
	EXPECT_EQ(test_cpu.last_clear_addr.load(std::memory_order_acquire), offset);
	EXPECT_EQ(test_cpu.last_clear_size.load(std::memory_order_acquire), sizeof(payload));
}

TEST_F(MTVUThreadFlush, WriteDataMem)
{
	QueueTwoUnpacks();

	constexpr u32 offset = 0x80u;
	constexpr u32 payload[4] = {0x11112222u, 0x33334444u, 0x55556666u, 0x77778888u};
	vu1Thread.WriteDataMem(offset, payload, sizeof(payload));

	ExpectPendingKick(false);
	WaitForFlush();
	EXPECT_EQ(std::memcmp(VU1.Mem + offset, payload, sizeof(payload)), 0);
}

TEST_F(MTVUThreadFlush, WriteVIRegs)
{
	QueueTwoUnpacks();

	REG_VI vi_regs[32]{};
	vi_regs[0].UL = 0x12345678u;
	vu1Thread.WriteVIRegs(vi_regs);

	ExpectPendingKick(false);
	WaitForFlush();
	EXPECT_EQ(VU1.VI[0].UL, 0x12345678u);
	// VU_Thread passes size_u32(...) (32-bit word count) as the byte size of the copy.
	EXPECT_EQ(std::memcmp(&VU1.VI, vi_regs, 8), 0);
}

TEST_F(MTVUThreadFlush, WriteVFRegs)
{
	QueueTwoUnpacks();

	VECTOR vf_regs[32]{};
	vf_regs[0].UL[0] = 0x11223344u;
	vf_regs[0].UL[1] = 0x55667788u;
	vf_regs[1].UL[0] = 0x99aabbcdu;
	vu1Thread.WriteVFRegs(vf_regs);

	ExpectPendingKick(false);
	WaitForFlush();
	// VU_Thread passes size_u32(...) (32-bit word count) as the byte size of the copy.
	EXPECT_EQ(std::memcmp(&VU1.VF, vf_regs, 32), 0);
}

TEST_F(MTVUThreadFlush, ExecuteVU)
{
	EmuConfig.Speedhacks.vu1Instant = true;
	gifUnit.stat.PSE = 1;

	QueueTwoUnpacks();

	vu1Thread.ExecuteVU(0x12u, 0x100u, 0x200u, 0u);

	ExpectPendingKick(false);
	WaitForFlush();
	EXPECT_EQ(test_cpu.execute_count.load(std::memory_order_acquire), 1u);
	EXPECT_EQ(test_cpu.unpacks_at_execute.load(std::memory_order_acquire), 2u);
	EXPECT_EQ(test_cpu.last_start_pc.load(std::memory_order_acquire), 0x12u << 3);
}

TEST_F(MTVUThreadFlush, WaitVU)
{
	QueueTwoUnpacks();

	ASSERT_TRUE(WaitVUWatched());
	ExpectPendingKick(false);
	EXPECT_EQ(recorder.count.load(std::memory_order_acquire), 2u);
	EXPECT_FALSE(recorder.data_error.load(std::memory_order_acquire));
	EXPECT_TRUE(vu1Thread.IsDone());
}

TEST_F(MTVUThreadFlush, RingWait)
{
	// Advance read_pos past 0 and put the worker back to sleep so WaitOnSize()
	// sees readPos > m_write_pos after the ring wraps and must call KickStart().
	const u32 prime_seq = 0;
	vif1Regs.num = 1;
	vu1Thread.VifUnpack(vif1, vif1Regs, reinterpret_cast<const u8*>(&prime_seq), sizeof(prime_seq));
	FlushKickIfDeferred();
	SleepAfterDrain();
	ASSERT_EQ(recorder.count.load(std::memory_order_acquire), 1u);

	recorder.Reset(true);

	constexpr u32 kTransfers = 70;
	constexpr u32 kPayloadWords = 60000;
	std::vector<u32> payload(kPayloadWords, 0);

	g_unpack_gate.store(false, std::memory_order_release);
	std::thread helper([]() {
		std::this_thread::sleep_for(kSleepWait);
		g_unpack_gate.store(true, std::memory_order_release);
	});

	bool timed_out = false;
	{
		ScopedWaitWatchdog watchdog("WaitOnSize timed out after 2s (missing KickStart)");
		for (u32 seq = 0; seq < kTransfers; ++seq)
		{
			payload[0] = seq;
			payload[1] = kPayloadWords;
			for (u32 i = 2; i < kPayloadWords; ++i)
				payload[i] = PatternWord(seq, i);

			vif1Regs.num = 1;
			vu1Thread.VifUnpack(vif1, vif1Regs, reinterpret_cast<const u8*>(payload.data()), kPayloadWords * sizeof(u32));
		}
		timed_out = watchdog.TimedOut();
	}
	helper.join();

	ASSERT_FALSE(timed_out);

	FlushKickIfDeferred();
	ExpectPendingKick(false);
	WaitForFlush(kTransfers);
}

TEST_F(MTVUThreadFlush, TransferEndWithoutTte)
{
	g_dma_transfer_words[0] = MakeUnpackCmd(1, 1);
	g_dma_transfer_words[1] = 0;
	g_dma_transfer_words[2] = MakeUnpackCmd(1, 1);
	g_dma_transfer_words[3] = 1;
	vif1ch.qwc = 1;
	g_dma_transfer_ok = false;

	// The committed stub hwDmacSrcTadrInc reports a nonfatal failure; catching it
	// proves that the non-TTE DMA completion path ran before FlushKick().
	EXPECT_NONFATAL_FAILURE(
		g_dma_transfer_ok = VIF1transfer(g_dma_transfer_words, 4, false),
		"Unexpected call to hwDmacSrcTadrInc");
	EXPECT_TRUE(g_dma_transfer_ok);

	ExpectPendingKick(false);
	WaitForFlush();
}

TEST_F(MTVUThreadFlush, TransferEndWithTte)
{
	u32 words[4] = {
		MakeUnpackCmd(1, 1),
		0,
		MakeUnpackCmd(1, 1),
		1,
	};

	ASSERT_TRUE(VIF1transfer(words, 4, true));

	ExpectPendingKick(false);
	WaitForFlush();
}

#if MTVU_NOTIFY_PER_TRANSFER
TEST_F(MTVUThreadFlush, FlushKickWithoutPendingDoesNothing)
{
	ExpectPendingKick(false);
	vu1Thread.FlushKick();
	ExpectPendingKick(false);

	std::this_thread::sleep_for(kSleepWait);
	EXPECT_EQ(recorder.count.load(std::memory_order_acquire), 0u);
	EXPECT_TRUE(vu1Thread.IsDone());
}
#endif
