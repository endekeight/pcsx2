// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include "GS/Renderers/Common/GSDevice.h"
#include "GS/Renderers/Common/GSTexture.h"

#include <gtest/gtest.h>

#include <memory>
#include <utility>
#include <vector>

#if !GS_DRAW_GROUPING
#error "gs_device_ds_as_rt_tests.cpp must be compiled with GS_DRAW_GROUPING=1"
#endif

namespace
{
	class FakeDSAsRTTexture final : public GSTexture
	{
	public:
		FakeDSAsRTTexture(Usage usage, Format format, const GSVector2i& size)
		{
			m_usage = usage;
			m_format = format;
			m_size = size;
			m_mipmap_levels = 1;
		}

		void* GetNativeHandle() const override { return nullptr; }
		bool Update(const GSVector4i&, const void*, int, int) override { return false; }
		bool Map(GSMap&, const GSVector4i*, int) override { return false; }
		void Unmap() override {}
		void GenerateMipmap() override {}
#ifdef PCSX2_DEVBUILD
		void SetDebugName(std::string_view name) override { m_debug_name = std::string(name); }
#endif
	};

	class FakeDSAsRTDevice final : public GSDevice
	{
	public:
		struct FlushEvent
		{
			bool ds_in_rt_active = false;
			bool create_surface_called = false;
		};

		std::vector<FlushEvent> flush_events;
		bool create_surface_called = false;
		bool saw_active_before_first_flush = false;

		FakeDSAsRTDevice()
		{
			m_max_texture_size = 4096;
		}

		~FakeDSAsRTDevice() override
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
		void RenderHW(GSHWDrawConfig&) override {}
		void ClearSamplerCache() override {}

	protected:
		GSTexture* CreateSurface(GSTexture::Usage usage, int width, int height, int, GSTexture::Format format) override
		{
			create_surface_called = true;
			return new FakeDSAsRTTexture(usage, format, GSVector2i(width, height));
		}

		void DoFlushHeldDraws() override
		{
			if (flush_events.empty() && IsDSInRTActive())
				saw_active_before_first_flush = true;
			flush_events.push_back(FlushEvent{IsDSInRTActive(), create_surface_called});
		}

		void DoFlushHeldDrawsUsing(GSTexture*) override
		{
			if (flush_events.empty() && IsDSInRTActive())
				saw_active_before_first_flush = true;
		}

		void DoMerge(GSTexture* [3], GSVector4*, GSTexture*, GSVector4*, const GSRegPMODE&, const GSRegEXTBUF&, u32, const Filter) override {}
		void DoInterlace(GSTexture*, const GSVector4&, GSTexture*, const GSVector4&, ShaderInterlace, Filter, const InterlaceConstantBuffer&) override {}
		void DoFXAA(GSTexture*, GSTexture*) override {}
		void DoShadeBoost(GSTexture*, GSTexture*, const float[4]) override {}
		bool DoCAS(GSTexture*, GSTexture*, bool, const std::array<u32, NUM_CAS_CONSTANTS>&) override { return false; }
		void DoStretchRect(GSTexture*, const GSVector4&, GSTexture*, const GSVector4&, ShaderConvertSelector, Filter) override {}
	};

	class ScopedGSDevice
	{
	public:
		explicit ScopedGSDevice(std::unique_ptr<GSDevice> device)
			: m_previous(std::exchange(g_gs_device, std::move(device)))
		{
		}

		~ScopedGSDevice()
		{
			g_gs_device = std::move(m_previous);
		}

		ScopedGSDevice(const ScopedGSDevice&) = delete;
		ScopedGSDevice& operator=(const ScopedGSDevice&) = delete;

	private:
		std::unique_ptr<GSDevice> m_previous;
	};
} // namespace

TEST(GSDeviceDSAsRT, BeginDSAsRTFlushesBeforeInstallingTargetAndEndDSAsRTClearsIt)
{
	auto device_owner = std::make_unique<FakeDSAsRTDevice>();
	FakeDSAsRTDevice* device = device_owner.get();
	ScopedGSDevice scoped_device(std::move(device_owner));

	FakeDSAsRTTexture ds(GSTexture::DepthStencil, GSTexture::Format::DepthStencil, GSVector2i(64, 64));
	const GSVector4i drawarea(0, 0, 64, 64);

	ASSERT_FALSE(device->IsDSInRTActive());

	device->BeginDSAsRT(&ds, drawarea);

	EXPECT_FALSE(device->saw_active_before_first_flush);
	ASSERT_FALSE(device->flush_events.empty());
	EXPECT_FALSE(device->flush_events[0].ds_in_rt_active);
	EXPECT_FALSE(device->flush_events[0].create_surface_called);
	EXPECT_TRUE(device->create_surface_called);
	EXPECT_TRUE(device->IsDSInRTActive());

	device->EndDSAsRT();
	EXPECT_FALSE(device->IsDSInRTActive());
}
