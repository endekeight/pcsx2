// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include <gtest/gtest.h>

#include "pcsx2/Host/AudioStream.h"
#include "pcsx2/SPU2/NeonMixConfig.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace
{
	class TestAudioStream final : public AudioStream
	{
	public:
		TestAudioStream(u32 sample_rate, const AudioStreamParameters& parameters, bool stretch_enabled)
			: AudioStream(sample_rate, parameters)
		{
			BaseInitialize(&StereoSampleReaderImpl, stretch_enabled);
		}

		void PullFrames(SampleType* out, u32 num_frames)
		{
			ReadFrames(out, num_frames);
		}

#if SPU2_NEON_MIX
		void WaitForIdle()
		{
			WaitForStretchWorkerIdleForTest();
		}

		void StopWorker()
		{
			StopStretchWorkerForTest();
		}

		void HoldWorker(bool hold)
		{
			HoldStretchWorkerForTest(hold);
		}
#endif
	};

	AudioStreamParameters MakeDefaultParams()
	{
		AudioStreamParameters params;
		params.expansion_mode = AudioExpansionMode::Disabled;
		params.buffer_ms = 50;
		return params;
	}

	template <typename Fn>
	void RunWithTimeout(const char* test_name, Fn&& fn)
	{
		std::mutex m;
		std::condition_variable cv;
		bool done = false;

		std::thread t([&]() {
			fn();
			{
				std::lock_guard<std::mutex> lock(m);
				done = true;
			}
			cv.notify_one();
		});

		{
			std::unique_lock<std::mutex> lock(m);
			if (!cv.wait_for(lock, std::chrono::seconds(10), [&]() { return done; }))
			{
				std::fprintf(stderr, "TIMEOUT: %s exceeded 10s watchdog\n", test_name);
				std::fflush(stderr);
				std::_Exit(1);
			}
		}

		t.join();
	}

	void FillRampChunk(AudioStream::SampleType* chunk, u32 start_frame)
	{
		for (u32 i = 0; i < AudioStream::CHUNK_SIZE; i++)
		{
			const float val = static_cast<float>(start_frame + i) * 1e-4f;
			chunk[i * AudioStream::NUM_INPUT_CHANNELS + 0] = val;
			chunk[i * AudioStream::NUM_INPUT_CHANNELS + 1] = val;
		}
	}

#if SPU2_NEON_MIX
	void FillStereoChunk(AudioStream::SampleType* chunk, u32 start_frame)
	{
		for (u32 i = 0; i < AudioStream::CHUNK_SIZE; i++)
		{
			const u32 idx = start_frame + i;
			const float left = static_cast<float>(idx) * 1e-4f;
			const float right = -static_cast<float>(idx) * 1e-4f + 0.25f * std::sin(static_cast<float>(idx) * 0.05f);
			chunk[i * AudioStream::NUM_INPUT_CHANNELS + 0] = left;
			chunk[i * AudioStream::NUM_INPUT_CHANNELS + 1] = right;
		}
	}

	void AssertStreamsBitIdentical(TestAudioStream& worker_stream, TestAudioStream& sync_stream)
	{
		const u32 buffered_a = worker_stream.GetBufferedFramesRelaxed();
		const u32 buffered_b = sync_stream.GetBufferedFramesRelaxed();
		ASSERT_GT(buffered_a, 0u);
		ASSERT_EQ(buffered_a, buffered_b);

		std::vector<AudioStream::SampleType> out_a(buffered_a * AudioStream::NUM_INPUT_CHANNELS);
		std::vector<AudioStream::SampleType> out_b(buffered_b * AudioStream::NUM_INPUT_CHANNELS);
		worker_stream.PullFrames(out_a.data(), buffered_a);
		sync_stream.PullFrames(out_b.data(), buffered_b);

		for (size_t i = 0; i < out_a.size(); i++)
		{
			if (std::memcmp(&out_a[i], &out_b[i], sizeof(AudioStream::SampleType)) != 0)
			{
				FAIL() << "First differing sample at index " << i << " (frame " << (i / AudioStream::NUM_INPUT_CHANNELS)
					   << ", ch " << (i % AudioStream::NUM_INPUT_CHANNELS) << "): worker=" << out_a[i]
					   << " sync=" << out_b[i];
			}
		}
	}
#endif
} // namespace

TEST(AudioStretchWorker, SynchronousPathUnchangedWhenFlagOff)
{
	RunWithTimeout("AudioStretchWorker.SynchronousPathUnchangedWhenFlagOff", []() {
		TestAudioStream stream(48000, MakeDefaultParams(), false);
		EXPECT_FALSE(stream.IsStretchEnabled());

		constexpr u32 total_chunks = 200;
		constexpr u32 batch_chunks = 16;
		constexpr u32 batch_frames = batch_chunks * AudioStream::CHUNK_SIZE;

		std::vector<AudioStream::SampleType> chunk(AudioStream::CHUNK_SIZE * AudioStream::NUM_INPUT_CHANNELS);
		std::vector<AudioStream::SampleType> out(batch_frames * AudioStream::NUM_INPUT_CHANNELS);

		u32 written_frames = 0;
		u32 checked_frames = 0;
		for (u32 c = 0; c < total_chunks; c++)
		{
			FillRampChunk(chunk.data(), written_frames);
			stream.WriteChunk(chunk.data());
			written_frames += AudioStream::CHUNK_SIZE;

			if ((c + 1) % batch_chunks == 0 || (c + 1) == total_chunks)
			{
				const u32 avail = stream.GetBufferedFramesRelaxed();
				ASSERT_GT(avail, 0u);
				stream.PullFrames(out.data(), avail);
				for (u32 i = 0; i < avail; i++)
				{
					const float expected = static_cast<float>(checked_frames + i) * 1e-4f;
					EXPECT_FLOAT_EQ(out[i * 2 + 0], expected);
					EXPECT_FLOAT_EQ(out[i * 2 + 1], expected);
				}
				checked_frames += avail;
			}
		}

		EXPECT_EQ(checked_frames, total_chunks * AudioStream::CHUNK_SIZE);
		EXPECT_EQ(stream.GetBufferedFramesRelaxed(), 0u);
	});
}

TEST(AudioStretchWorker, FramesArriveInOrderAtUnityTempo)
{
#if !SPU2_NEON_MIX
	GTEST_SKIP() << "SPU2_NEON_MIX is 0";
#else
	RunWithTimeout("AudioStretchWorker.FramesArriveInOrderAtUnityTempo", []() {
		TestAudioStream stream_a(48000, MakeDefaultParams(), true);
		TestAudioStream stream_b(48000, MakeDefaultParams(), true);
		stream_b.StopWorker();

		stream_a.SetNominalRate(1.0f);
		stream_b.SetNominalRate(1.0f);

		constexpr u32 total_chunks = 200;
		std::vector<AudioStream::SampleType> chunk(AudioStream::CHUNK_SIZE * AudioStream::NUM_INPUT_CHANNELS);

		for (u32 c = 0; c < total_chunks; c++)
		{
			FillStereoChunk(chunk.data(), c * AudioStream::CHUNK_SIZE);
			stream_a.WriteChunk(chunk.data());
			stream_b.WriteChunk(chunk.data());
		}

		stream_a.WaitForIdle();
		AssertStreamsBitIdentical(stream_a, stream_b);
	});
#endif
}

TEST(AudioStretchWorker, QueueFullBlocksWithoutDropping)
{
#if !SPU2_NEON_MIX
	GTEST_SKIP() << "SPU2_NEON_MIX is 0";
#else
	RunWithTimeout("AudioStretchWorker.QueueFullBlocksWithoutDropping", []() {
		// AllocateBuffer() sizes m_buffer_size = GetAlignedBufferSize((buffer_ms * 16 * 48000) / 1000).
		// With buffer_ms = 200, m_buffer_size = 153600 frames (> 9x the 256 * 64 = 16384 input frames),
		// so InternalWriteFrames never drops or triggers StretchOverrun().
		AudioStreamParameters params = MakeDefaultParams();
		params.buffer_ms = 200;

		TestAudioStream stream_a(48000, params, true);
		TestAudioStream stream_b(48000, params, true);
		stream_b.StopWorker();

		stream_a.SetNominalRate(1.0f);
		stream_b.SetNominalRate(1.0f);

		constexpr u32 queue_capacity_chunks = 64;
		constexpr u32 total_chunks = queue_capacity_chunks + 2;
		std::vector<AudioStream::SampleType> chunk(AudioStream::CHUNK_SIZE * AudioStream::NUM_INPUT_CHANNELS);

		// Hold process_mutex before the producer starts: the worker dequeues 1 chunk
		// (releasing 1 queue slot) and then blocks on process_mutex, so the producer
		// completes 64 (queued) + 1 (dequeued by worker) = 65 WriteChunk calls before
		// blocking on the 66th chunk.
		stream_a.HoldWorker(true);

		std::atomic<u32> completed_writes{0};
		std::thread producer([&]() {
			for (u32 c = 0; c < total_chunks; c++)
			{
				std::vector<AudioStream::SampleType> p_chunk(AudioStream::CHUNK_SIZE * AudioStream::NUM_INPUT_CHANNELS);
				FillStereoChunk(p_chunk.data(), c * AudioStream::CHUNK_SIZE);
				stream_a.WriteChunk(p_chunk.data());
				completed_writes.fetch_add(1, std::memory_order_release);
			}
		});

		constexpr u32 expected_blocked_count = queue_capacity_chunks + 1;
		const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
		while (std::chrono::steady_clock::now() < deadline)
		{
			if (completed_writes.load(std::memory_order_acquire) >= expected_blocked_count)
				break;
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}

		// Confirm the producer remains blocked at expected_blocked_count for 100 ms.
		const auto hold_until = std::chrono::steady_clock::now() + std::chrono::milliseconds(100);
		bool stayed_blocked = true;
		while (std::chrono::steady_clock::now() < hold_until)
		{
			if (completed_writes.load(std::memory_order_acquire) != expected_blocked_count)
			{
				stayed_blocked = false;
				break;
			}
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}

		// Use non-fatal EXPECT only before HoldWorker(false) and producer.join() so release and join always run.
		const u32 blocked_count = completed_writes.load(std::memory_order_acquire);
		EXPECT_TRUE(stayed_blocked);
		EXPECT_EQ(blocked_count, expected_blocked_count);
		EXPECT_LT(blocked_count, total_chunks);

		stream_a.HoldWorker(false);
		producer.join();

		for (u32 c = 0; c < total_chunks; c++)
		{
			FillStereoChunk(chunk.data(), c * AudioStream::CHUNK_SIZE);
			stream_b.WriteChunk(chunk.data());
		}

		stream_a.WaitForIdle();
		AssertStreamsBitIdentical(stream_a, stream_b);
	});
#endif
}

TEST(AudioStretchWorker, UnderrunThenRecovery)
{
#if !SPU2_NEON_MIX
	GTEST_SKIP() << "SPU2_NEON_MIX is 0";
#else
	RunWithTimeout("AudioStretchWorker.UnderrunThenRecovery", []() {
		TestAudioStream stream_a(48000, MakeDefaultParams(), true);
		TestAudioStream stream_b(48000, MakeDefaultParams(), true);
		stream_b.StopWorker();

		stream_a.SetNominalRate(1.0f);
		stream_b.SetNominalRate(1.0f);

		// Read more frames than are buffered to trigger StretchUnderrun().
		constexpr u32 underrun_frames = 512;
		std::vector<AudioStream::SampleType> underrun_out(underrun_frames * AudioStream::NUM_INPUT_CHANNELS);
		stream_a.PullFrames(underrun_out.data(), underrun_frames);
		stream_b.PullFrames(underrun_out.data(), underrun_frames);

		const u32 before = stream_a.GetBufferedFramesRelaxed();
		std::vector<AudioStream::SampleType> chunk(AudioStream::CHUNK_SIZE * AudioStream::NUM_INPUT_CHANNELS);
		for (u32 c = 0; c < 50; c++)
		{
			FillStereoChunk(chunk.data(), c * AudioStream::CHUNK_SIZE);
			stream_a.WriteChunk(chunk.data());
			stream_b.WriteChunk(chunk.data());
		}

		stream_a.WaitForIdle();
		const u32 after = stream_a.GetBufferedFramesRelaxed();
		EXPECT_GT(after, before);
		EXPECT_LE(after, before + 50 * AudioStream::CHUNK_SIZE);
		ASSERT_EQ(stream_b.GetBufferedFramesRelaxed(), after);
		ASSERT_GT(after, 512u);

		// Read in two passes so the second pass has < toFill frames remaining:
		// the first pass must clear m_filling, otherwise the second pass outputs silence.
		const u32 first_read = after - 512;
		const u32 second_read = 512;
		std::vector<AudioStream::SampleType> out_a(after * AudioStream::NUM_INPUT_CHANNELS);
		std::vector<AudioStream::SampleType> out_b(after * AudioStream::NUM_INPUT_CHANNELS);
		stream_a.PullFrames(out_a.data(), first_read);
		stream_b.PullFrames(out_b.data(), first_read);
		stream_a.PullFrames(out_a.data() + first_read * AudioStream::NUM_INPUT_CHANNELS, second_read);
		stream_b.PullFrames(out_b.data() + first_read * AudioStream::NUM_INPUT_CHANNELS, second_read);

		bool has_nonzero_left = false;
		bool has_nonzero_right = false;
		for (u32 i = first_read; i < after; i++)
		{
			if (out_a[i * AudioStream::NUM_INPUT_CHANNELS + 0] != 0.0f)
				has_nonzero_left = true;
			if (out_a[i * AudioStream::NUM_INPUT_CHANNELS + 1] != 0.0f)
				has_nonzero_right = true;
		}
		EXPECT_TRUE(has_nonzero_left);
		EXPECT_TRUE(has_nonzero_right);

		for (size_t i = 0; i < out_a.size(); i++)
		{
			if (std::memcmp(&out_a[i], &out_b[i], sizeof(AudioStream::SampleType)) != 0)
			{
				FAIL() << "First differing sample at index " << i << " (frame " << (i / AudioStream::NUM_INPUT_CHANNELS)
					   << ", ch " << (i % AudioStream::NUM_INPUT_CHANNELS) << "): worker=" << out_a[i]
					   << " sync=" << out_b[i];
			}
		}
	});
#endif
}

TEST(AudioStretchWorker, EmptyBufferDuringActiveWrites)
{
#if !SPU2_NEON_MIX
	GTEST_SKIP() << "SPU2_NEON_MIX is 0";
#else
	RunWithTimeout("AudioStretchWorker.EmptyBufferDuringActiveWrites", []() {
		TestAudioStream stream(48000, MakeDefaultParams(), true);
		std::vector<AudioStream::SampleType> chunk(AudioStream::CHUNK_SIZE * AudioStream::NUM_INPUT_CHANNELS);

		for (u32 c = 0; c < 100; c++)
		{
			FillRampChunk(chunk.data(), c * AudioStream::CHUNK_SIZE);
			stream.WriteChunk(chunk.data());
			if ((c + 1) % 20 == 0)
				stream.EmptyBuffer();
		}

		std::this_thread::sleep_for(std::chrono::milliseconds(20));
		stream.EmptyBuffer();
		EXPECT_EQ(stream.GetBufferedFramesRelaxed(), 0u);
	});
#endif
}

TEST(AudioStretchWorker, SetStretchEnabledToggleDuringWrites)
{
#if !SPU2_NEON_MIX
	GTEST_SKIP() << "SPU2_NEON_MIX is 0";
#else
	RunWithTimeout("AudioStretchWorker.SetStretchEnabledToggleDuringWrites", []() {
		TestAudioStream stream(48000, MakeDefaultParams(), true);
		EXPECT_TRUE(stream.IsStretchEnabled());

		std::vector<AudioStream::SampleType> chunk(AudioStream::CHUNK_SIZE * AudioStream::NUM_INPUT_CHANNELS);
		auto write_50 = [&](u32 base) {
			for (u32 c = 0; c < 50; c++)
			{
				FillRampChunk(chunk.data(), base + c * AudioStream::CHUNK_SIZE);
				stream.WriteChunk(chunk.data());
			}
		};

		auto drain_phase = [&](bool expected_stretch) {
			if (expected_stretch)
				stream.WaitForIdle();
			EXPECT_EQ(stream.IsStretchEnabled(), expected_stretch);
			const u32 avail = stream.GetBufferedFramesRelaxed();
			if (avail > 0)
			{
				std::vector<AudioStream::SampleType> out(avail * AudioStream::NUM_INPUT_CHANNELS);
				stream.PullFrames(out.data(), avail);
				bool has_nonzero_left = false;
				bool has_nonzero_right = false;
				for (u32 i = 0; i < avail; i++)
				{
					if (out[i * AudioStream::NUM_INPUT_CHANNELS + 0] != 0.0f)
						has_nonzero_left = true;
					if (out[i * AudioStream::NUM_INPUT_CHANNELS + 1] != 0.0f)
						has_nonzero_right = true;
				}
				EXPECT_TRUE(has_nonzero_left);
				EXPECT_TRUE(has_nonzero_right);
			}
			return avail;
		};

		write_50(0);
		const u32 phase1_avail = drain_phase(true);
		EXPECT_GT(phase1_avail, 0u);

		stream.SetStretchEnabled(false);
		write_50(50 * AudioStream::CHUNK_SIZE);
		const u32 phase2_avail = drain_phase(false);
		EXPECT_GT(phase2_avail, 0u);

		stream.SetStretchEnabled(true);
		write_50(100 * AudioStream::CHUNK_SIZE);
		const u32 phase3_avail = drain_phase(true);
		EXPECT_GT(phase3_avail, 0u);

		stream.SetStretchEnabled(false);
		EXPECT_FALSE(stream.IsStretchEnabled());
	});
#endif
}

TEST(AudioStretchWorker, CleanShutdownWithPendingChunks)
{
#if !SPU2_NEON_MIX
	GTEST_SKIP() << "SPU2_NEON_MIX is 0";
#else
	RunWithTimeout("AudioStretchWorker.CleanShutdownWithPendingChunks", []() {
		auto stream = std::make_unique<TestAudioStream>(48000, MakeDefaultParams(), true);
		std::vector<AudioStream::SampleType> chunk(AudioStream::CHUNK_SIZE * AudioStream::NUM_INPUT_CHANNELS);

		for (u32 c = 0; c < 64; c++)
		{
			FillRampChunk(chunk.data(), c * AudioStream::CHUNK_SIZE);
			stream->WriteChunk(chunk.data());
		}

		stream.reset();
	});
#endif
}
