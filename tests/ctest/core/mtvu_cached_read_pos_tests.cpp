// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include <gtest/gtest.h>

#include "pcsx2/MTVU.h"
#include "pcsx2/Vif.h"
#include "pcsx2/Vif_Dma.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <random>
#include <string>
#include <thread>
#include <vector>

namespace MTVUThreadTest
{
	using UnpackCallback = void (*)(const u8* data, u32 num, bool isFill);
	void SetUnpackCallback(UnpackCallback cb);
} // namespace MTVUThreadTest

namespace
{
	constexpr s32 kRingSize = 4 * 1024 * 1024;
	constexpr s32 kMarginWords = _4kb;
	constexpr std::chrono::seconds kWatchdogTimeout(5);
	constexpr std::chrono::milliseconds kSleepWait(50);

	constexpr u32 SizeU32(u32 x)
	{
		return (x + 3) >> 2;
	}

	constexpr u32 PatternWord(u32 seq, u32 word_index)
	{
		return (seq * 0x9e3779b9u) ^ (word_index * 0x85ebca6bu);
	}

	template <typename Tag, typename Tag::type Member>
	struct PrivateMember
	{
		friend typename Tag::type GetMember(Tag) { return Member; }
	};

	struct WritePosTag
	{
		using type = int VU_Thread::*;
		friend type GetMember(WritePosTag);
	};
	template struct PrivateMember<WritePosTag, &VU_Thread::m_write_pos>;

#if MTVU_CACHED_READ_POS
	struct CachedReadPosTag
	{
		using type = int VU_Thread::*;
		friend type GetMember(CachedReadPosTag);
	};
	template struct PrivateMember<CachedReadPosTag, &VU_Thread::m_cached_read_pos>;

	struct ReaderLapsBehindTag
	{
		using type = int VU_Thread::*;
		friend type GetMember(ReaderLapsBehindTag);
	};
	template struct PrivateMember<ReaderLapsBehindTag, &VU_Thread::m_reader_laps_behind>;
#endif

	struct AtoReadPosTag
	{
		using type = std::atomic<int> VU_Thread::*;
		friend type GetMember(AtoReadPosTag);
	};
	template struct PrivateMember<AtoReadPosTag, &VU_Thread::m_ato_read_pos>;

	struct SemaEventTag
	{
		using type = Threading::WorkSema VU_Thread::*;
		friend type GetMember(SemaEventTag);
	};
	template struct PrivateMember<SemaEventTag, &VU_Thread::semaEvent>;

	struct ReserveSpaceTag
	{
		using type = void (VU_Thread::*)(s32);
		friend type GetMember(ReserveSpaceTag);
	};
	template struct PrivateMember<ReserveSpaceTag, &VU_Thread::ReserveSpace>;

	int& WritePos()
	{
		return vu1Thread.*GetMember(WritePosTag{});
	}

#if MTVU_CACHED_READ_POS
	int& CachedReadPos()
	{
		return vu1Thread.*GetMember(CachedReadPosTag{});
	}

	int& ReaderLapsBehind()
	{
		return vu1Thread.*GetMember(ReaderLapsBehindTag{});
	}
#endif

	std::atomic<int>& SharedReadPosAtomic()
	{
		return vu1Thread.*GetMember(AtoReadPosTag{});
	}

	Threading::WorkSema& SemaEvent()
	{
		return vu1Thread.*GetMember(SemaEventTag{});
	}

	void SetSharedReadPos(int pos)
	{
		SharedReadPosAtomic().store(pos, std::memory_order_release);
	}

	int LoadSharedReadPos()
	{
		return SharedReadPosAtomic().load(std::memory_order_acquire);
	}

	void CallReserveSpace(s32 size)
	{
		(vu1Thread.*GetMember(ReserveSpaceTag{}))(size);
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
					const u32 seq_hash = seq * 0x9e3779b9u;
					for (u32 i = 2; i < payload_words; ++i)
					{
						u32 word = 0;
						std::memcpy(&word, data + i * sizeof(u32), sizeof(word));
						if (word != (seq_hash ^ (i * 0x85ebca6bu)))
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
	std::atomic<bool> g_unpack_gate{true};
	std::atomic<bool> g_random_worker_sleep{false};
	std::mt19937 g_worker_rng{0x5A17C0DEu};

	void OnUnpack(const u8* data, u32 num, bool isFill)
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

		if (g_random_worker_sleep.load(std::memory_order_relaxed))
		{
			if ((g_worker_rng() & 63u) == 0u && LoadSharedReadPos() != 0)
			{
				const u32 us = static_cast<u32>(g_worker_rng() % 2001u);
				if (us > 0)
					std::this_thread::sleep_for(std::chrono::microseconds(us));
			}
		}

		if (g_active_recorder)
			g_active_recorder->Record(data, num, isFill);
	}

	class ScopedWaitWatchdog
	{
	public:
		explicit ScopedWaitWatchdog(const char* message = "Wait timed out after 5s (lost wake-up)", void (*on_timeout)() = nullptr)
			: m_on_timeout(on_timeout)
		{
			m_thread = std::thread([this, message]() {
				std::unique_lock<std::mutex> lock(m_mutex);
				if (!m_cv.wait_for(lock, kWatchdogTimeout, [this]() { return m_done; }))
				{
					m_timed_out.store(true, std::memory_order_release);
					ADD_FAILURE() << message;
					if (m_on_timeout)
						m_on_timeout();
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
		void (*m_on_timeout)() = nullptr;
		std::thread m_thread;
	};

	class MTVUCachedReadPos : public ::testing::Test
	{
	protected:
		UnpackRecorder recorder;

		void SetUp() override
		{
			vif1 = {};
			vif1Regs = {};
			g_vif1Cycles = 0;
			g_unpack_gate.store(true, std::memory_order_release);
			g_random_worker_sleep.store(false, std::memory_order_release);
			g_worker_rng.seed(0x5A17C0DEu);
			recorder.Reset(false);
			g_active_recorder = &recorder;
			MTVUThreadTest::SetUnpackCallback(&OnUnpack);
			vu1Thread.Reset();
		}

		void TearDown() override
		{
			g_unpack_gate.store(true, std::memory_order_release);
			g_random_worker_sleep.store(false, std::memory_order_release);
			if (vu1Thread.IsOpen())
			{
				if (!WaitUntil([]() { return vu1Thread.IsDone(); }))
				{
					ADD_FAILURE() << "Worker did not drain ring before TearDown";
					vu1Thread.KickStart();
				}
				vu1Thread.Close();
			}
			MTVUThreadTest::SetUnpackCallback(nullptr);
			g_active_recorder = nullptr;
			vu1Thread.Reset();
		}

		void OpenWorker()
		{
			vu1Thread.Open();
			SleepAfterDrain();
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

		void SleepAfterDrain()
		{
			ASSERT_TRUE(WaitUntil([]() { return vu1Thread.IsDone(); }));
			std::this_thread::sleep_for(kSleepWait);
		}

		void FlushKickIfDeferred()
		{
#if MTVU_NOTIFY_PER_TRANSFER
			vu1Thread.FlushKick();
#else
			vu1Thread.KickStart();
#endif
		}
	};
} // namespace

#if MTVU_CACHED_READ_POS
TEST_F(MTVUCachedReadPos, FastPathKeepsCachedPosition)
{
	CachedReadPos() = 50000;
	WritePos() = 1000;
	ReaderLapsBehind() = 1;
	SetSharedReadPos(20000);

	CallReserveSpace(10);

	EXPECT_EQ(CachedReadPos(), 50000);
	EXPECT_EQ(WritePos(), 1000);
}

TEST_F(MTVUCachedReadPos, MarginIsKept)
{
	constexpr s32 write = 1000;
	constexpr s32 size = 10;

	WritePos() = write;
	CachedReadPos() = write + size + kMarginWords;
	ReaderLapsBehind() = 1;
	SetSharedReadPos(100000);
	CallReserveSpace(size);
	EXPECT_EQ(CachedReadPos(), 100000);

	WritePos() = write;
	CachedReadPos() = write + size + kMarginWords + 1;
	ReaderLapsBehind() = 1;
	SetSharedReadPos(100000);
	CallReserveSpace(size);
	EXPECT_EQ(CachedReadPos(), write + size + kMarginWords + 1);
}

TEST_F(MTVUCachedReadPos, SameLapNeedsNoReload)
{
	CachedReadPos() = 500;
	WritePos() = 1000;
	ReaderLapsBehind() = 0;
	SetSharedReadPos(700);
	CallReserveSpace(10);
	EXPECT_EQ(CachedReadPos(), 500);

	CachedReadPos() = 1000;
	WritePos() = 1000;
	ReaderLapsBehind() = 0;
	SetSharedReadPos(900);
	CallReserveSpace(10);
	EXPECT_EQ(CachedReadPos(), 1000);
}

TEST_F(MTVUCachedReadPos, WrapReloadsCachedPosition)
{
	WritePos() = kRingSize - 10;
	CachedReadPos() = 0;
	ReaderLapsBehind() = 0;
	SetSharedReadPos(100000);

	CallReserveSpace(100);

	EXPECT_EQ(WritePos(), 0);
	EXPECT_EQ(CachedReadPos(), 100000);
	EXPECT_EQ(ReaderLapsBehind(), 1);
}

TEST_F(MTVUCachedReadPos, WrapWithCachedPositionOfOldLap)
{
	WritePos() = kRingSize - 10;
	CachedReadPos() = 200000;
	ReaderLapsBehind() = 0;
	SetSharedReadPos(kRingSize - 10);

	CallReserveSpace(100);

	EXPECT_EQ(WritePos(), 0);
	EXPECT_EQ(CachedReadPos(), kRingSize - 10);
	EXPECT_EQ(ReaderLapsBehind(), 1);
}

TEST_F(MTVUCachedReadPos, ReaderAtZeroAfterWrap)
{
	WritePos() = kRingSize - 10;
	CachedReadPos() = 4000;
	ReaderLapsBehind() = 0;
	SetSharedReadPos(0);

	CallReserveSpace(100);
	EXPECT_EQ(WritePos(), 0);
	EXPECT_EQ(CachedReadPos(), 0);
	EXPECT_EQ(ReaderLapsBehind(), 1);

	SetSharedReadPos(100000);
	CallReserveSpace(100);
	EXPECT_EQ(WritePos(), 0);
	EXPECT_EQ(CachedReadPos(), 100000);
	EXPECT_EQ(ReaderLapsBehind(), 1);
}

TEST_F(MTVUCachedReadPos, StaleZeroWaitsForReader)
{
	WritePos() = kRingSize - 10;
	CachedReadPos() = 4000;
	ReaderLapsBehind() = 0;
	SetSharedReadPos(0);

	CallReserveSpace(100);
	ASSERT_EQ(WritePos(), 0);
	ASSERT_EQ(CachedReadPos(), 0);
	ASSERT_EQ(ReaderLapsBehind(), 1);

	SetSharedReadPos(5000);
	std::atomic<bool> released{false};
	std::thread helper([&released]() {
		std::this_thread::sleep_for(kSleepWait);
		released.store(true, std::memory_order_release);
		SetSharedReadPos(60000);
	});

	bool timed_out = false;
	{
		ScopedWaitWatchdog watchdog("StaleZeroWaitsForReader timed out after 5s", []() {
			SetSharedReadPos(60000);
		});
		CallReserveSpace(10000);
		EXPECT_TRUE(released.load(std::memory_order_acquire));
		timed_out = watchdog.TimedOut();
	}
	helper.join();

	EXPECT_FALSE(timed_out);
	EXPECT_EQ(CachedReadPos(), 60000);
	EXPECT_EQ(ReaderLapsBehind(), 1);
}

TEST_F(MTVUCachedReadPos, OldLapPositionBehindWriterWaits)
{
	WritePos() = kRingSize - 10;
	CachedReadPos() = 4000;
	ReaderLapsBehind() = 0;
	SetSharedReadPos(0);

	CallReserveSpace(100);
	ASSERT_EQ(WritePos(), 0);
	ASSERT_EQ(CachedReadPos(), 0);
	ASSERT_EQ(ReaderLapsBehind(), 1);

	WritePos() = 10;
	SetSharedReadPos(5);
	CallReserveSpace(5);
	ASSERT_EQ(CachedReadPos(), 5);
	ASSERT_EQ(ReaderLapsBehind(), 1);

	SetSharedReadPos(1005);
	std::atomic<bool> released{false};
	std::thread helper([&released]() {
		std::this_thread::sleep_for(kSleepWait);
		released.store(true, std::memory_order_release);
		SetSharedReadPos(60000);
	});

	bool timed_out = false;
	{
		ScopedWaitWatchdog watchdog("OldLapPositionBehindWriterWaits timed out after 5s", []() {
			SetSharedReadPos(60000);
		});
		CallReserveSpace(1000);
		EXPECT_TRUE(released.load(std::memory_order_acquire));
		timed_out = watchdog.TimedOut();
	}
	helper.join();

	EXPECT_FALSE(timed_out);
	EXPECT_EQ(CachedReadPos(), 60000);
	EXPECT_EQ(ReaderLapsBehind(), 1);
}

TEST_F(MTVUCachedReadPos, ReaderWrapIsSeen)
{
	WritePos() = kRingSize - 10;
	CachedReadPos() = 0;
	ReaderLapsBehind() = 0;
	SetSharedReadPos(100000);

	CallReserveSpace(100);
	ASSERT_EQ(WritePos(), 0);
	ASSERT_EQ(CachedReadPos(), 100000);
	ASSERT_EQ(ReaderLapsBehind(), 1);

	SetSharedReadPos(50);
	WritePos() = 99990;
	CallReserveSpace(100);
	EXPECT_EQ(CachedReadPos(), 50);
	EXPECT_EQ(ReaderLapsBehind(), 0);

	SetSharedReadPos(60);
	CallReserveSpace(100);
	EXPECT_EQ(CachedReadPos(), 50);
	EXPECT_EQ(ReaderLapsBehind(), 0);

	SetSharedReadPos(0);
	WritePos() = kRingSize - 10;
	CallReserveSpace(100);
	EXPECT_EQ(WritePos(), 0);
	EXPECT_EQ(CachedReadPos(), 0);
	EXPECT_EQ(ReaderLapsBehind(), 1);
}

TEST_F(MTVUCachedReadPos, TwoLapsBehindAlwaysLooks)
{
	ReaderLapsBehind() = 1;
	CachedReadPos() = 60000;
	SetSharedReadPos(60000);
	WritePos() = kRingSize - 10;

	CallReserveSpace(100);
	ASSERT_EQ(WritePos(), 0);
	ASSERT_EQ(CachedReadPos(), 60000);
	ASSERT_EQ(ReaderLapsBehind(), 2);

	SetSharedReadPos(5);
	WritePos() = 10;
	CallReserveSpace(1000);
	ASSERT_EQ(CachedReadPos(), 5);
	ASSERT_EQ(ReaderLapsBehind(), 1);

	SetSharedReadPos(1005);
	std::atomic<bool> released{false};
	std::thread helper([&released]() {
		std::this_thread::sleep_for(kSleepWait);
		released.store(true, std::memory_order_release);
		SetSharedReadPos(60000);
	});

	bool timed_out = false;
	{
		ScopedWaitWatchdog watchdog("TwoLapsBehindAlwaysLooks timed out after 5s", []() {
			SetSharedReadPos(60000);
		});
		CallReserveSpace(1000);
		EXPECT_TRUE(released.load(std::memory_order_acquire));
		timed_out = watchdog.TimedOut();
	}
	helper.join();

	EXPECT_FALSE(timed_out);
	EXPECT_EQ(CachedReadPos(), 60000);
	EXPECT_EQ(ReaderLapsBehind(), 1);
}

TEST_F(MTVUCachedReadPos, ReaderThatKeepsUpReloadsTwicePerLap)
{
	constexpr s32 kPacketWords = 5000;
	constexpr u64 kLaps = 4;

	u64 lap = 0;
	u64 reloads = 0;
	u64 later_laps = 0;

	while (lap < kLaps)
	{
		const s32 w_before = WritePos();
		if (w_before + kPacketWords > (kRingSize - 1))
		{
			++lap;
			if (lap == kLaps)
				break;
			++later_laps;
		}

		SetSharedReadPos(w_before);
		const s32 prev_cached = CachedReadPos();
		CallReserveSpace(kPacketWords);
		if (lap > 0 && CachedReadPos() != prev_cached)
			++reloads;
		WritePos() += kPacketWords;
	}

	ASSERT_EQ(later_laps, kLaps - 1);
	EXPECT_EQ(reloads, later_laps * 2);
	std::printf("keeping_up reloads=%llu laps=%llu\n",
		static_cast<unsigned long long>(reloads),
		static_cast<unsigned long long>(later_laps));
}

TEST_F(MTVUCachedReadPos, ResetClearsCachedPosition)
{
	CachedReadPos() = 1234;
	ReaderLapsBehind() = 1;
	vu1Thread.Reset();
	EXPECT_EQ(CachedReadPos(), 0);
	EXPECT_EQ(ReaderLapsBehind(), 0);
}

TEST_F(MTVUCachedReadPos, FullRingWaitsAndReloads)
{
	OpenWorker();

	const u32 prime_seq = 0;
	vif1Regs.num = 1;
	vu1Thread.VifUnpack(vif1, vif1Regs, reinterpret_cast<const u8*>(&prime_seq), sizeof(prime_seq));
	FlushKickIfDeferred();
	SleepAfterDrain();
	ASSERT_EQ(recorder.count.load(std::memory_order_acquire), 1u);

	recorder.Reset(true);

	constexpr u32 kTransfers = 140;
	constexpr u32 kPayloadWords = 60000;
	std::vector<u32> payload(kPayloadWords, 0);

	g_unpack_gate.store(false, std::memory_order_release);
	std::thread helper([]() {
		std::this_thread::sleep_for(kSleepWait);
		g_unpack_gate.store(true, std::memory_order_release);
	});

	u32 cached_changes = 0;
	bool timed_out = false;
	{
		ScopedWaitWatchdog watchdog("FullRingWaitsAndReloads timed out after 5s", []() {
			SemaEvent().NotifyOfWork();
		});
		for (u32 seq = 0; seq < kTransfers; ++seq)
		{
			payload[0] = seq;
			payload[1] = kPayloadWords;
			for (u32 i = 2; i < kPayloadWords; ++i)
				payload[i] = PatternWord(seq, i);

			const int prev_cached = CachedReadPos();
			vif1Regs.num = 1;
			vu1Thread.VifUnpack(vif1, vif1Regs, reinterpret_cast<const u8*>(payload.data()), kPayloadWords * sizeof(u32));
			if (CachedReadPos() != prev_cached)
				++cached_changes;
		}
		timed_out = watchdog.TimedOut();
	}
	helper.join();

	ASSERT_FALSE(timed_out);
	EXPECT_GE(cached_changes, 2u);

	FlushKickIfDeferred();
	ASSERT_TRUE(WaitUntil([this]() {
		return recorder.count.load(std::memory_order_acquire) == kTransfers && vu1Thread.IsDone();
	}));
	EXPECT_FALSE(recorder.data_error.load(std::memory_order_acquire));
}

TEST_F(MTVUCachedReadPos, DrainedWorkerStaysInLap)
{
	OpenWorker();
	recorder.Reset(true);

	constexpr u32 kPayloadWords = 5000;
	std::vector<u32> payload(kPayloadWords, 0);

	const u32 vif_copy_size = static_cast<u32>(reinterpret_cast<uptr>(&vif1.StructEnd) - reinterpret_cast<uptr>(&vif1.tag));
	const s32 header_words = static_cast<s32>(1 + SizeU32(vif_copy_size) + SizeU32(sizeof(VIFregistersMTVU)) + 1);
	const s32 packet_words = header_words + static_cast<s32>(kPayloadWords);

	u64 total_words = 0;
	u64 wraps = 0;
	u32 seq = 0;

	while (total_words < 4ULL * static_cast<u64>(kRingSize))
	{
		payload[0] = seq;
		payload[1] = kPayloadWords;
		for (u32 i = 2; i < kPayloadWords; ++i)
			payload[i] = PatternWord(seq, i);

		const s32 w_before = WritePos();
		if (w_before + packet_words > (kRingSize - 1))
		{
			ASSERT_EQ(ReaderLapsBehind(), 0);
			++wraps;
		}

		vif1Regs.num = 1;
		vu1Thread.VifUnpack(vif1, vif1Regs, reinterpret_cast<const u8*>(payload.data()), kPayloadWords * sizeof(u32));
		FlushKickIfDeferred();
		vu1Thread.WaitVU();

		total_words += static_cast<u64>(packet_words);
		++seq;
	}

	EXPECT_GE(wraps, 3u);
	EXPECT_EQ(recorder.count.load(std::memory_order_acquire), seq);
	EXPECT_FALSE(recorder.data_error.load(std::memory_order_acquire));
}
#endif

TEST_F(MTVUCachedReadPos, StressRandomSizes)
{
	OpenWorker();
	recorder.Reset(true);

	constexpr u32 kMaxPayloadWords = 60000;
	std::vector<u32> pattern_base(kMaxPayloadWords);
	for (u32 i = 0; i < kMaxPayloadWords; ++i)
		pattern_base[i] = i * 0x85ebca6bu;

	std::vector<u32> payload(kMaxPayloadWords);
	std::mt19937 rng(0xC168u);

	const u32 vif_copy_size = static_cast<u32>(reinterpret_cast<uptr>(&vif1.StructEnd) - reinterpret_cast<uptr>(&vif1.tag));
	const s32 header_words = static_cast<s32>(1 + SizeU32(vif_copy_size) + SizeU32(sizeof(VIFregistersMTVU)) + 1);

	g_random_worker_sleep.store(true, std::memory_order_release);

	u64 total_words = 0;
	u64 reservations = 0;
	u64 wraps = 0;
#if MTVU_CACHED_READ_POS
	u64 reloading_reservations = 0;
#endif
	u32 seq = 0;
	bool margin_failed = false;

	while (total_words < 24ULL * static_cast<u64>(kRingSize))
	{
		const u32 payload_words = ((rng() & 3u) == 0u) ? (1000u + static_cast<u32>(rng() % (kMaxPayloadWords - 1000u + 1u))) : (2u + static_cast<u32>(rng() % (64u - 2u + 1u)));

		payload[0] = seq;
		payload[1] = payload_words;
		const u32 seq_hash = seq * 0x9e3779b9u;
		for (u32 i = 2; i < payload_words; ++i)
			payload[i] = seq_hash ^ pattern_base[i];

		const s32 packet_words = header_words + static_cast<s32>(payload_words);
		const s32 w_before = WritePos();
		const bool is_wrap = (w_before + packet_words > (kRingSize - 1));
		if (is_wrap)
			++wraps;

		// Existing limit: when the ring wraps while the reader still stands at position 0
		// with a whole unread lap behind it, read and write positions are equal and the ring
		// looks empty, with the switch at either value. StaleZeroWaitsForReader covers the
		// cached copy in that state.
		if (is_wrap && LoadSharedReadPos() == 0)
		{
			FlushKickIfDeferred();
			ASSERT_TRUE(WaitUntil([]() { return LoadSharedReadPos() != 0; }));
		}

#if MTVU_CACHED_READ_POS
		const s32 c_before = CachedReadPos();
		if (is_wrap || ReaderLapsBehind() > 1 || (ReaderLapsBehind() == 1 && c_before <= w_before + packet_words + kMarginWords))
			++reloading_reservations;
#endif

		vif1Regs.num = 1;
		vu1Thread.VifUnpack(vif1, vif1Regs, reinterpret_cast<const u8*>(payload.data()), payload_words * sizeof(u32));
		++reservations;
		// Flush at the end of each 8-unpack batch, matching how a VIF1 transfer finishes.
		if ((reservations & 7u) == 0u)
			FlushKickIfDeferred();
		total_words += static_cast<u64>(packet_words);
		++seq;

		const s32 w = WritePos();
		const s32 r = LoadSharedReadPos();
		if (r > w && (r - w) <= kMarginWords)
		{
			if (!margin_failed)
			{
				margin_failed = true;
				ADD_FAILURE() << "Margin violated: w=" << w << " r=" << r;
			}
		}
	}

	FlushKickIfDeferred();
	ASSERT_TRUE(WaitUntil([this, seq]() {
		return recorder.count.load(std::memory_order_acquire) == seq && vu1Thread.IsDone();
	}));
	EXPECT_FALSE(recorder.data_error.load(std::memory_order_acquire));

#if MTVU_CACHED_READ_POS
	const u64 laps = total_words / static_cast<u64>(kRingSize);
	const double per_lap = static_cast<double>(reloading_reservations) / static_cast<double>(laps);
	char rate_buf[32];
	std::snprintf(rate_buf, sizeof(rate_buf), "%.2f", per_lap);

	RecordProperty("reloading_reservations", std::to_string(reloading_reservations));
	RecordProperty("wraps", std::to_string(wraps));
	RecordProperty("laps", std::to_string(laps));
	RecordProperty("reservations", std::to_string(reservations));
	RecordProperty("per_lap", rate_buf);
	std::printf("reloading_reservations=%llu wraps=%llu laps=%llu reservations=%llu per_lap=%s\n",
		static_cast<unsigned long long>(reloading_reservations),
		static_cast<unsigned long long>(wraps),
		static_cast<unsigned long long>(laps),
		static_cast<unsigned long long>(reservations),
		rate_buf);

	EXPECT_GE(reloading_reservations, wraps);
	EXPECT_GE(reloading_reservations, laps);
	// The reload rate depends on scheduling here; ReaderThatKeepsUpReloadsTwicePerLap checks it exactly.
#endif
}
