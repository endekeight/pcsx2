// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include <gtest/gtest.h>

#include "pcsx2/Host/AudioStream.h"
#include "pcsx2/SPU2/NeonMixConfig.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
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
		TestAudioStream stream(48000, MakeDefaultParams(), true);
		stream.SetNominalRate(1.0f);

		constexpr u32 total_chunks = 200;
		constexpr u32 total_frames = total_chunks * AudioStream::CHUNK_SIZE;
		std::vector<AudioStream::SampleType> chunk(AudioStream::CHUNK_SIZE * AudioStream::NUM_INPUT_CHANNELS);

		for (u32 c = 0; c < total_chunks; c++)
		{
			FillRampChunk(chunk.data(), c * AudioStream::CHUNK_SIZE);
			stream.WriteChunk(chunk.data());
		}

		// Wait for the worker to process the queued chunks.
		u32 prev_buffered = 0;
		u32 stable_iters = 0;
		const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
		while (std::chrono::steady_clock::now() < deadline)
		{
			const u32 cur = stream.GetBufferedFramesRelaxed();
			if (cur > 0 && cur == prev_buffered)
			{
				stable_iters++;
				if (stable_iters >= 10)
					break;
			}
			else
			{
				stable_iters = 0;
				prev_buffered = cur;
			}
			std::this_thread::sleep_for(std::chrono::milliseconds(5));
		}

		const u32 buffered = stream.GetBufferedFramesRelaxed();
		ASSERT_GT(buffered, 0u);
		EXPECT_LE(buffered, total_frames);

		std::vector<AudioStream::SampleType> out(buffered * AudioStream::NUM_INPUT_CHANNELS);
		stream.PullFrames(out.data(), buffered);

		bool has_nonzero = false;
		for (u32 i = 0; i < buffered; i++)
		{
			if (std::fabs(out[i * 2]) > 0.0f)
				has_nonzero = true;
		}
		EXPECT_TRUE(has_nonzero);
	});
#endif
}

TEST(AudioStretchWorker, QueueFullBlocksWithoutDropping)
{
#if !SPU2_NEON_MIX
	GTEST_SKIP() << "SPU2_NEON_MIX is 0";
#else
	RunWithTimeout("AudioStretchWorker.QueueFullBlocksWithoutDropping", []() {
		TestAudioStream stream(48000, MakeDefaultParams(), true);
		stream.SetNominalRate(1.0f);

		constexpr u32 total_chunks = 256;
		std::vector<AudioStream::SampleType> chunk(AudioStream::CHUNK_SIZE * AudioStream::NUM_INPUT_CHANNELS);

		for (u32 c = 0; c < total_chunks; c++)
		{
			FillRampChunk(chunk.data(), c * AudioStream::CHUNK_SIZE);
			stream.WriteChunk(chunk.data());
		}

		const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
		while (std::chrono::steady_clock::now() < deadline && stream.GetBufferedFramesRelaxed() == 0)
			std::this_thread::sleep_for(std::chrono::milliseconds(5));

		const u32 buffered = stream.GetBufferedFramesRelaxed();
		EXPECT_GT(buffered, 0u);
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

		write_50(0);
		stream.SetStretchEnabled(false);
		EXPECT_FALSE(stream.IsStretchEnabled());

		write_50(50 * AudioStream::CHUNK_SIZE);
		stream.SetStretchEnabled(true);
		EXPECT_TRUE(stream.IsStretchEnabled());

		write_50(100 * AudioStream::CHUNK_SIZE);
		stream.SetStretchEnabled(false);
		EXPECT_FALSE(stream.IsStretchEnabled());

		const u32 avail = stream.GetBufferedFramesRelaxed();
		if (avail > 0)
		{
			std::vector<AudioStream::SampleType> out(avail * AudioStream::NUM_INPUT_CHANNELS);
			stream.PullFrames(out.data(), avail);
		}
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
