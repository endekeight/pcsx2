// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include <cstdint>
#include <cstdio>
#include <string>
#include <unordered_set>
#include <vector>

#ifndef GS_POOL_SKIP_BUSY_FALLBACK
#define GS_POOL_SKIP_BUSY_FALLBACK 0
#endif

#ifndef GS_POOL_FALLBACK_STATS
#define GS_POOL_FALLBACK_STATS 0
#endif

// When the flag is off, the surface is not a texture, or the texture is not busy,
// keep upstream's decision and take the same-frame fallback.
constexpr bool GSPoolTakeFallback(bool skip_busy_enabled, bool is_texture, bool busy)
{
	return !(skip_busy_enabled && is_texture && busy);
}

namespace GSPoolFallbackStats
{
	inline constexpr std::uint64_t kWindowFrames = 120;
	inline constexpr std::uint64_t kLargeBytes = 1024 * 1024;

	struct Totals
	{
		std::uint64_t frames = 0;
		std::uint64_t fetches = 0;
		std::uint64_t fallback_reached = 0;
		std::uint64_t fallback_busy = 0;
		std::uint64_t fallback_skipped = 0;
		std::uint64_t created = 0;
		std::uint64_t waits = 0;
		std::uint64_t waits_fallback = 0;
		double wait_ms = 0.0;
		double wait_ms_fallback = 0.0;
	};

	class Tracker
	{
	public:
		void OnFetch(const void* tex, std::uint64_t bytes, bool via_fallback, bool created)
		{
			if (tex)
			{
				if (via_fallback)
					m_fallback_textures.insert(tex);
				else
					m_fallback_textures.erase(tex);
			}

			if (bytes >= kLargeBytes)
			{
				++m_totals.fetches;
				if (created)
					++m_totals.created;
			}
		}

		void OnFallbackReached() { ++m_totals.fallback_reached; }
		void OnFallbackBusy() { ++m_totals.fallback_busy; }
		void OnFallbackSkipped() { ++m_totals.fallback_skipped; }

		void OnRecycle(const void* tex)
		{
			if (tex)
				m_fallback_textures.erase(tex);
		}

		void OnWait(const void* tex, double ms)
		{
			++m_totals.waits;
			m_totals.wait_ms += ms;
			if (IsMarked(tex))
			{
				++m_totals.waits_fallback;
				m_totals.wait_ms_fallback += ms;
			}
		}

		bool IsMarked(const void* tex) const
		{
			return tex != nullptr && m_fallback_textures.find(tex) != m_fallback_textures.end();
		}

		std::vector<std::string> OnFrame(std::size_t pool_size, std::uint64_t pool_bytes)
		{
			++m_totals.frames;
			if (m_totals.frames < kWindowFrames)
				return {};

			char buf[512];
			const double pool_mib = static_cast<double>(pool_bytes) / 1048576.0;
			const int len = std::snprintf(
				buf, sizeof(buf),
				"GSPOOLFB: frames=%llu fetches=%llu fallback_reached=%llu fallback_busy=%llu fallback_skipped=%llu created=%llu pool=%zu pool_mib=%.1f waits=%llu waits_fallback=%llu wait_ms_total=%.3f wait_ms_fallback=%.3f",
				static_cast<unsigned long long>(m_totals.frames),
				static_cast<unsigned long long>(m_totals.fetches),
				static_cast<unsigned long long>(m_totals.fallback_reached),
				static_cast<unsigned long long>(m_totals.fallback_busy),
				static_cast<unsigned long long>(m_totals.fallback_skipped),
				static_cast<unsigned long long>(m_totals.created),
				pool_size,
				pool_mib,
				static_cast<unsigned long long>(m_totals.waits),
				static_cast<unsigned long long>(m_totals.waits_fallback),
				m_totals.wait_ms,
				m_totals.wait_ms_fallback);

			m_totals = Totals{};

			if (len <= 0)
				return {};
			const std::size_t bounded = static_cast<std::size_t>(len) < sizeof(buf) ? static_cast<std::size_t>(len) : (sizeof(buf) - 1);
			return {std::string(buf, bounded)};
		}

	private:
		Totals m_totals{};
		std::unordered_set<const void*> m_fallback_textures;
	};

	inline Tracker& Global()
	{
		static Tracker s_tracker;
		return s_tracker;
	}
} // namespace GSPoolFallbackStats
