// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include <gtest/gtest.h>

#include "MTVURingWrite.h"
#include "Vif.h"
#include "common/Threading.h"

#include <atomic>
#include <chrono>
#include <cstring>
#include <random>
#include <thread>
#include <vector>

#if MTVU_NOTIFY_ONLY_WHEN_NEEDED

TEST(WorkSemaNotifyIfNeeded, PostsSleepingWorker)
{
	Threading::WorkSema sema;
	std::atomic<bool> entered{false};
	std::atomic<bool> returned{false};

	std::thread worker([&]() {
		entered.store(true, std::memory_order_release);
		sema.WaitForWorkFenced();
		returned.store(true, std::memory_order_release);
	});

	const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
	while (!entered.load(std::memory_order_acquire) && std::chrono::steady_clock::now() < deadline)
		std::this_thread::sleep_for(std::chrono::milliseconds(50));
	if (!entered.load(std::memory_order_acquire))
	{
		ADD_FAILURE() << "worker thread did not start";
		sema.NotifyOfWork();
		worker.join();
		return;
	}

	// The worker may still be RUNNING_0 here; NotifyOfWorkIfNeeded() never skips at RUNNING_0 or below, so the test still checks the wake-up path.
	std::this_thread::sleep_for(std::chrono::milliseconds(100));
	sema.NotifyOfWorkIfNeeded();

	const auto wake_deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
	while (!returned.load(std::memory_order_acquire) && std::chrono::steady_clock::now() < wake_deadline)
		std::this_thread::sleep_for(std::chrono::milliseconds(10));

	const bool woke = returned.load(std::memory_order_acquire);
	if (!woke)
		sema.NotifyOfWork();
	worker.join();
	EXPECT_TRUE(woke);
}

TEST(WorkSemaNotifyIfNeeded, StressNoLostWakeup)
{
	constexpr u64 kIterations = 10'000'000;
	constexpr u64 kBlockSize = 1024;

	Threading::WorkSema sema;
	std::atomic<u64> written{0};
	std::atomic<u64> consumed{0};
	std::atomic<bool> stop{false};

	std::thread worker([&]() {
		for (;;)
		{
			sema.WaitForWorkFenced();
			if (stop.load(std::memory_order_acquire))
				break;
			u64 w;
			while ((w = written.load(std::memory_order_acquire)) != consumed.load(std::memory_order_relaxed))
				consumed.store(w, std::memory_order_release);
		}
	});

	std::mt19937 rng(78);
	std::uniform_int_distribution<u32> pause_dist(0, 20);
	bool failed = false;

	auto wait_consumed = [&](u64 target, u64 iter) -> bool {
		const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(1);
		while (consumed.load(std::memory_order_acquire) != target)
		{
			if (std::chrono::steady_clock::now() >= deadline)
			{
				ADD_FAILURE() << "Watchdog fired at i=" << iter
							  << " written=" << written.load(std::memory_order_relaxed)
							  << " consumed=" << consumed.load(std::memory_order_relaxed);
				return false;
			}
		}
		return true;
	};

	for (u64 i = 1; i <= kIterations; ++i)
	{
		written.store(i, std::memory_order_release);
		sema.NotifyOfWorkIfNeeded();

		if ((i & (kBlockSize - 1)) == 0)
		{
			const u32 pause_us = pause_dist(rng);
			if (pause_us > 0)
			{
				const auto until = std::chrono::steady_clock::now() + std::chrono::microseconds(pause_us);
				while (std::chrono::steady_clock::now() < until)
				{
				}
			}
			if (!wait_consumed(i, i))
			{
				failed = true;
				break;
			}
		}
	}

	if (!failed)
		wait_consumed(kIterations, kIterations);

	stop.store(true, std::memory_order_release);
	sema.NotifyOfWork();
	worker.join();
}

#endif

TEST(MTVURingWrite, MatchesSeparateWrites)
{
	constexpr u32 kBufWords = 4096;
	constexpr u32 kCmd = 7; // MTVU_VIF_UNPACK
	constexpr u32 kDataSizes[] = {0, 1, 3, 4, 16, 63, 64, 70, 1024};
	constexpr u32 kSliceSizes[] = {30, 32};

	VIFregisters regs{};
	regs.cycle.cl = 0x12;
	regs.cycle.wl = 0x34;
	regs.cycle.pad[0] = 0x56;
	regs.cycle.pad[1] = 0x78;
	regs.mode = 2u;
	regs.num = 16u;
	regs.mask = 0xAABBCCDDu;
	regs.top = 0x100u;
	regs.itop = 0x200u;

	std::vector<u8> slice(32);
	for (u32 i = 0; i < slice.size(); ++i)
		slice[i] = static_cast<u8>(0x30u + i);

	std::vector<u8> data(1024);
	for (u32 i = 0; i < data.size(); ++i)
		data[i] = static_cast<u8>((i * 37u + 11u) & 0xFFu);

	std::vector<u32> buf_lean(kBufWords);
	std::vector<u32> buf_ref(kBufWords);

	for (u32 slice_size : kSliceSizes)
	{
		for (u32 size : kDataSizes)
		{
			std::memset(buf_lean.data(), 0xA5, buf_lean.size() * sizeof(u32));
			std::memset(buf_ref.data(), 0xA5, buf_ref.size() * sizeof(u32));

			const u32 words_lean = WriteVifUnpackPacket<VIFregistersMTVU>(
				buf_lean.data(), kCmd, slice.data(), slice_size, regs, data.data(), size);

			u32 pos = 0;
			buf_ref[pos++] = kCmd;
			std::memcpy(buf_ref.data() + pos, slice.data(), slice_size);
			pos += (slice_size + 3) >> 2;
			VIFregistersMTVU* r = reinterpret_cast<VIFregistersMTVU*>(buf_ref.data() + pos);
			r->cycle = regs.cycle;
			r->mode = regs.mode;
			r->num = regs.num;
			r->mask = regs.mask;
			r->top = regs.top;
			r->itop = regs.itop;
			pos += (sizeof(VIFregistersMTVU) + 3) >> 2;
			buf_ref[pos++] = size;
			std::memcpy(buf_ref.data() + pos, data.data(), size);
			pos += (size + 3) >> 2;

			EXPECT_EQ(words_lean, pos) << "slice_size=" << slice_size << " size=" << size;
			EXPECT_EQ(std::memcmp(buf_lean.data(), buf_ref.data(), kBufWords * sizeof(u32)), 0)
				<< "slice_size=" << slice_size << " size=" << size;
		}
	}
}
