// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include <gtest/gtest.h>

#include "MTVUPendingKick.h"
#include "common/Threading.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <random>
#include <thread>

namespace
{
	inline void WaitWorker(Threading::WorkSema& sema)
	{
#if MTVU_NOTIFY_ONLY_WHEN_NEEDED
		sema.WaitForWorkFenced();
#else
		sema.WaitForWork();
#endif
	}

	bool WaitForFlag(const std::atomic<bool>& flag, std::chrono::milliseconds timeout)
	{
		const auto deadline = std::chrono::steady_clock::now() + timeout;
		while (!flag.load(std::memory_order_acquire))
		{
			if (std::chrono::steady_clock::now() >= deadline)
				return false;
			std::this_thread::sleep_for(std::chrono::milliseconds(5));
		}
		return true;
	}
} // namespace

TEST(MTVUPendingKick, KickClearsPending)
{
	Threading::WorkSema sema;
	std::atomic<bool> entered{false};
	std::atomic<bool> woke{false};

	std::thread worker([&]() {
		entered.store(true, std::memory_order_release);
		WaitWorker(sema);
		woke.store(true, std::memory_order_release);
	});

	if (!WaitForFlag(entered, std::chrono::seconds(2)))
	{
		ADD_FAILURE() << "worker thread did not start";
		sema.NotifyOfWork();
		worker.join();
		return;
	}

	std::this_thread::sleep_for(std::chrono::milliseconds(50));

	bool pending = true;
	MTVUPendingKick::Kick(sema, pending);
	EXPECT_FALSE(pending);

	const bool did_wake = WaitForFlag(woke, std::chrono::seconds(2));
	if (!did_wake)
		sema.NotifyOfWork();
	worker.join();
	EXPECT_TRUE(did_wake);

	bool already_clear = false;
	MTVUPendingKick::Kick(sema, already_clear);
	EXPECT_FALSE(already_clear);
}

TEST(MTVUPendingKick, DeferSetsPendingAndDoesNotWake)
{
	Threading::WorkSema sema;
	std::atomic<bool> entered{false};
	std::atomic<bool> woke{false};

	std::thread worker([&]() {
		entered.store(true, std::memory_order_release);
		WaitWorker(sema);
		woke.store(true, std::memory_order_release);
	});

	if (!WaitForFlag(entered, std::chrono::seconds(2)))
	{
		ADD_FAILURE() << "worker thread did not start";
		sema.NotifyOfWork();
		worker.join();
		return;
	}

	std::this_thread::sleep_for(std::chrono::milliseconds(50));

	bool pending = false;
	MTVUPendingKick::Defer(pending);
	EXPECT_TRUE(pending);

	std::this_thread::sleep_for(std::chrono::milliseconds(50));
	EXPECT_FALSE(woke.load(std::memory_order_acquire));

	MTVUPendingKick::Kick(sema, pending);
	EXPECT_FALSE(pending);

	const bool did_wake = WaitForFlag(woke, std::chrono::seconds(2));
	if (!did_wake)
		sema.NotifyOfWork();
	worker.join();
	EXPECT_TRUE(did_wake);
}

TEST(MTVUPendingKick, FlushWakesOnlyWhenPending)
{
	Threading::WorkSema sema;
	std::atomic<bool> entered{false};
	std::atomic<bool> woke{false};

	std::thread worker([&]() {
		entered.store(true, std::memory_order_release);
		WaitWorker(sema);
		woke.store(true, std::memory_order_release);
	});

	if (!WaitForFlag(entered, std::chrono::seconds(2)))
	{
		ADD_FAILURE() << "worker thread did not start";
		sema.NotifyOfWork();
		worker.join();
		return;
	}

	std::this_thread::sleep_for(std::chrono::milliseconds(50));

	bool pending = false;
	MTVUPendingKick::Flush(sema, pending);
	EXPECT_FALSE(pending);

	std::this_thread::sleep_for(std::chrono::milliseconds(50));
	EXPECT_FALSE(woke.load(std::memory_order_acquire));

	MTVUPendingKick::Defer(pending);
	EXPECT_TRUE(pending);

	MTVUPendingKick::Flush(sema, pending);
	EXPECT_FALSE(pending);

	const bool did_wake = WaitForFlag(woke, std::chrono::seconds(2));
	if (!did_wake)
		sema.NotifyOfWork();
	worker.join();
	EXPECT_TRUE(did_wake);
}

TEST(MTVUPendingKick, WaitForEmptyFlushesSleepingWorker)
{
	Threading::WorkSema sema;
	std::atomic<bool> entered{false};
	std::atomic<bool> stop{false};
	std::atomic<uint64_t> written{0};
	std::atomic<uint64_t> consumed{0};

	std::thread worker([&]() {
		entered.store(true, std::memory_order_release);
		for (;;)
		{
			WaitWorker(sema);
			if (stop.load(std::memory_order_acquire))
				break;
			uint64_t w;
			while ((w = written.load(std::memory_order_acquire)) != consumed.load(std::memory_order_relaxed))
				consumed.store(w, std::memory_order_release);
		}
	});

	if (!WaitForFlag(entered, std::chrono::seconds(2)))
	{
		ADD_FAILURE() << "worker thread did not start";
		stop.store(true, std::memory_order_release);
		sema.NotifyOfWork();
		worker.join();
		return;
	}

	// Let the worker transition to STATE_SLEEPING before publishing deferred work.
	std::this_thread::sleep_for(std::chrono::milliseconds(100));

	bool pending = false;
	written.store(1, std::memory_order_release);
	MTVUPendingKick::Defer(pending);
	EXPECT_TRUE(pending);

	const bool ok = MTVUPendingKick::WaitForEmpty(sema, pending);
	EXPECT_TRUE(ok);
	EXPECT_FALSE(pending);
	EXPECT_EQ(consumed.load(std::memory_order_acquire), 1u);

	stop.store(true, std::memory_order_release);
	sema.NotifyOfWork();
	worker.join();
}

TEST(MTVUPendingKick, StressBatches)
{
	constexpr uint64_t kBatches = 10'000'000;
	constexpr uint64_t kWatchdogInterval = 4096;

	Threading::WorkSema sema;
	std::atomic<uint64_t> written{0};
	std::atomic<uint64_t> consumed{0};
	std::atomic<bool> stop{false};

	std::thread worker([&]() {
		for (;;)
		{
			WaitWorker(sema);
			if (stop.load(std::memory_order_acquire))
				break;
			uint64_t w;
			while ((w = written.load(std::memory_order_acquire)) != consumed.load(std::memory_order_relaxed))
				consumed.store(w, std::memory_order_release);
		}
	});

	std::mt19937 rng(167);
	std::uniform_int_distribution<uint32_t> batch_size_dist(1, 8);
	std::uniform_int_distribution<uint32_t> wait_empty_dist(0, 1023);

	bool pending = false;
	uint64_t total_written = 0;
	bool failed = false;

	auto wait_consumed = [&](uint64_t target, uint64_t batch) -> bool {
		const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(1);
		while (consumed.load(std::memory_order_acquire) != target)
		{
			if (std::chrono::steady_clock::now() >= deadline)
			{
				ADD_FAILURE() << "Watchdog fired at batch=" << batch
							  << " written=" << written.load(std::memory_order_relaxed)
							  << " consumed=" << consumed.load(std::memory_order_relaxed);
				return false;
			}
		}
		return true;
	};

	for (uint64_t batch = 1; batch <= kBatches && !failed; ++batch)
	{
		const uint32_t count = batch_size_dist(rng);
		const bool do_wait_empty = (wait_empty_dist(rng) == 0);
		const uint32_t wait_empty_at = (count - 1) / 2;

		for (uint32_t c = 0; c < count; ++c)
		{
			++total_written;
			written.store(total_written, std::memory_order_release);
			MTVUPendingKick::Defer(pending);

			if (do_wait_empty && c == wait_empty_at)
			{
				if (!MTVUPendingKick::WaitForEmpty(sema, pending))
				{
					ADD_FAILURE() << "WaitForEmpty returned false at batch=" << batch;
					failed = true;
					break;
				}
				const uint64_t c_val = consumed.load(std::memory_order_acquire);
				if (c_val != total_written)
				{
					ADD_FAILURE() << "WaitForEmpty returned early at batch=" << batch
								  << " written=" << total_written << " consumed=" << c_val;
					failed = true;
					break;
				}
			}
		}

		if (failed)
			break;

		MTVUPendingKick::Flush(sema, pending);

		if ((batch & (kWatchdogInterval - 1)) == 0)
		{
			if (!wait_consumed(total_written, batch))
			{
				failed = true;
				break;
			}
		}
	}

	if (!failed)
		EXPECT_TRUE(wait_consumed(total_written, kBatches));

	stop.store(true, std::memory_order_release);
	sema.NotifyOfWork();
	worker.join();
	EXPECT_FALSE(failed);
}
