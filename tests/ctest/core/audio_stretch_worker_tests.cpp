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

		constexpr u32 total_chunks = 256;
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

TEST(AudioStretchWorker, UnderrunThenRecovery)
{
#if !SPU2_NEON_MIX
	GTEST_SKIP() << "SPU2_NEON_MIX is 0";
#else
	RunWithTimeout("AudioStretchWorker.UnderrunThenRecovery", []() {
		TestAudioStream stream(48000, MakeDefaultParams(), true);
		stream.SetNominalRate(1.0f);

		// Read more frames than are buffered to trigger StretchUnderrun().
		constexpr u32 underrun_frames = 512;
		std::vector<AudioStream::SampleType> out(underrun_frames * AudioStream::NUM_INPUT_CHANNELS);
		stream.PullFrames(out.data(), underrun_frames);

		const u32 before = stream.GetBufferedFramesRelaxed();
		std::vector<AudioStream::SampleType> chunk(AudioStream::CHUNK_SIZE * AudioStream::NUM_INPUT_CHANNELS);
		for (u32 c = 0; c < 50; c++)
		{
			FillStereoChunk(chunk.data(), c * AudioStream::CHUNK_SIZE);
			stream.WriteChunk(chunk.data());
		}

		stream.WaitForIdle();
		const u32 after = stream.GetBufferedFramesRelaxed();
		EXPECT_GT(after, before);
		EXPECT_LE(after, before + 50 * AudioStream::CHUNK_SIZE);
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
		drain_phase(true);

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
