// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include "GS/GSVertexBounds.h"

#include <gtest/gtest.h>

#include <cfloat>
#include <cstring>
#include <limits>
#include <random>
#include <vector>

namespace
{

	struct ScanResult
	{
		GSVector4 min_p, max_p, min_t, max_t;
		GSVector4i min_c, max_c;
		u32 nan_value = 0;
		bool write_nan = false;
	};

	void ProcessPair(GSVector4& tmin, GSVector4& tmax, GSVector4i& tnan, GSVector4i& cmin, GSVector4i& cmax,
		GSVector4i& pmin, GSVector4i& pmax, const GSVertex& v0, const GSVertex& v1, bool tme, bool fst, bool iip,
		bool color, bool final_vertex)
	{
		if (color)
		{
			const GSVector4i c0 = GSVector4i::load(static_cast<int>(v0.RGBAQ.U32[0]));
			const GSVector4i c1 = GSVector4i::load(static_cast<int>(v1.RGBAQ.U32[0]));
			if (iip || final_vertex)
			{
				cmin = cmin.min_u8(c0.min_u8(c1));
				cmax = cmax.max_u8(c0.max_u8(c1));
			}
		}

		if (tme)
		{
			if (!fst)
			{
				const GSVector4 stq0 = GSVector4::cast(GSVector4i(v0.m[0]));
				const GSVector4 stq1 = GSVector4::cast(GSVector4i(v1.m[0]));
				const GSVector4 q = stq0.wwww(stq1);
				const GSVector4 st = stq0.xyxy(stq1) / q;
				const GSVector4 d0 = st.xyww(stq0);
				const GSVector4 d1 = st.zwww(stq1);
				const GSVector4i nan0 = GSVector4i::cast(d0 != d0);
				const GSVector4i nan1 = GSVector4i::cast(d1 != d1);
				tmin = tmin.blend32(tmin.min(d0), GSVector4::cast(~nan0));
				tmin = tmin.blend32(tmin.min(d1), GSVector4::cast(~nan1));
				tmax = tmax.blend32(tmax.max(d0), GSVector4::cast(~nan0));
				tmax = tmax.blend32(tmax.max(d1), GSVector4::cast(~nan1));
				tnan |= nan0 | nan1;
			}
			else
			{
				const GSVector4 st0 = GSVector4(GSVector4i(v0.m[1]).uph16()).xyxy();
				const GSVector4 st1 = GSVector4(GSVector4i(v1.m[1]).uph16()).xyxy();
				tmin = tmin.min(st0.min(st1));
				tmax = tmax.max(st0.max(st1));
			}
		}

		const GSVector4i xyzf0(v0.m[1]);
		const GSVector4i xyzf1(v1.m[1]);
		const GSVector4i p0 = xyzf0.upl16().blend32<0xc>(xyzf0.ywyw());
		const GSVector4i p1 = xyzf1.upl16().blend32<0xc>(xyzf1.ywyw());
		pmin = pmin.min_u32(p0.min_u32(p1));
		pmax = pmax.max_u32(p0.max_u32(p1));
	}

	ScanResult ReferenceScan(const GSVertex* verts, const u16* index, int count, bool tme, bool fst, bool iip, bool color,
		const GSVector4i& xyoffset, u32 tw, u32 th)
	{
		GSVector4 tmin = GSVector4::cxpr(FLT_MAX);
		GSVector4 tmax = GSVector4::cxpr(-FLT_MAX);
		GSVector4i tnan = GSVector4i::zero();
		GSVector4i cmin = GSVector4i::xffffffff();
		GSVector4i cmax = GSVector4i::zero();
		GSVector4i pmin = GSVector4i::xffffffff();
		GSVector4i pmax = GSVector4i::zero();

		if (iip)
		{
			int i = 0;
			for (; i < (count - 1); i += 2)
				ProcessPair(tmin, tmax, tnan, cmin, cmax, pmin, pmax, verts[index[i]], verts[index[i + 1]], tme, fst, iip, color, true);
			if (count & 1)
				ProcessPair(tmin, tmax, tnan, cmin, cmax, pmin, pmax, verts[index[i]], verts[index[i]], tme, fst, iip, color, true);
		}
		else
		{
			int i = 0;
			for (; i < (count - 3); i += 6)
			{
				ProcessPair(tmin, tmax, tnan, cmin, cmax, pmin, pmax, verts[index[i + 0]], verts[index[i + 3]], tme, fst, iip, color, false);
				ProcessPair(tmin, tmax, tnan, cmin, cmax, pmin, pmax, verts[index[i + 1]], verts[index[i + 4]], tme, fst, iip, color, false);
				ProcessPair(tmin, tmax, tnan, cmin, cmax, pmin, pmax, verts[index[i + 2]], verts[index[i + 5]], tme, fst, iip, color, true);
			}
			if (count & 1)
			{
				ProcessPair(tmin, tmax, tnan, cmin, cmax, pmin, pmax, verts[index[i + 0]], verts[index[i + 1]], tme, fst, iip, color, false);
				ProcessPair(tmin, tmax, tnan, cmin, cmax, pmin, pmax, verts[index[i + 2]], verts[index[i + 2]], tme, fst, iip, color, true);
			}
		}

		ScanResult out;
		out.write_nan = false;
		out.nan_value = 0;

		const GSVector4 o(xyoffset);
		const GSVector4 s0(1.0f / 16, 1.0f / 16, 2.0f, 1.0f);
		out.min_p = (GSVector4(pmin) - o) * s0;
		out.max_p = (GSVector4(pmax) - o) * s0;
		out.min_p = out.min_p.insert32<0, 2>(GSVector4::load(static_cast<float>(static_cast<u32>(pmin.extract32<2>()))));
		out.max_p = out.max_p.insert32<0, 2>(GSVector4::load(static_cast<float>(static_cast<u32>(pmax.extract32<2>()))));

		if (tme)
		{
			GSVector4 s;
			if (fst)
				s = GSVector4(1.0f / 16, 1.0f).xxyy();
			else
				s = GSVector4(1 << static_cast<int>(tw), 1 << static_cast<int>(th), 1, 1);
			out.min_t = tmin * s;
			out.max_t = tmax * s;
			if (!fst)
			{
				out.nan_value = static_cast<u32>(tnan.mask()) & ~4u;
				out.write_nan = true;
			}
		}
		else
		{
			out.min_t = GSVector4::zero();
			out.max_t = GSVector4::zero();
			out.nan_value = 0;
			out.write_nan = true;
		}

		if (color)
		{
			out.min_c = cmin.u8to32();
			out.max_c = cmax.u8to32();
		}
		else
		{
			out.min_c = GSVector4i::zero();
			out.max_c = GSVector4i::zero();
		}
		return out;
	}

	bool SameResult(const GSVertexBounds::Result& a, const ScanResult& b)
	{
		if (memcmp(&a.min_p, &b.min_p, sizeof(GSVector4)) != 0)
			return false;
		if (memcmp(&a.max_p, &b.max_p, sizeof(GSVector4)) != 0)
			return false;
		if (memcmp(&a.min_t, &b.min_t, sizeof(GSVector4)) != 0)
			return false;
		if (memcmp(&a.max_t, &b.max_t, sizeof(GSVector4)) != 0)
			return false;
		if (memcmp(&a.min_c, &b.min_c, sizeof(GSVector4i)) != 0)
			return false;
		if (memcmp(&a.max_c, &b.max_c, sizeof(GSVector4i)) != 0)
			return false;
		if (a.write_nan != b.write_nan)
			return false;
		if (a.nan_value != b.nan_value)
			return false;
		return true;
	}

	GSVertex MakeVert(u16 x, u16 y, u32 z, u8 r, u8 g, u8 b, u8 a, float s, float t, float q, u16 u, u16 v, u32 fog)
	{
		GSVertex out{};
		out.ST.S = s;
		out.ST.T = t;
		out.RGBAQ.R = r;
		out.RGBAQ.G = g;
		out.RGBAQ.B = b;
		out.RGBAQ.A = a;
		out.RGBAQ.Q = q;
		out.XYZ.X = x;
		out.XYZ.Y = y;
		out.XYZ.Z = z;
		out.U = u;
		out.V = v;
		out.FOG = fog;
		return out;
	}

	float MixQ(std::mt19937& rng, int special)
	{
		if (special == 0)
			return 0.0f;
		if (special == 1)
			return 1.0e-40f;
		if (special == 2)
			return 1.0e30f;
		if (special == 3)
			return std::numeric_limits<float>::quiet_NaN();
		std::uniform_real_distribution<float> dist(-8.0f, 8.0f);
		float q = dist(rng);
		if (q == 0.0f)
			q = 1.0f;
		return q;
	}

	void ExpectFoldEqualsReference(const GSVertex* verts, const u16* idx, int count, bool tme, bool fst, bool iip,
		bool color, const GSVector4i& xyof, u32 tw, u32 th)
	{
		GSVertexBounds::Acc acc;
		u32 watermark = 0;
		bool valid = false;
		GSVertexBounds::FoldNewIndices(acc, watermark, valid, verts, idx, 0, static_cast<u32>(count), tme, fst, iip);
		EXPECT_TRUE(valid);
		EXPECT_TRUE(GSVertexBounds::CoversIndices(watermark, idx, count));
		GSVertexBounds::Result fused;
		GSVertexBounds::Finish(acc, tme, fst, color, xyof, tw, th, fused);
		const ScanResult scan = ReferenceScan(verts, idx, count, tme, fst, iip, color, xyof, tw, th);
		EXPECT_EQ(fused.write_nan, scan.write_nan);
		EXPECT_EQ(fused.nan_value, scan.nan_value);
		EXPECT_EQ(memcmp(&fused.min_p, &scan.min_p, sizeof(GSVector4)), 0);
		EXPECT_EQ(memcmp(&fused.max_p, &scan.max_p, sizeof(GSVector4)), 0);
		EXPECT_EQ(memcmp(&fused.min_t, &scan.min_t, sizeof(GSVector4)), 0);
		EXPECT_EQ(memcmp(&fused.max_t, &scan.max_t, sizeof(GSVector4)), 0);
		EXPECT_EQ(memcmp(&fused.min_c, &scan.min_c, sizeof(GSVector4i)), 0);
		EXPECT_EQ(memcmp(&fused.max_c, &scan.max_c, sizeof(GSVector4i)), 0);
		EXPECT_TRUE(SameResult(fused, scan));
	}

} // namespace

TEST(VertexBounds, RandomCombinationsMatchScan)
{
	std::mt19937 rng(141u);
	std::uniform_int_distribution<int> coord(0, 0xFFFF);
	std::uniform_int_distribution<int> byte(0, 255);
	std::uniform_int_distribution<u32> zdist(0, 0x00FFFFFFu);
	std::uniform_real_distribution<float> st(-4.0f, 4.0f);

	const GSVector4i xyof(2048, 2048);
	const u32 tw = 8;
	const u32 th = 8;
	constexpr int kVerts = 12;

	for (int tme = 0; tme < 2; tme++)
	{
		for (int fst = 0; fst < 2; fst++)
		{
			for (int color = 0; color < 2; color++)
			{
				for (int iip = 0; iip < 2; iip++)
				{
					for (int trial = 0; trial < 8; trial++)
					{
						std::vector<GSVertex> verts(kVerts);
						std::vector<u16> idx(kVerts);
						for (int i = 0; i < kVerts; i++)
						{
							const int special = (trial + i) % 5;
							float s = st(rng);
							float tval = st(rng);
							if (special == 3)
							{
								s = std::numeric_limits<float>::quiet_NaN();
								tval = std::numeric_limits<float>::quiet_NaN();
							}
							verts[i] = MakeVert(static_cast<u16>(coord(rng)), static_cast<u16>(coord(rng)), zdist(rng),
								static_cast<u8>(byte(rng)), static_cast<u8>(byte(rng)), static_cast<u8>(byte(rng)),
								static_cast<u8>(byte(rng)), s, tval, MixQ(rng, special),
								static_cast<u16>(coord(rng)), static_cast<u16>(coord(rng)), static_cast<u32>(byte(rng)));
							idx[i] = static_cast<u16>(i);
						}

						const bool tme_b = tme != 0;
						const bool fst_b = tme_b && (fst != 0);
						const bool iip_b = iip != 0;
						const bool color_b = color != 0;

						GSVertexBounds::Acc acc;
						u32 watermark = 0;
						bool valid = false;
						GSVertexBounds::FoldNewIndices(acc, watermark, valid, verts.data(), idx.data(), 0,
							static_cast<u32>(idx.size()), tme_b, fst_b, iip_b);
						ASSERT_TRUE(valid);
						ASSERT_TRUE(GSVertexBounds::CoversIndices(watermark, idx.data(), static_cast<int>(idx.size())));

						GSVertexBounds::Result fused;
						GSVertexBounds::Finish(acc, tme_b, fst_b, color_b, xyof, tw, th, fused);

						const ScanResult scan = ReferenceScan(verts.data(), idx.data(), static_cast<int>(idx.size()),
							tme_b, fst_b, iip_b, color_b, xyof, tw, th);
						EXPECT_TRUE(SameResult(fused, scan))
							<< "tme=" << tme << " fst=" << fst << " color=" << color << " iip=" << iip
							<< " trial=" << trial;
					}
				}
			}
		}
	}
}

TEST(VertexBounds, IncrementalEqualsOneShot)
{
	std::mt19937 rng(42u);
	std::uniform_int_distribution<int> coord(1, 4000);
	constexpr int kVerts = 9;
	std::vector<GSVertex> verts(kVerts);
	std::vector<u16> idx(kVerts);
	for (int i = 0; i < kVerts; i++)
	{
		verts[i] = MakeVert(static_cast<u16>(coord(rng)), static_cast<u16>(coord(rng)), 100u * static_cast<u32>(i + 1),
			static_cast<u8>(10 * i), static_cast<u8>(20 * i), static_cast<u8>(30 * i), 128, 0.5f * i, 0.25f * i, 1.0f + i,
			static_cast<u16>(16 * i), static_cast<u16>(32 * i), 40u);
		idx[i] = static_cast<u16>(i);
	}

	const bool tme = true;
	const bool fst = false;
	const bool iip = true;
	const bool color = true;
	const GSVector4i xyof(0, 0);

	GSVertexBounds::Acc one;
	u32 w1 = 0;
	bool v1 = false;
	GSVertexBounds::FoldNewIndices(one, w1, v1, verts.data(), idx.data(), 0, static_cast<u32>(idx.size()), tme, fst, iip);

	GSVertexBounds::Acc inc;
	u32 w2 = 0;
	bool v2 = false;
	for (u32 begin = 0; begin < idx.size(); begin += 3)
		GSVertexBounds::FoldNewIndices(inc, w2, v2, verts.data(), idx.data(), begin, begin + 3, tme, fst, iip);

	EXPECT_EQ(w1, w2);
	EXPECT_TRUE(v1);
	EXPECT_TRUE(v2);

	GSVertexBounds::Result r1, r2;
	GSVertexBounds::Finish(one, tme, fst, color, xyof, 7, 7, r1);
	GSVertexBounds::Finish(inc, tme, fst, color, xyof, 7, 7, r2);
	EXPECT_EQ(memcmp(&r1.min_p, &r2.min_p, sizeof(GSVector4)), 0);
	EXPECT_EQ(memcmp(&r1.max_p, &r2.max_p, sizeof(GSVector4)), 0);
	EXPECT_EQ(memcmp(&r1.min_t, &r2.min_t, sizeof(GSVector4)), 0);
	EXPECT_EQ(memcmp(&r1.max_t, &r2.max_t, sizeof(GSVector4)), 0);
	EXPECT_EQ(memcmp(&r1.min_c, &r2.min_c, sizeof(GSVector4i)), 0);
	EXPECT_EQ(memcmp(&r1.max_c, &r2.max_c, sizeof(GSVector4i)), 0);
	EXPECT_EQ(r1.nan_value, r2.nan_value);

	const ScanResult scan = ReferenceScan(verts.data(), idx.data(), kVerts, tme, fst, iip, color, xyof, 7, 7);
	EXPECT_TRUE(SameResult(r1, scan));
	EXPECT_TRUE(SameResult(r2, scan));
}

TEST(VertexBounds, CoversIndicesRejectsPastWatermark)
{
	const u16 idx[] = {0, 1, 2};
	EXPECT_TRUE(GSVertexBounds::CoversIndices(3, idx, 3));
	EXPECT_FALSE(GSVertexBounds::CoversIndices(2, idx, 3));
}

TEST(VertexBounds, QZero)
{
	const GSVector4i xyof(2048, 2048);
	const u16 idx[] = {0, 1, 2};
	GSVertex verts[3] = {
		MakeVert(16, 32, 1, 1, 2, 3, 4, 1.0f, 2.0f, 0.0f, 8, 16, 0),
		MakeVert(48, 64, 2, 5, 6, 7, 8, 3.0f, 4.0f, 0.0f, 24, 32, 0),
		MakeVert(80, 96, 3, 9, 10, 11, 12, 5.0f, 6.0f, 0.0f, 40, 48, 0),
	};
	ExpectFoldEqualsReference(verts, idx, 3, true, false, true, true, xyof, 8, 8);
}

TEST(VertexBounds, QFltMin)
{
	const GSVector4i xyof(2048, 2048);
	const u16 idx[] = {0, 1, 2};
	GSVertex verts[3] = {
		MakeVert(16, 32, 1, 1, 2, 3, 4, 1.0f, 2.0f, FLT_MIN, 8, 16, 0),
		MakeVert(48, 64, 2, 5, 6, 7, 8, 3.0f, 4.0f, FLT_MIN, 24, 32, 0),
		MakeVert(80, 96, 3, 9, 10, 11, 12, 5.0f, 6.0f, FLT_MIN, 40, 48, 0),
	};
	ExpectFoldEqualsReference(verts, idx, 3, true, false, true, true, xyof, 8, 8);
}

TEST(VertexBounds, QTiny)
{
	const GSVector4i xyof(2048, 2048);
	const u16 idx[] = {0, 1, 2};
	GSVertex verts[3] = {
		MakeVert(16, 32, 1, 1, 2, 3, 4, 1.0f, 2.0f, 1e-30f, 8, 16, 0),
		MakeVert(48, 64, 2, 5, 6, 7, 8, 3.0f, 4.0f, 1e-30f, 24, 32, 0),
		MakeVert(80, 96, 3, 9, 10, 11, 12, 5.0f, 6.0f, 1e-30f, 40, 48, 0),
	};
	ExpectFoldEqualsReference(verts, idx, 3, true, false, true, true, xyof, 8, 8);
}

TEST(VertexBounds, QHuge)
{
	const GSVector4i xyof(2048, 2048);
	const u16 idx[] = {0, 1, 2};
	GSVertex verts[3] = {
		MakeVert(16, 32, 1, 1, 2, 3, 4, 1.0f, 2.0f, 1e30f, 8, 16, 0),
		MakeVert(48, 64, 2, 5, 6, 7, 8, 3.0f, 4.0f, 1e30f, 24, 32, 0),
		MakeVert(80, 96, 3, 9, 10, 11, 12, 5.0f, 6.0f, 1e30f, 40, 48, 0),
	};
	ExpectFoldEqualsReference(verts, idx, 3, true, false, true, true, xyof, 8, 8);
}

TEST(VertexBounds, QNegative)
{
	const GSVector4i xyof(2048, 2048);
	const u16 idx[] = {0, 1, 2};
	GSVertex verts[3] = {
		MakeVert(16, 32, 1, 1, 2, 3, 4, 1.0f, 2.0f, -2.0f, 8, 16, 0),
		MakeVert(48, 64, 2, 5, 6, 7, 8, 3.0f, 4.0f, -0.5f, 24, 32, 0),
		MakeVert(80, 96, 3, 9, 10, 11, 12, 5.0f, 6.0f, -8.0f, 40, 48, 0),
	};
	ExpectFoldEqualsReference(verts, idx, 3, true, false, true, true, xyof, 8, 8);
}

TEST(VertexBounds, SNaNNonFst)
{
	const GSVector4i xyof(2048, 2048);
	const u16 idx[] = {0, 1, 2};
	const float nan = std::numeric_limits<float>::quiet_NaN();
	GSVertex verts[3] = {
		MakeVert(16, 32, 1, 1, 2, 3, 4, nan, 2.0f, 1.0f, 8, 16, 0),
		MakeVert(48, 64, 2, 5, 6, 7, 8, 3.0f, 4.0f, 1.0f, 24, 32, 0),
		MakeVert(80, 96, 3, 9, 10, 11, 12, 5.0f, 6.0f, 1.0f, 40, 48, 0),
	};
	ExpectFoldEqualsReference(verts, idx, 3, true, false, true, true, xyof, 8, 8);
}

TEST(VertexBounds, TNaNNonFst)
{
	const GSVector4i xyof(2048, 2048);
	const u16 idx[] = {0, 1, 2};
	const float nan = std::numeric_limits<float>::quiet_NaN();
	GSVertex verts[3] = {
		MakeVert(16, 32, 1, 1, 2, 3, 4, 1.0f, nan, 1.0f, 8, 16, 0),
		MakeVert(48, 64, 2, 5, 6, 7, 8, 3.0f, 4.0f, 1.0f, 24, 32, 0),
		MakeVert(80, 96, 3, 9, 10, 11, 12, 5.0f, 6.0f, 1.0f, 40, 48, 0),
	};
	ExpectFoldEqualsReference(verts, idx, 3, true, false, true, true, xyof, 8, 8);
}

TEST(VertexBounds, SInfNonFst)
{
	const GSVector4i xyof(2048, 2048);
	const u16 idx[] = {0, 1, 2};
	const float inf = std::numeric_limits<float>::infinity();
	GSVertex verts[3] = {
		MakeVert(16, 32, 1, 1, 2, 3, 4, inf, 2.0f, 1.0f, 8, 16, 0),
		MakeVert(48, 64, 2, 5, 6, 7, 8, 3.0f, 4.0f, 1.0f, 24, 32, 0),
		MakeVert(80, 96, 3, 9, 10, 11, 12, 5.0f, 6.0f, 1.0f, 40, 48, 0),
	};
	ExpectFoldEqualsReference(verts, idx, 3, true, false, true, true, xyof, 8, 8);
}

TEST(VertexBounds, TInfNonFst)
{
	const GSVector4i xyof(2048, 2048);
	const u16 idx[] = {0, 1, 2};
	const float inf = std::numeric_limits<float>::infinity();
	GSVertex verts[3] = {
		MakeVert(16, 32, 1, 1, 2, 3, 4, 1.0f, inf, 1.0f, 8, 16, 0),
		MakeVert(48, 64, 2, 5, 6, 7, 8, 3.0f, 4.0f, 1.0f, 24, 32, 0),
		MakeVert(80, 96, 3, 9, 10, 11, 12, 5.0f, 6.0f, 1.0f, 40, 48, 0),
	};
	ExpectFoldEqualsReference(verts, idx, 3, true, false, true, true, xyof, 8, 8);
}

TEST(VertexBounds, FstLargeUV)
{
	const GSVector4i xyof(2048, 2048);
	const u16 idx[] = {0, 1, 2};
	GSVertex verts[3] = {
		MakeVert(16, 32, 1, 1, 2, 3, 4, 1.0f, 2.0f, 1.0f, 0xFFFF, 0xFFFF, 0),
		MakeVert(48, 64, 2, 5, 6, 7, 8, 3.0f, 4.0f, 1.0f, 0x8000, 0, 0),
		MakeVert(80, 96, 3, 9, 10, 11, 12, 5.0f, 6.0f, 1.0f, 0, 0xFFFF, 0),
	};
	ExpectFoldEqualsReference(verts, idx, 3, true, true, true, true, xyof, 8, 8);
}

TEST(VertexBounds, ColorExtremesIipColor)
{
	const GSVector4i xyof(2048, 2048);
	const u16 idx[] = {0, 1, 2};
	GSVertex verts[3] = {
		MakeVert(16, 32, 10, 0, 0, 0, 0, 1.0f, 2.0f, 1.0f, 8, 16, 0),
		MakeVert(48, 64, 20, 255, 255, 255, 255, 3.0f, 4.0f, 1.0f, 24, 32, 0),
		MakeVert(80, 96, 30, 0, 255, 0, 255, 5.0f, 6.0f, 1.0f, 40, 48, 0),
	};
	for (int iip = 0; iip < 2; iip++)
	{
		for (int color = 0; color < 2; color++)
		{
			ExpectFoldEqualsReference(verts, idx, 3, true, false, iip != 0, color != 0, xyof, 8, 8);
		}
	}
}

TEST(VertexBounds, ZZeroAndMax)
{
	const GSVector4i xyof(2048, 2048);
	const u16 idx[] = {0, 1, 2};
	GSVertex verts[3] = {
		MakeVert(16, 32, 0, 1, 2, 3, 4, 1.0f, 2.0f, 1.0f, 8, 16, 0),
		MakeVert(48, 64, 0xFFFFFFFFu, 5, 6, 7, 8, 3.0f, 4.0f, 1.0f, 24, 32, 0),
		MakeVert(80, 96, 0x80000000u, 9, 10, 11, 12, 5.0f, 6.0f, 1.0f, 40, 48, 0),
	};
	ExpectFoldEqualsReference(verts, idx, 3, true, false, true, true, xyof, 8, 8);
}

TEST(VertexBounds, XYExtremesWithOffset)
{
	const GSVector4i xyof(2048, 4096);
	const u16 idx[] = {0, 1, 2};
	GSVertex verts[3] = {
		MakeVert(0, 0, 1, 1, 2, 3, 4, 1.0f, 2.0f, 1.0f, 8, 16, 0),
		MakeVert(0xFFFF, 0xFFFF, 2, 5, 6, 7, 8, 3.0f, 4.0f, 1.0f, 24, 32, 0),
		MakeVert(0, 0xFFFF, 3, 9, 10, 11, 12, 5.0f, 6.0f, 1.0f, 40, 48, 0),
	};
	ExpectFoldEqualsReference(verts, idx, 3, false, false, true, true, xyof, 8, 8);
}

TEST(VertexBounds, WriteNanTmeFst)
{
	const GSVector4i xyof(2048, 2048);
	const u16 idx[] = {0, 1, 2};
	GSVertex verts[3] = {
		MakeVert(16, 32, 1, 1, 2, 3, 4, 1.0f, 2.0f, 1.0f, 8, 16, 0),
		MakeVert(48, 64, 2, 5, 6, 7, 8, 3.0f, 4.0f, 1.0f, 24, 32, 0),
		MakeVert(80, 96, 3, 9, 10, 11, 12, 5.0f, 6.0f, 1.0f, 40, 48, 0),
	};
	for (int tme = 0; tme < 2; tme++)
	{
		for (int fst = 0; fst < 2; fst++)
		{
			const bool tme_b = tme != 0;
			const bool fst_b = fst != 0;
			GSVertexBounds::Acc acc;
			u32 watermark = 0;
			bool valid = false;
			GSVertexBounds::FoldNewIndices(acc, watermark, valid, verts, idx, 0, 3, tme_b, fst_b, true);
			EXPECT_TRUE(valid);
			GSVertexBounds::Result fused;
			GSVertexBounds::Finish(acc, tme_b, fst_b, true, xyof, 8, 8, fused);
			const ScanResult scan = ReferenceScan(verts, idx, 3, tme_b, fst_b, true, true, xyof, 8, 8);
			const bool expect_write = tme_b ? !fst_b : true;
			EXPECT_EQ(fused.write_nan, expect_write) << "tme=" << tme << " fst=" << fst;
			EXPECT_EQ(scan.write_nan, expect_write) << "tme=" << tme << " fst=" << fst;
			EXPECT_TRUE(SameResult(fused, scan)) << "tme=" << tme << " fst=" << fst;
		}
	}
}

TEST(VertexBounds, WatermarkLoweredRefold)
{
	const GSVector4i xyof(1024, 2048);
	constexpr int kVerts = 9;
	std::vector<GSVertex> verts(kVerts);
	std::vector<u16> idx(kVerts);
	for (int i = 0; i < kVerts; i++)
	{
		verts[i] = MakeVert(static_cast<u16>(16 * (i + 1)), static_cast<u16>(32 * (i + 1)),
			100u * static_cast<u32>(i + 1), static_cast<u8>(10 * i), static_cast<u8>(20 * i),
			static_cast<u8>(30 * i), 128, 0.5f * static_cast<float>(i), 0.25f * static_cast<float>(i),
			1.0f + static_cast<float>(i), static_cast<u16>(16 * i), static_cast<u16>(32 * i), 40u);
		idx[i] = static_cast<u16>(i);
	}

	const bool tme = true;
	const bool fst = false;
	const bool iip = true;
	const bool color = true;

	GSVertexBounds::Acc one;
	u32 w1 = 0;
	bool v1 = false;
	GSVertexBounds::FoldNewIndices(one, w1, v1, verts.data(), idx.data(), 0, static_cast<u32>(idx.size()), tme, fst, iip);

	GSVertexBounds::Acc inc;
	u32 w2 = 0;
	bool v2 = false;
	GSVertexBounds::FoldNewIndices(inc, w2, v2, verts.data(), idx.data(), 0, static_cast<u32>(idx.size()), tme, fst, iip);
	w2 = 3;
	GSVertexBounds::FoldNewIndices(inc, w2, v2, verts.data(), idx.data(), 3, static_cast<u32>(idx.size()), tme, fst, iip);

	EXPECT_TRUE(v1);
	EXPECT_TRUE(v2);

	GSVertexBounds::Result r1, r2;
	GSVertexBounds::Finish(one, tme, fst, color, xyof, 7, 7, r1);
	GSVertexBounds::Finish(inc, tme, fst, color, xyof, 7, 7, r2);
	EXPECT_EQ(memcmp(&r1.min_p, &r2.min_p, sizeof(GSVector4)), 0);
	EXPECT_EQ(memcmp(&r1.max_p, &r2.max_p, sizeof(GSVector4)), 0);
	EXPECT_EQ(memcmp(&r1.min_t, &r2.min_t, sizeof(GSVector4)), 0);
	EXPECT_EQ(memcmp(&r1.max_t, &r2.max_t, sizeof(GSVector4)), 0);
	EXPECT_EQ(memcmp(&r1.min_c, &r2.min_c, sizeof(GSVector4i)), 0);
	EXPECT_EQ(memcmp(&r1.max_c, &r2.max_c, sizeof(GSVector4i)), 0);
	EXPECT_EQ(r1.write_nan, r2.write_nan);
	EXPECT_EQ(r1.nan_value, r2.nan_value);

	const ScanResult scan = ReferenceScan(verts.data(), idx.data(), kVerts, tme, fst, iip, color, xyof, 7, 7);
	EXPECT_TRUE(SameResult(r1, scan));
	EXPECT_TRUE(SameResult(r2, scan));
}

TEST(VertexBounds, SignedZeroScanPairingFlatShaded)
{
#ifndef ARCH_ARM64
	GTEST_SKIP() << "order-dependent signed-zero min/max on x86";
#endif
	const GSVector4i xyof(2048, 2048);
	const float n0 = -0.0f;
	const float p0 = +0.0f;
	const u16 idx[] = {0, 1, 2, 3, 4, 5};
	GSVertex verts[6] = {
		MakeVert(16, 32, 1, 1, 2, 3, 4, 1.0f, 1.0f, 1.0f, 8, 16, 0),
		MakeVert(48, 64, 2, 5, 6, 7, 8, 1.0f, 1.0f, 1.0f, 24, 32, 0),
		MakeVert(80, 96, 3, 9, 10, 11, 12, n0, 1.0f, 1.0f, 40, 48, 0),
		MakeVert(112, 128, 4, 13, 14, 15, 16, 1.0f, 1.0f, 1.0f, 56, 64, 0),
		MakeVert(144, 160, 5, 17, 18, 19, 20, p0, 1.0f, 1.0f, 72, 80, 0),
		MakeVert(176, 192, 6, 21, 22, 23, 24, 1.0f, 1.0f, 1.0f, 88, 96, 0),
	};
	const bool tme = true;
	const bool fst = false;
	const bool iip = false;
	const bool color = true;
	GSVertexBounds::Acc acc;
	u32 watermark = 0;
	bool valid = false;
	GSVertexBounds::FoldNewIndices(acc, watermark, valid, verts, idx, 0, 6, tme, fst, iip);
	ASSERT_TRUE(valid);
	GSVertexBounds::Result fused;
	GSVertexBounds::Finish(acc, tme, fst, color, xyof, 8, 8, fused);
	const ScanResult scan = ReferenceScan(verts, idx, 6, tme, fst, iip, color, xyof, 8, 8);
	EXPECT_EQ(memcmp(&fused.min_t, &scan.min_t, sizeof(GSVector4)), 0);
	EXPECT_EQ(memcmp(&fused.max_t, &scan.max_t, sizeof(GSVector4)), 0);
	EXPECT_TRUE(SameResult(fused, scan));
}
