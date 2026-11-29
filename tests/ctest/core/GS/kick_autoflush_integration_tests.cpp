// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include "GS/GS.h"
#include "GS/GSState.h"
#include "GS/GSUtil.h"

#include <gtest/gtest.h>

#include <cstdio>
#include <cstring>
#include <utility>
#include <vector>

namespace
{

	struct Vert
	{
		u16 x;
		u16 y;
		float s;
		float t;
		float q;
		u8 r;
		u8 g;
		u8 b;
		u8 a;
		u32 z;
		u8 f;
	};

	struct DrawRecord
	{
		GS_PRIM_CLASS primclass = GS_INVALID_CLASS;
		GSState::GSFlushReason flush_reason = GSState::UNKNOWN;
		u32 index_tail = 0;
		std::vector<u16> indices;
		std::vector<GSVertex> vertices;
	};

	struct BufferTail
	{
		u32 vertex_head = 0;
		u32 vertex_tail = 0;
		u32 vertex_next = 0;
		u32 index_tail = 0;
		std::vector<GSVertex> leftover;
	};

	class RecordingRenderer final : public GSState
	{
	public:
		std::vector<DrawRecord> draws;
		alignas(64) GSPrivRegSet regs{};

		RecordingRenderer()
		{
			SetRegsMem(reinterpret_cast<u8*>(&regs));
		}

		void Draw() override
		{
			DrawRecord rec;
			rec.primclass = GSUtil::GetPrimClass(PRIM->PRIM);
			rec.flush_reason = m_state_flush_reason;
			rec.index_tail = m_index->tail;
			rec.indices.assign(m_index->buff, m_index->buff + m_index->tail);
			rec.vertices.resize(m_index->tail);
			for (u32 i = 0; i < m_index->tail; i++)
				rec.vertices[i] = m_vertex->buff[m_index->buff[i]];
			draws.push_back(std::move(rec));
		}

		BufferTail CaptureTail() const
		{
			BufferTail tail;
			tail.vertex_head = m_vertex->head;
			tail.vertex_tail = m_vertex->tail;
			tail.vertex_next = m_vertex->next;
			tail.index_tail = m_index->tail;
			if (m_vertex->tail > 0)
				tail.leftover.assign(m_vertex->buff, m_vertex->buff + m_vertex->tail);
			return tail;
		}
	};

	void AppendAD(std::vector<GIFPackedReg>& pkt, u8 addr, u64 data)
	{
		GIFPackedReg r{};
		r.A_D.DATA = data;
		r.A_D.ADDR = addr;
		pkt.push_back(r);
	}

	void AppendADReg(std::vector<GIFPackedReg>& pkt, u8 addr, const GIFReg& reg)
	{
		AppendAD(pkt, addr, reg.U64);
	}

	GIFPackedReg MakePackedTag(u32 nloop, u32 nreg, u64 regs, bool pre, u32 prim, bool eop)
	{
		GIFPackedReg slot{};
		auto* tag = reinterpret_cast<GIFTag*>(&slot);
		tag->NLOOP = nloop;
		tag->EOP = eop ? 1 : 0;
		tag->PRE = pre ? 1 : 0;
		tag->PRIM = prim;
		tag->FLG = GIF_FLG_PACKED;
		tag->NREG = nreg;
		tag->REGS = regs;
		return slot;
	}

	u32 PrimBits(u32 prim)
	{
		return prim | (1u << 3) | (1u << 4);
	}

	std::vector<GIFPackedReg> MakeSetupPacket(u32 prim)
	{
		std::vector<GIFPackedReg> pkt;
		pkt.push_back(MakePackedTag(9, 1, 0xe, false, 0, true));

		GIFReg prmodecont{};
		prmodecont.PRMODECONT.AC = 1;
		AppendADReg(pkt, GIF_A_D_REG_PRMODECONT, prmodecont);

		GIFReg primreg{};
		primreg.PRIM.PRIM = prim;
		primreg.PRIM.IIP = 1;
		primreg.PRIM.TME = 1;
		primreg.PRIM.FST = 0;
		AppendADReg(pkt, GIF_A_D_REG_PRIM, primreg);

		GIFReg frame{};
		frame.FRAME.FBP = 0;
		frame.FRAME.FBW = 10;
		frame.FRAME.PSM = PSMCT32;
		frame.FRAME.FBMSK = 0;
		AppendADReg(pkt, GIF_A_D_REG_FRAME_1, frame);

		GIFReg zbuf{};
		zbuf.ZBUF.ZBP = 10;
		zbuf.ZBUF.PSM = PSMZ32;
		zbuf.ZBUF.ZMSK = 1;
		AppendADReg(pkt, GIF_A_D_REG_ZBUF_1, zbuf);

		GIFReg tex0{};
		tex0.TEX0.TBP0 = 0;
		tex0.TEX0.TBW = 10;
		tex0.TEX0.PSM = PSMCT32;
		tex0.TEX0.TW = 8;
		tex0.TEX0.TH = 8;
		tex0.TEX0.TCC = 1;
		tex0.TEX0.TFX = TFX_MODULATE;
		AppendADReg(pkt, GIF_A_D_REG_TEX0_1, tex0);

		GIFReg tex1{};
		AppendADReg(pkt, GIF_A_D_REG_TEX1_1, tex1);

		GIFReg xyoff{};
		AppendADReg(pkt, GIF_A_D_REG_XYOFFSET_1, xyoff);

		GIFReg scissor{};
		scissor.SCISSOR.SCAX0 = 0;
		scissor.SCISSOR.SCAX1 = 1023;
		scissor.SCISSOR.SCAY0 = 0;
		scissor.SCISSOR.SCAY1 = 1023;
		AppendADReg(pkt, GIF_A_D_REG_SCISSOR_1, scissor);

		GIFReg test{};
		AppendADReg(pkt, GIF_A_D_REG_TEST_1, test);

		return pkt;
	}

	std::vector<Vert> MakeVertices(u32 prim, u32 count)
	{
		std::vector<Vert> verts(count);
		constexpr float tex_size = 256.0f;
		for (u32 i = 0; i < count; i++)
		{
			Vert& v = verts[i];
			const bool cull = (i % 17u) == 16u;
			u32 px = 0;
			u32 py = 0;
			if (prim == GS_SPRITE)
			{
				const u32 sprite = i / 2;
				const u32 corner = i & 1u;
				px = (sprite * 8u) % 192u + corner * 32u;
				py = corner * 40u;
			}
			else if (prim == GS_TRIANGLELIST)
			{
				const u32 tri = i / 3;
				const u32 corner = i % 3;
				px = (tri * 8u) % 192u + (corner == 1 ? 24u : (corner == 2 ? 12u : 0u));
				py = corner == 2 ? 40u : 0u;
			}
			else if (prim == GS_TRIANGLEFAN)
			{
				if (i == 0)
				{
					px = 32;
					py = 24;
				}
				else
				{
					px = (i * 8u) % 192u;
					py = (i & 1u) ? 48u : 0u;
				}
			}
			else
			{
				px = (i * 8u) % 192u;
				py = (i & 1u) ? 48u : 0u;
			}

			if (cull)
				px = 2000;

			v.x = static_cast<u16>(px << 4);
			v.y = static_cast<u16>(py << 4);
			v.s = static_cast<float>(px) / tex_size;
			v.t = static_cast<float>(py) / tex_size;
			v.q = 1.0f;
			v.r = 0x80;
			v.g = 0x40;
			v.b = 0x20;
			v.a = 0x80;
			v.z = 1;
			v.f = 0;
		}
		return verts;
	}

	std::vector<GIFPackedReg> MakePackedVertexPacket(u32 prim, const std::vector<Vert>& verts)
	{
		std::vector<GIFPackedReg> pkt;
		pkt.push_back(MakePackedTag(static_cast<u32>(verts.size()), 3, 0x412, true, PrimBits(prim), true));
		for (const Vert& v : verts)
		{
			GIFPackedReg stq{};
			stq.STQ.S = v.s;
			stq.STQ.T = v.t;
			stq.STQ.Q = v.q;
			pkt.push_back(stq);

			GIFPackedReg rgba{};
			rgba.RGBA.R = v.r;
			rgba.RGBA.G = v.g;
			rgba.RGBA.B = v.b;
			rgba.RGBA.A = v.a;
			pkt.push_back(rgba);

			GIFPackedReg xyz{};
			xyz.XYZF2.X = v.x;
			xyz.XYZF2.Y = v.y;
			xyz.XYZF2.Z = v.z;
			xyz.XYZF2.F = v.f;
			xyz.XYZF2.ADC = 0;
			pkt.push_back(xyz);
		}
		return pkt;
	}

	std::vector<GIFPackedReg> MakeScalarVertexPacket(u32 prim, const std::vector<Vert>& verts)
	{
		std::vector<GIFPackedReg> pkt;
		const u32 nloop = static_cast<u32>(verts.size() * 3);
		pkt.push_back(MakePackedTag(nloop, 1, 0xe, true, PrimBits(prim), true));
		for (const Vert& v : verts)
		{
			GIFReg st{};
			st.ST.S = v.s;
			st.ST.T = v.t;
			AppendADReg(pkt, GIF_A_D_REG_ST, st);

			GIFReg rgbaq{};
			rgbaq.RGBAQ.R = v.r;
			rgbaq.RGBAQ.G = v.g;
			rgbaq.RGBAQ.B = v.b;
			rgbaq.RGBAQ.A = v.a;
			rgbaq.RGBAQ.Q = v.q;
			AppendADReg(pkt, GIF_A_D_REG_RGBAQ, rgbaq);

			GIFReg xyzf{};
			xyzf.XYZF.X = v.x;
			xyzf.XYZF.Y = v.y;
			xyzf.XYZF.Z = v.z;
			xyzf.XYZF.F = v.f;
			AppendADReg(pkt, GIF_A_D_REG_XYZF2, xyzf);
		}
		return pkt;
	}

	void TransferPacket(GSState& gs, const std::vector<GIFPackedReg>& pkt)
	{
		gs.Transfer<3>(reinterpret_cast<const u8*>(pkt.data()), static_cast<u32>(pkt.size()));
	}

	void ConfigureGS(GSHWAutoFlushLevel level)
	{
		GSConfig.UpscaleMultiplier = 1.0f;
		GSConfig.UserHacks_AutoFlush = level;
		GSConfig.UserHacks_DrawBuffering = false;
		GSConfig.AutoFlushSW = false;
	}

	bool DrawsEqual(const std::vector<DrawRecord>& a, const std::vector<DrawRecord>& b)
	{
		if (a.size() != b.size())
			return false;
		for (size_t i = 0; i < a.size(); i++)
		{
			if (a[i].primclass != b[i].primclass)
				return false;
			if (a[i].flush_reason != b[i].flush_reason)
				return false;
			if (a[i].index_tail != b[i].index_tail)
				return false;
			if (a[i].indices != b[i].indices)
				return false;
			if (a[i].vertices.size() != b[i].vertices.size())
				return false;
			for (size_t v = 0; v < a[i].vertices.size(); v++)
			{
				if (std::memcmp(&a[i].vertices[v], &b[i].vertices[v], sizeof(GSVertex)) != 0)
					return false;
			}
		}
		return true;
	}

	bool TailsEqual(const BufferTail& a, const BufferTail& b)
	{
		if (a.vertex_head != b.vertex_head || a.vertex_tail != b.vertex_tail || a.vertex_next != b.vertex_next)
			return false;
		if (a.index_tail != b.index_tail)
			return false;
		if (a.leftover.size() != b.leftover.size())
			return false;
		for (size_t i = 0; i < a.leftover.size(); i++)
		{
			if (std::memcmp(&a.leftover[i], &b.leftover[i], sizeof(GSVertex)) != 0)
				return false;
		}
		return true;
	}

	struct KickCase
	{
		GSHWAutoFlushLevel level;
		u32 prim;
		const char* name;
	};

	void PrintTo(const KickCase& c, std::ostream* os)
	{
		*os << c.name;
	}

	class KickAutoFlushIntegration : public ::testing::TestWithParam<KickCase>
	{
	};

} // namespace

TEST_P(KickAutoFlushIntegration, PackedMatchesScalar)
{
	const KickCase c = GetParam();
	ConfigureGS(c.level);

	const std::vector<Vert> verts = MakeVertices(c.prim, 210);
	const std::vector<GIFPackedReg> setup = MakeSetupPacket(c.prim);
	const std::vector<GIFPackedReg> packed = MakePackedVertexPacket(c.prim, verts);
	const std::vector<GIFPackedReg> scalar = MakeScalarVertexPacket(c.prim, verts);

	RecordingRenderer path_c;
	TransferPacket(path_c, setup);
	TransferPacket(path_c, packed);
	path_c.Flush(GSState::GSTRANSFER);
	const BufferTail tail_c = path_c.CaptureTail();

	RecordingRenderer path_s;
	TransferPacket(path_s, setup);
	TransferPacket(path_s, scalar);
	path_s.Flush(GSState::GSTRANSFER);
	const BufferTail tail_s = path_s.CaptureTail();

	std::fprintf(stderr, "KickAutoFlush %s C=%zu S=%zu\n", c.name, path_c.draws.size(), path_s.draws.size());

	EXPECT_TRUE(DrawsEqual(path_c.draws, path_s.draws))
		<< "path C draws=" << path_c.draws.size() << " path S draws=" << path_s.draws.size()
		<< " level=" << static_cast<int>(c.level) << " prim=" << c.prim;
	EXPECT_TRUE(TailsEqual(tail_c, tail_s));

	if (c.level == GSHWAutoFlushLevel::Enabled &&
		(c.prim == GS_TRIANGLESTRIP || c.prim == GS_TRIANGLELIST || c.prim == GS_TRIANGLEFAN))
	{
		EXPECT_GT(path_s.draws.size(), 1u)
			<< "Enabled triangle path S did not mid-packet flush";
	}
	if (c.level == GSHWAutoFlushLevel::SpritesOnly && c.prim == GS_SPRITE)
	{
		EXPECT_GT(path_s.draws.size(), 1u)
			<< "SpritesOnly sprite path S did not mid-packet flush";
	}
}

INSTANTIATE_TEST_SUITE_P(
	Cases, KickAutoFlushIntegration,
	::testing::Values(
		KickCase{GSHWAutoFlushLevel::Disabled, GS_TRIANGLESTRIP, "Disabled_Strip"},
		KickCase{GSHWAutoFlushLevel::Disabled, GS_TRIANGLELIST, "Disabled_List"},
		KickCase{GSHWAutoFlushLevel::Disabled, GS_SPRITE, "Disabled_Sprite"},
		KickCase{GSHWAutoFlushLevel::Disabled, GS_TRIANGLEFAN, "Disabled_Fan"},
		KickCase{GSHWAutoFlushLevel::SpritesOnly, GS_TRIANGLESTRIP, "SpritesOnly_Strip"},
		KickCase{GSHWAutoFlushLevel::SpritesOnly, GS_TRIANGLELIST, "SpritesOnly_List"},
		KickCase{GSHWAutoFlushLevel::SpritesOnly, GS_SPRITE, "SpritesOnly_Sprite"},
		KickCase{GSHWAutoFlushLevel::SpritesOnly, GS_TRIANGLEFAN, "SpritesOnly_Fan"},
		KickCase{GSHWAutoFlushLevel::Enabled, GS_TRIANGLESTRIP, "Enabled_Strip"},
		KickCase{GSHWAutoFlushLevel::Enabled, GS_TRIANGLELIST, "Enabled_List"},
		KickCase{GSHWAutoFlushLevel::Enabled, GS_SPRITE, "Enabled_Sprite"},
		KickCase{GSHWAutoFlushLevel::Enabled, GS_TRIANGLEFAN, "Enabled_Fan"}));
