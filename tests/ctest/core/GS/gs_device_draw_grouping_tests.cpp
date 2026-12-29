// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include "GS/Renderers/Common/GSDevice.h"
#include "GS/Renderers/Common/GSTexture.h"

#include <gtest/gtest.h>

#include <vector>

#if !GS_DRAW_GROUPING
#error "gs_device_draw_grouping_tests.cpp must be compiled with GS_DRAW_GROUPING=1"
#endif

namespace
{
	class FakeGSTexture final : public GSTexture
	{
	public:
		FakeGSTexture(Usage usage, Format format, const GSVector2i& size, bool* destroyed_flag = nullptr)
			: m_destroyed_flag(destroyed_flag)
		{
			m_usage = usage;
			m_format = format;
			m_size = size;
			m_mipmap_levels = 1;
		}

		~FakeGSTexture() override
		{
			if (m_destroyed_flag)
				*m_destroyed_flag = true;
		}

		void* GetNativeHandle() const override { return nullptr; }
		bool Update(const GSVector4i&, const void*, int, int) override { return false; }
		bool Map(GSMap&, const GSVector4i*, int) override { return false; }
		void Unmap() override {}
		void GenerateMipmap() override {}
#ifdef PCSX2_DEVBUILD
		void SetDebugName(std::string_view name) override { m_debug_name = std::string(name); }
#endif

	private:
		bool* m_destroyed_flag = nullptr;
	};

	struct FlushUsingEvent
	{
		GSTexture* texture = nullptr;
		GSTexture::State state = GSTexture::State::Dirty;
		u32 clear_color = 0;
		float clear_depth = 0.0f;
		u32 last_frame_used = 0;
		u64 pool_memory_usage = 0;
	};

	struct FlushAllEvent
	{
		u64 pool_memory_usage = 0;
		GSTexture* current = nullptr;
		GSTexture* merge = nullptr;
		bool watched_destroyed = false;
	};

	class MinimalGSDevice : public GSDevice
	{
	public:
		struct RenderCall
		{
			GSHWDrawConfig* config_ptr = nullptr;
			GSTexture* rt = nullptr;
			GSTexture* ds = nullptr;
			u32 nverts = 0;
			u32 nindices = 0;
		};

		std::vector<RenderCall> render_calls;
		bool write_back_colclip = false;
		GSVector4i colclip_writeback_area = GSVector4i(10, 20, 30, 40);

		~MinimalGSDevice() override
		{
			Destroy();
		}

		RenderAPI GetRenderAPI() const override { return RenderAPI::OpenGL; }
		bool HasSurface() const override { return false; }
		void DestroySurface() override {}
		bool UpdateWindow() override { return false; }
		void ResizeWindow(u32, u32, float) override {}
		bool SupportsExclusiveFullscreen() const override { return false; }
		PresentResult BeginPresent(bool) override { return PresentResult::OK; }
		void EndPresent() override {}
		void SetVSyncMode(GSVSyncMode, bool) override {}
		std::string GetDriverInfo() const override { return {}; }
		bool SetGPUTimingEnabled(bool) override { return false; }
		float GetAndResetAccumulatedGPUTime() override { return 0.0f; }
		bool SetGPUPipelineStatisticsEnabled(bool) override { return false; }
		GPUPipelineStatistics GetAndResetAccumulatedGPUPipelineStatistics() override { return {}; }
		void PushDebugGroup(const char*, ...) override {}
		void PopDebugGroup() override {}
		void InsertDebugMessage(DebugMessageCategory, const char*, ...) override {}
		std::unique_ptr<GSDownloadTexture> CreateDownloadTexture(u32, u32, GSTexture::Format) override { return nullptr; }
		void CopyRect(GSTexture*, GSTexture*, const GSVector4i&, u32, u32) override {}
		void PresentRect(GSTexture*, const GSVector4&, GSTexture*, const GSVector4&, PresentShader, float, Filter) override {}
		void UpdateCLUTTexture(GSTexture*, float, u32, u32, GSTexture*, u32, u32) override {}
		void ConvertToIndexedTexture(GSTexture*, float, u32, u32, u32, u32, GSTexture*, u32, u32) override {}
		void FilteredDownsampleTexture(GSTexture*, GSTexture*, u32, const GSVector2i&, const GSVector4&) override {}

		void RenderHW(GSHWDrawConfig& config) override
		{
			render_calls.push_back(RenderCall{&config, config.rt, config.ds, config.nverts, config.nindices});
			if (write_back_colclip)
				config.colclip_update_area = colclip_writeback_area;
		}

		void ClearSamplerCache() override {}

	protected:
		GSTexture* CreateSurface(GSTexture::Usage usage, int width, int height, int, GSTexture::Format format) override
		{
			return new FakeGSTexture(usage, format, GSVector2i(width, height));
		}

		void DoMerge(GSTexture* [3], GSVector4*, GSTexture*, GSVector4*, const GSRegPMODE&, const GSRegEXTBUF&, u32, const Filter) override {}
		void DoInterlace(GSTexture*, const GSVector4&, GSTexture*, const GSVector4&, ShaderInterlace, Filter, const InterlaceConstantBuffer&) override {}
		void DoFXAA(GSTexture*, GSTexture*) override {}
		void DoShadeBoost(GSTexture*, GSTexture*, const float[4]) override {}
		bool DoCAS(GSTexture*, GSTexture*, bool, const std::array<u32, NUM_CAS_CONSTANTS>&) override { return false; }
		void DoStretchRect(GSTexture*, const GSVector4&, GSTexture*, const GSVector4&, ShaderConvertSelector, Filter) override {}
	};

	class RecordingGSDevice final : public MinimalGSDevice
	{
	public:
		std::vector<FlushAllEvent> flush_all_events;
		std::vector<FlushUsingEvent> flush_using_events;
		bool* watched_destroyed_flag = nullptr;

		void ResetFlushLogs()
		{
			flush_all_events.clear();
			flush_using_events.clear();
		}

		void SetCurrentAndMerge(GSTexture* tex)
		{
			m_merge = tex;
			m_current = tex;
		}

		GSTexture* GetMerge() const { return m_merge; }

	protected:
		void DoFlushHeldDraws() override
		{
			FlushAllEvent ev;
			ev.pool_memory_usage = GetPoolMemoryUsage();
			ev.current = GetCurrent();
			ev.merge = m_merge;
			ev.watched_destroyed = watched_destroyed_flag ? *watched_destroyed_flag : false;
			flush_all_events.push_back(ev);
		}

		void DoFlushHeldDrawsUsing(GSTexture* t) override
		{
			FlushUsingEvent ev;
			ev.texture = t;
			if (t)
			{
				ev.state = t->GetState();
				ev.clear_color = t->GetClearColor();
				ev.clear_depth = t->GetClearDepth();
				ev.last_frame_used = t->GetLastFrameUsed();
			}
			ev.pool_memory_usage = GetPoolMemoryUsage();
			flush_using_events.push_back(ev);
		}
	};
} // namespace

TEST(GSDeviceDrawGroupingHooks, ClearRenderTargetFlushesBeforeUpdatingStateAndColor)
{
	RecordingGSDevice device;
	FakeGSTexture rt(GSTexture::RenderTarget, GSTexture::Format::Color, GSVector2i(64, 64));
	rt.SetClearColor(0x11223344u);
	rt.SetState(GSTexture::State::Dirty);

	device.ClearRenderTarget(&rt, 0xaabbccddU);

	EXPECT_TRUE(device.flush_all_events.empty());
	ASSERT_EQ(device.flush_using_events.size(), 1u);
	EXPECT_EQ(device.flush_using_events[0].texture, &rt);
	EXPECT_EQ(device.flush_using_events[0].state, GSTexture::State::Dirty);
	EXPECT_EQ(device.flush_using_events[0].clear_color, 0x11223344u);

	EXPECT_EQ(rt.GetState(), GSTexture::State::Cleared);
	EXPECT_EQ(rt.GetClearColor(), 0xaabbccddU);
}

TEST(GSDeviceDrawGroupingHooks, ClearDepthFlushesBeforeUpdatingStateAndDepth)
{
	RecordingGSDevice device;
	FakeGSTexture ds(GSTexture::DepthStencil, GSTexture::Format::DepthStencil, GSVector2i(64, 64));
	ds.SetClearDepth(0.25f);
	ds.SetState(GSTexture::State::Invalidated);

	device.ClearDepth(&ds, 0.75f);

	EXPECT_TRUE(device.flush_all_events.empty());
	ASSERT_EQ(device.flush_using_events.size(), 1u);
	EXPECT_EQ(device.flush_using_events[0].texture, &ds);
	EXPECT_EQ(device.flush_using_events[0].state, GSTexture::State::Invalidated);
	EXPECT_FLOAT_EQ(device.flush_using_events[0].clear_depth, 0.25f);

	EXPECT_EQ(ds.GetState(), GSTexture::State::Cleared);
	EXPECT_FLOAT_EQ(ds.GetClearDepth(), 0.75f);
}

TEST(GSDeviceDrawGroupingHooks, InvalidateRenderTargetFlushesBeforeInvalidating)
{
	RecordingGSDevice device;
	FakeGSTexture rt(GSTexture::RenderTarget, GSTexture::Format::Color, GSVector2i(64, 64));
	rt.SetClearColor(0x55667788u);
	ASSERT_EQ(rt.GetState(), GSTexture::State::Cleared);

	device.InvalidateRenderTarget(&rt);

	EXPECT_TRUE(device.flush_all_events.empty());
	ASSERT_EQ(device.flush_using_events.size(), 1u);
	EXPECT_EQ(device.flush_using_events[0].texture, &rt);
	EXPECT_EQ(device.flush_using_events[0].state, GSTexture::State::Cleared);

	EXPECT_EQ(rt.GetState(), GSTexture::State::Invalidated);
}

TEST(GSDeviceDrawGroupingHooks, RecycleFlushesBeforeMarkingFrameAndPooling)
{
	RecordingGSDevice device;
	device.AgePool();
	bool destroyed = false;
	auto* rt = new FakeGSTexture(GSTexture::RenderTarget, GSTexture::Format::Color, GSVector2i(64, 64), &destroyed);
	rt->SetLastFrameUsed(0);
	const u32 expected_mem = rt->GetMemUsage();
	ASSERT_EQ(device.GetPoolMemoryUsage(), 0u);

	device.Recycle(rt);

	EXPECT_TRUE(device.flush_all_events.empty());
	ASSERT_EQ(device.flush_using_events.size(), 1u);
	EXPECT_EQ(device.flush_using_events[0].texture, rt);
	EXPECT_EQ(device.flush_using_events[0].last_frame_used, 0u);
	EXPECT_EQ(device.flush_using_events[0].pool_memory_usage, 0u);

	EXPECT_FALSE(destroyed);
	EXPECT_EQ(rt->GetLastFrameUsed(), 1u);
	EXPECT_EQ(device.GetPoolMemoryUsage(), expected_mem);

	device.PurgePool();
	EXPECT_TRUE(destroyed);
}

TEST(GSDeviceDrawGroupingHooks, RecycleNullDoesNotFlush)
{
	RecordingGSDevice device;
	device.Recycle(nullptr);

	EXPECT_TRUE(device.flush_all_events.empty());
	EXPECT_TRUE(device.flush_using_events.empty());
}

TEST(GSDeviceDrawGroupingHooks, PurgePoolFlushesBeforeDestroyingPooledTextures)
{
	RecordingGSDevice device;
	bool destroyed = false;
	auto* rt = new FakeGSTexture(GSTexture::RenderTarget, GSTexture::Format::Color, GSVector2i(64, 64), &destroyed);
	const u32 expected_mem = rt->GetMemUsage();

	device.Recycle(rt);
	device.ResetFlushLogs();
	device.watched_destroyed_flag = &destroyed;

	device.PurgePool();

	EXPECT_TRUE(device.flush_using_events.empty());
	ASSERT_EQ(device.flush_all_events.size(), 1u);
	EXPECT_EQ(device.flush_all_events[0].pool_memory_usage, expected_mem);
	EXPECT_FALSE(device.flush_all_events[0].watched_destroyed);

	EXPECT_TRUE(destroyed);
	EXPECT_EQ(device.GetPoolMemoryUsage(), 0u);
}

TEST(GSDeviceDrawGroupingHooks, ClearCurrentFlushesBeforeClearingCurrentAndDeletingMerge)
{
	RecordingGSDevice device;
	bool merge_destroyed = false;
	auto* merge = new FakeGSTexture(GSTexture::RenderTarget, GSTexture::Format::Color, GSVector2i(64, 64), &merge_destroyed);
	device.SetCurrentAndMerge(merge);
	device.watched_destroyed_flag = &merge_destroyed;

	device.ClearCurrent();

	EXPECT_TRUE(device.flush_using_events.empty());
	ASSERT_EQ(device.flush_all_events.size(), 1u);
	EXPECT_EQ(device.flush_all_events[0].current, merge);
	EXPECT_EQ(device.flush_all_events[0].merge, merge);
	EXPECT_FALSE(device.flush_all_events[0].watched_destroyed);

	EXPECT_EQ(device.GetCurrent(), nullptr);
	EXPECT_EQ(device.GetMerge(), nullptr);
	EXPECT_TRUE(merge_destroyed);
}

TEST(GSDeviceDrawGroupingHooks, DefaultSubmitHWCallsRenderHWOnceWithSameConfig)
{
	RecordingGSDevice device;
	device.write_back_colclip = true;

	FakeGSTexture rt(GSTexture::RenderTarget, GSTexture::Format::Color, GSVector2i(64, 64));
	FakeGSTexture ds(GSTexture::DepthStencil, GSTexture::Format::DepthStencil, GSVector2i(64, 64));

	GSHWDrawConfig config{};
	config.rt = &rt;
	config.ds = &ds;
	config.nverts = 12;
	config.nindices = 18;

	device.SubmitHW(config);

	EXPECT_TRUE(device.flush_all_events.empty());
	EXPECT_TRUE(device.flush_using_events.empty());
	ASSERT_EQ(device.render_calls.size(), 1u);
	EXPECT_EQ(device.render_calls[0].config_ptr, &config);
	EXPECT_EQ(device.render_calls[0].rt, &rt);
	EXPECT_EQ(device.render_calls[0].ds, &ds);
	EXPECT_EQ(device.render_calls[0].nverts, 12u);
	EXPECT_EQ(device.render_calls[0].nindices, 18u);
	EXPECT_TRUE(config.colclip_update_area.eq(device.colclip_writeback_area));
}

TEST(GSDeviceDrawGroupingHooks, BaseVirtualFlushHooksHaveNoEffect)
{
	MinimalGSDevice device;
	FakeGSTexture rt(GSTexture::RenderTarget, GSTexture::Format::Color, GSVector2i(64, 64));
	FakeGSTexture ds(GSTexture::DepthStencil, GSTexture::Format::DepthStencil, GSVector2i(64, 64));
	bool pooled_destroyed = false;
	auto* pooled = new FakeGSTexture(GSTexture::RenderTarget, GSTexture::Format::Color, GSVector2i(32, 32), &pooled_destroyed);

	device.FlushHeldDraws();
	device.FlushHeldDrawsUsing(&rt);

	device.ClearRenderTarget(&rt, 0x12345678u);
	EXPECT_EQ(rt.GetState(), GSTexture::State::Cleared);
	EXPECT_EQ(rt.GetClearColor(), 0x12345678u);

	device.ClearDepth(&ds, 0.5f);
	EXPECT_EQ(ds.GetState(), GSTexture::State::Cleared);
	EXPECT_FLOAT_EQ(ds.GetClearDepth(), 0.5f);

	device.InvalidateRenderTarget(&rt);
	EXPECT_EQ(rt.GetState(), GSTexture::State::Invalidated);

	device.Recycle(pooled);
	EXPECT_FALSE(pooled_destroyed);
	EXPECT_EQ(device.GetPoolMemoryUsage(), pooled->GetMemUsage());

	device.PurgePool();
	EXPECT_TRUE(pooled_destroyed);
	EXPECT_EQ(device.GetPoolMemoryUsage(), 0u);

	device.ClearCurrent();
	EXPECT_EQ(device.GetCurrent(), nullptr);

	GSHWDrawConfig config{};
	config.rt = &rt;
	config.ds = &ds;
	device.SubmitHW(config);
	ASSERT_EQ(device.render_calls.size(), 1u);
	EXPECT_EQ(device.render_calls[0].config_ptr, &config);
}
