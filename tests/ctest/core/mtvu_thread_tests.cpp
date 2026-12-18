// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include <gtest/gtest.h>

#include "pcsx2/MTVU.h"
#include "pcsx2/Vif.h"
#include "pcsx2/Vif_Dma.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <random>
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
	constexpr u32 kCmdNoop = 0x61u;

	constexpr u32 MakeUnpackCmd(u32 num, u32 payload_words)
	{
		return (kCmdUnpack << 24) | ((num & 0xffu) << 16) | (payload_words & 0xffffu);
	}

	constexpr u32 MakeNoopCmd()
	{
		return kCmdNoop << 24;
	}

	constexpr u32 PatternWord(u32 seq, u32 word_index)
	{
		return (seq * 0x9e3779b9u) ^ (word_index * 0x85ebca6bu);
	}

	struct UnpackRecorder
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

	UnpackRecorder* g_active_recorder = nullptr;

	void OnUnpack(const u8* data, u32 num, bool isFill)
	{
		if (g_active_recorder)
			g_active_recorder->Record(data, num, isFill);
	}

	class ScopedWaitWatchdog
	{
	public:
		ScopedWaitWatchdog()
		{
			m_thread = std::thread([this]() {
				std::unique_lock<std::mutex> lock(m_mutex);
				if (!m_cv.wait_for(lock, kWatchdogTimeout, [this]() { return m_done; }))
				{
					m_timed_out.store(true, std::memory_order_release);
					ADD_FAILURE() << "WaitVU timed out after 2s (lost wake-up)";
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

	class MTVUThread : public ::testing::Test
	{
	protected:
		UnpackRecorder recorder;

		void SetUp() override
		{
			vif1 = {};
			vif1Regs = {};
			g_vif1Cycles = 0;
			recorder.Reset(false);
			g_active_recorder = &recorder;
			MTVUThreadTest::SetUnpackCallback(&OnUnpack);
			vu1Thread.Open();
			std::this_thread::sleep_for(kSleepWait);
		}

		void TearDown() override
		{
			if (!WaitUntil([]() { return vu1Thread.IsDone(); }))
			{
				ADD_FAILURE() << "Worker did not drain ring before TearDown";
				vu1Thread.KickStart();
			}
			vu1Thread.Close();
			MTVUThreadTest::SetUnpackCallback(nullptr);
			g_active_recorder = nullptr;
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
			ScopedWaitWatchdog watchdog;
			vu1Thread.WaitVU();
			return !watchdog.TimedOut();
		}

		void SleepAfterDrain()
		{
			ASSERT_TRUE(WaitUntil([]() { return vu1Thread.IsDone(); }));
			std::this_thread::sleep_for(kSleepWait);
		}
	};
} // namespace

TEST_F(MTVUThread, TransferEndWakesSleepingWorker)
{
	std::vector<u32> words;
	for (u32 seq = 0; seq < 5; ++seq)
	{
		words.push_back(MakeUnpackCmd(1, 1));
		words.push_back(seq);
	}

	ASSERT_TRUE(VIF1transfer(words.data(), static_cast<int>(words.size()), true));

	EXPECT_TRUE(WaitUntil([this]() {
		return recorder.count.load(std::memory_order_acquire) == 5 && vu1Thread.IsDone();
	}));
	EXPECT_FALSE(recorder.data_error.load(std::memory_order_acquire));
}

TEST_F(MTVUThread, WaitVUDrainsDeferredUnpacks)
{
	for (u32 seq = 0; seq < 3; ++seq)
	{
		vif1Regs.num = 1;
		vu1Thread.VifUnpack(vif1, vif1Regs, reinterpret_cast<const u8*>(&seq), sizeof(seq));
	}

	ASSERT_TRUE(WaitVUWatched());
	EXPECT_EQ(recorder.count.load(std::memory_order_acquire), 3u);
	EXPECT_FALSE(recorder.data_error.load(std::memory_order_acquire));
}

#if MTVU_NOTIFY_PER_TRANSFER
TEST_F(MTVUThread, UnpackIsDeferredUntilFlush)
{
	const u32 seq = 0;
	vif1Regs.num = 1;
	vu1Thread.VifUnpack(vif1, vif1Regs, reinterpret_cast<const u8*>(&seq), sizeof(seq));

	std::this_thread::sleep_for(kSleepWait);
	EXPECT_EQ(recorder.count.load(std::memory_order_acquire), 0u);

	vu1Thread.FlushKick();
	EXPECT_TRUE(WaitUntil([this]() {
		return recorder.count.load(std::memory_order_acquire) == 1 && vu1Thread.IsDone();
	}));
	EXPECT_FALSE(recorder.data_error.load(std::memory_order_acquire));
}
#endif

TEST_F(MTVUThread, OtherRingWriterFlushes)
{
	for (u32 seq = 0; seq < 2; ++seq)
	{
		vif1Regs.num = 1;
		vu1Thread.VifUnpack(vif1, vif1Regs, reinterpret_cast<const u8*>(&seq), sizeof(seq));
	}

	u128 expected_row;
	expected_row.lo = 0x0123456789abcdefULL;
	expected_row.hi = 0xfedcba9876543210ULL;
	vif1.MaskRow = expected_row;
	vu1Thread.WriteRow(vif1);

	EXPECT_TRUE(WaitUntil([this]() {
		return recorder.count.load(std::memory_order_acquire) == 2 && vu1Thread.IsDone();
	}));
	EXPECT_EQ(std::memcmp(&vu1Thread.vif.MaskRow, &expected_row, sizeof(u128)), 0);
	EXPECT_FALSE(recorder.data_error.load(std::memory_order_acquire));
}

TEST_F(MTVUThread, EmptyTransferLeavesWorkerAlone)
{
	u32 cmd = MakeNoopCmd();
	EXPECT_TRUE(VIF1transfer(&cmd, 1, true));

	std::this_thread::sleep_for(kSleepWait);
	EXPECT_EQ(recorder.count.load(std::memory_order_acquire), 0u);
	EXPECT_TRUE(vu1Thread.IsDone());
}

TEST_F(MTVUThread, RingWrapKeepsOrderAndData)
{
	recorder.Reset(true);

	// 256 transfers * 60,000 u32s = 61,440,000 bytes (> 3 * 16 MB ring).
	constexpr u32 kTransfers = 256;
	constexpr u32 kPayloadWords = 60000;
	std::vector<u32> words(1 + kPayloadWords);

	for (u32 seq = 0; seq < kTransfers; ++seq)
	{
		words[0] = MakeUnpackCmd(1, kPayloadWords);
		words[1] = seq;
		words[2] = kPayloadWords;
		for (u32 i = 2; i < kPayloadWords; ++i)
			words[1 + i] = PatternWord(seq, i);

		ASSERT_TRUE(VIF1transfer(words.data(), static_cast<int>(words.size()), true));
	}

	EXPECT_TRUE(WaitUntil([this]() {
		return recorder.count.load(std::memory_order_acquire) == kTransfers && vu1Thread.IsDone();
	}));
	EXPECT_FALSE(recorder.data_error.load(std::memory_order_acquire));
}

TEST_F(MTVUThread, ReopenAfterReset)
{
	const u32 seq0 = 0;
	vif1Regs.num = 1;
	vu1Thread.VifUnpack(vif1, vif1Regs, reinterpret_cast<const u8*>(&seq0), sizeof(seq0));

	ASSERT_TRUE(WaitVUWatched());
	EXPECT_EQ(recorder.count.load(std::memory_order_acquire), 1u);

	vu1Thread.Close();
	recorder.Reset(false);
	vu1Thread.Open();
	SleepAfterDrain();

	u32 words[2] = {MakeUnpackCmd(1, 1), 0};
	ASSERT_TRUE(VIF1transfer(words, 2, true));

	EXPECT_TRUE(WaitUntil([this]() {
		return recorder.count.load(std::memory_order_acquire) == 1 && vu1Thread.IsDone();
	}));
	EXPECT_FALSE(recorder.data_error.load(std::memory_order_acquire));
}

TEST_F(MTVUThread, StressTransfers)
{
	constexpr u32 kTransfers = 300000;
	std::mt19937 rng(0xC167u);
	std::vector<u32> words;
	words.reserve(16);

	u64 total_sent = 0;
	for (u32 t = 0; t < kTransfers; ++t)
	{
		const u32 unpacks = static_cast<u32>(rng() % 9u);
		words.clear();
		if (unpacks == 0)
		{
			words.push_back(MakeNoopCmd());
		}
		else
		{
			for (u32 u = 0; u < unpacks; ++u)
			{
				words.push_back(MakeUnpackCmd(1, 1));
				words.push_back(static_cast<u32>(total_sent++));
			}
		}

		ASSERT_TRUE(VIF1transfer(words.data(), static_cast<int>(words.size()), true));

		// Check 4095 before 255 because (t & 4095u) == 4095u implies (t & 255u) == 255u.
		if ((t & 4095u) == 4095u)
		{
			ASSERT_TRUE(WaitUntil([this, total_sent]() {
				return recorder.count.load(std::memory_order_acquire) == total_sent;
			}));
		}
		else if ((t & 255u) == 255u)
		{
			ASSERT_TRUE(WaitVUWatched());
			ASSERT_EQ(recorder.count.load(std::memory_order_acquire), total_sent);
		}
	}

	EXPECT_TRUE(WaitUntil([this, total_sent]() {
		return recorder.count.load(std::memory_order_acquire) == total_sent && vu1Thread.IsDone();
	}));
	EXPECT_FALSE(recorder.data_error.load(std::memory_order_acquire));
}
