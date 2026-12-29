// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include "GS/GS.h"
#include "GS/GSPng.h"

#ifdef ENABLE_VULKAN
#include "GS/Renderers/Vulkan/GSDeviceVK.h"
#endif

#ifdef GS_DEVICE_TEST_STUB_IMGUI
#include "imgui.h"
#include <cstdlib>
#endif

Pcsx2Config::GSOptions GSConfig;

// GSTexture::Save references GSPng::Save (pcsx2/GS/Renderers/Common/GSTexture.cpp).
bool GSPng::Save(GSPng::Format, const std::string&, const u8*, int, int, int, int, bool)
{
	return false;
}

#ifdef ENABLE_VULKAN
// GSUtil::GetPreferredRenderer references GSDeviceVK::IsSuitableDefaultRenderer when ENABLE_VULKAN is defined.
bool GSDeviceVK::IsSuitableDefaultRenderer()
{
	return false;
}
#endif

#ifdef GS_DEVICE_TEST_STUB_IMGUI
// GSDevice::UpdateImGuiTextures and DestroyImGuiTextures call ImGui::GetCurrentContext and GetPlatformIO.
ImGuiPlatformIO::ImGuiPlatformIO() = default;

ImGuiContext* ImGui::GetCurrentContext()
{
	return nullptr;
}

ImGuiPlatformIO& ImGui::GetPlatformIO()
{
	static ImGuiPlatformIO platform_io;
	return platform_io;
}

void ImGui::MemFree(void* ptr)
{
	std::free(ptr);
}
#endif
