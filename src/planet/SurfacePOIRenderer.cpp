// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for the details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "SurfacePOIRenderer.h"

#include "BaseSphere.h"
#include "Frame.h"
#include "Game.h"
#include "Pi.h"
#include "Planet.h"
#include "Player.h"
#include "collider/Geom.h"
#include "collider/GeomTree.h"
#include "galaxy/StarSystem.h"
#include "galaxy/SystemBody.h"
#include "graphics/Material.h"
#include "graphics/RenderState.h"
#include "graphics/Renderer.h"
#include "graphics/VertexArray.h"
#include "graphics/VertexBuffer.h"
#include "lua/LuaEvent.h"
#include "terrain/PlanetaryGeology.h"
#include "terrain/Terrain.h"

#include <algorithm>
#include <cmath>

namespace {

matrix3x3d BuildOrientedBasis(const vector3d &upDir, const vector3d &refDir, double yawRad)
{
	vector3d up = upDir.Normalized();
	vector3d ref = (refDir - up * refDir.Dot(up));
	if (ref.LengthSqr() < 1e-8) {
		vector3d e, n;
		PlanetaryGeology::GetTangentBasis(up, e, n);
		ref = e;
	} else {
		ref.Normalize();
	}
	const double c = std::cos(yawRad);
	const double s = std::sin(yawRad);
	vector3d fwd = up.Cross(ref).Normalized();
	vector3d right = (ref * c + fwd * s).Normalized();
	fwd = up.Cross(right).Normalized();
	return matrix3x3d::FromVectors(right, up, fwd);
}

matrix3x3d BuildTangentOrientation(const vector3d &unitDir, double yawRad)
{
	vector3d east, north;
	PlanetaryGeology::GetTangentBasis(unitDir, east, north);
	return BuildOrientedBasis(unitDir, east, yawRad);
}

vector3d SampleTerrainNormal(const Planet *planet, const vector3d &unitDir, double planetRad, double epsM = 4.0)
{
	vector3d east, north;
	PlanetaryGeology::GetTangentBasis(unitDir, east, north);
	const double epsRad = epsM / std::max(100.0, planetRad);
	const vector3d uE = (unitDir + east * epsRad).Normalized();
	const vector3d uW = (unitDir - east * epsRad).Normalized();
	const vector3d uN = (unitDir + north * epsRad).Normalized();
	const vector3d uS = (unitDir - north * epsRad).Normalized();

	const vector3d pE = uE * planet->GetTerrainHeight(uE);
	const vector3d pW = uW * planet->GetTerrainHeight(uW);
	const vector3d pN = uN * planet->GetTerrainHeight(uN);
	const vector3d pS = uS * planet->GetTerrainHeight(uS);

	vector3d n = (pE - pW).Cross(pN - pS).NormalizedSafe();
	if (n.Dot(unitDir) < 0.0)
		n = -n;
	return (n.LengthSqr() > 0.5) ? n : unitDir;
}

class MeshBuilder {
public:
	explicit MeshBuilder(bool withNormal = true) :
		m_withNormal(withNormal),
		m_va(withNormal
				? (Graphics::ATTRIB_POSITION | Graphics::ATTRIB_NORMAL | Graphics::ATTRIB_DIFFUSE)
				: (Graphics::ATTRIB_POSITION | Graphics::ATTRIB_DIFFUSE))
	{
	}

	void AddTri(const vector3f &a, const vector3f &b, const vector3f &c, const Color &ca, const Color &cb, const Color &cc, bool recordCol = false)
	{
		const uint16_t base = static_cast<uint16_t>(m_va.GetNumVerts());
		if (m_withNormal) {
			vector3f n = (b - a).Cross(c - a).NormalizedSafe();
			if (n.LengthSqr() < 0.01f)
				n = vector3f(0.f, 1.f, 0.f);
			m_va.Add(a, ca, n);
			m_va.Add(b, cb, n);
			m_va.Add(c, cc, n);
		} else {
			m_va.Add(a, ca);
			m_va.Add(b, cb);
			m_va.Add(c, cc);
		}
		m_indices.push_back(base);
		m_indices.push_back(base + 1);
		m_indices.push_back(base + 2);

		if (recordCol) {
			const uint32_t cbase = static_cast<uint32_t>(m_colVerts.size());
			m_colVerts.push_back(a);
			m_colVerts.push_back(b);
			m_colVerts.push_back(c);
			m_colIndices.push_back(cbase);
			m_colIndices.push_back(cbase + 1);
			m_colIndices.push_back(cbase + 2);
		}
	}

	void AddQuad(const vector3f &v00, const vector3f &v10, const vector3f &v11, const vector3f &v01,
		const Color &c00, const Color &c10, const Color &c11, const Color &c01, bool recordCol = false)
	{
		AddTri(v00, v10, v11, c00, c10, c11, recordCol);
		AddTri(v00, v11, v01, c00, c11, c01, recordCol);
	}

	void AddBox(const vector3f &c, const vector3f &h, const Color &col, bool recordCol = false)
	{
		const vector3f v[8] = {
			c + vector3f(-h.x, -h.y, -h.z), c + vector3f(h.x, -h.y, -h.z),
			c + vector3f(h.x, h.y, -h.z), c + vector3f(-h.x, h.y, -h.z),
			c + vector3f(-h.x, -h.y, h.z), c + vector3f(h.x, -h.y, h.z),
			c + vector3f(h.x, h.y, h.z), c + vector3f(-h.x, h.y, h.z)
		};
		const int faces[6][4] = {
			{ 0, 1, 2, 3 }, { 5, 4, 7, 6 }, { 4, 0, 3, 7 },
			{ 1, 5, 6, 2 }, { 3, 2, 6, 7 }, { 4, 5, 1, 0 }
		};
		for (int f = 0; f < 6; ++f) {
			AddQuad(v[faces[f][0]], v[faces[f][1]], v[faces[f][2]], v[faces[f][3]],
				col, col, col, col, recordCol);
		}
	}

	std::unique_ptr<Graphics::MeshObject> BuildMesh(Graphics::Renderer *r)
	{
		auto idxBuf = r->CreateIndexBuffer(static_cast<Uint32>(m_indices.size()), Graphics::BUFFER_USAGE_STATIC, Graphics::INDEX_BUFFER_16BIT);
		Uint16 *ptr = idxBuf->Map16(Graphics::BUFFER_MAP_WRITE);
		std::copy(m_indices.begin(), m_indices.end(), ptr);
		idxBuf->Unmap();
		return std::unique_ptr<Graphics::MeshObject>(r->CreateMeshObjectFromArray(&m_va, idxBuf));
	}

	std::unique_ptr<GeomTree> BuildGeomTree() const
	{
		if (m_colVerts.empty() || m_colIndices.empty())
			return nullptr;
		const std::vector<Uint32> triFlags(m_colIndices.size() / 3, 0u);
		return std::make_unique<GeomTree>(
			int(m_colVerts.size()), int(m_colIndices.size() / 3),
			m_colVerts, m_colIndices, triFlags);
	}

private:
	bool m_withNormal;
	Graphics::VertexArray m_va;
	std::vector<uint16_t> m_indices;
	std::vector<vector3f> m_colVerts;
	std::vector<uint32_t> m_colIndices;
};

std::unique_ptr<Graphics::MeshObject> BuildCrystalOrOreMesh(Graphics::Renderer *r, const Color &baseCol, const Color &tipCol, bool facetedCrystal, std::unique_ptr<GeomTree> *outTree = nullptr)
{
	MeshBuilder mb(true);
	const int sides = facetedCrystal ? 6 : 8;
	const float yBase = -0.45f;
	const float yShoulder = facetedCrystal ? 0.68f : 0.45f;
	const float yApex = 1.0f;
	const float rBase = facetedCrystal ? 0.34f : 0.48f;
	const float rShoulder = facetedCrystal ? 0.28f : 0.38f;
	const vector3f apex(0.04f, yApex, -0.03f);

	for (int i = 0; i < sides; ++i) {
		const float a0 = float(i) * float(2.0 * M_PI) / float(sides);
		const float a1 = float((i + 1) % sides) * float(2.0 * M_PI) / float(sides);
		const float j0 = facetedCrystal ? 1.0f : (0.82f + 0.28f * std::sin(a0 * 3.0f));
		const float j1 = facetedCrystal ? 1.0f : (0.82f + 0.28f * std::sin(a1 * 3.0f));
		const vector3f b0(rBase * j0 * std::cos(a0), yBase, rBase * j0 * std::sin(a0));
		const vector3f b1(rBase * j1 * std::cos(a1), yBase, rBase * j1 * std::sin(a1));
		const vector3f s0(rShoulder * j0 * std::cos(a0 + 0.08f), yShoulder, rShoulder * j0 * std::sin(a0 + 0.08f));
		const vector3f s1(rShoulder * j1 * std::cos(a1 + 0.08f), yShoulder, rShoulder * j1 * std::sin(a1 + 0.08f));
		mb.AddQuad(b0, b1, s1, s0, baseCol, baseCol, tipCol, tipCol, outTree != nullptr);
		mb.AddTri(s0, s1, apex, tipCol, tipCol, tipCol, outTree != nullptr);
	}
	if (outTree)
		*outTree = mb.BuildGeomTree();
	return mb.BuildMesh(r);
}

std::unique_ptr<Graphics::MeshObject> BuildVentMoundMesh(Graphics::Renderer *r, const Color &botCol, const Color &rimCol)
{
	MeshBuilder mb(true);
	const int sides = 10;
	for (int i = 0; i < sides; ++i) {
		const float a0 = float(i) * float(2.0 * M_PI) / float(sides);
		const float a1 = float((i + 1) % sides) * float(2.0 * M_PI) / float(sides);
		const float j0 = 0.88f + 0.22f * std::sin(a0 * 3.0f);
		const float j1 = 0.88f + 0.22f * std::sin(a1 * 3.0f);
		const vector3f b0(0.95f * j0 * std::cos(a0), -0.45f, 0.95f * j0 * std::sin(a0));
		const vector3f b1(0.95f * j1 * std::cos(a1), -0.45f, 0.95f * j1 * std::sin(a1));
		const vector3f r0(0.42f * j0 * std::cos(a0), 0.72f, 0.42f * j0 * std::sin(a0));
		const vector3f r1(0.42f * j1 * std::cos(a1), 0.72f, 0.42f * j1 * std::sin(a1));
		const vector3f in0(0.24f * std::cos(a0), 0.35f, 0.24f * std::sin(a0));
		const vector3f in1(0.24f * std::cos(a1), 0.35f, 0.24f * std::sin(a1));
		mb.AddQuad(b0, b1, r1, r0, botCol, botCol, rimCol, rimCol);
		mb.AddQuad(r0, r1, in1, in0, rimCol, rimCol, botCol, botCol);
	}
	return mb.BuildMesh(r);
}

std::unique_ptr<Graphics::MeshObject> BuildPlumeConeMesh(Graphics::Renderer *r, const Color &colBase, const Color &colTop)
{
	MeshBuilder mb(false);
	const int segs = 14;
	const int rings = 5;
	std::vector<vector3f> ringVerts(size_t(rings + 1) * size_t(segs));
	std::vector<Color> ringCols(size_t(rings + 1));

	for (int ring = 0; ring <= rings; ++ring) {
		const float t = float(ring) / float(rings);
		const float rad = 0.08f + std::pow(t, 0.75f) * 0.92f;
		const float y = t;
		ringCols[ring] = Color(
			uint8_t(colBase.r + (colTop.r - colBase.r) * t),
			uint8_t(colBase.g + (colTop.g - colBase.g) * t),
			uint8_t(colBase.b + (colTop.b - colBase.b) * t),
			uint8_t(std::clamp(float(colBase.a) * (1.0f - t * 0.85f), 10.0f, 220.0f)));
		for (int s = 0; s < segs; ++s) {
			const float ang = float(s) * float(2.0 * M_PI) / float(segs);
			ringVerts[size_t(ring) * size_t(segs) + size_t(s)] = vector3f(rad * std::cos(ang), y, rad * std::sin(ang));
		}
	}
	for (int ring = 0; ring < rings; ++ring) {
		for (int s = 0; s < segs; ++s) {
			const int next = (s + 1) % segs;
			const vector3f &v00 = ringVerts[size_t(ring) * size_t(segs) + size_t(s)];
			const vector3f &v10 = ringVerts[size_t(ring) * size_t(segs) + size_t(next)];
			const vector3f &v01 = ringVerts[size_t(ring + 1) * size_t(segs) + size_t(s)];
			const vector3f &v11 = ringVerts[size_t(ring + 1) * size_t(segs) + size_t(next)];
			mb.AddQuad(v00, v10, v11, v01, ringCols[ring], ringCols[ring], ringCols[ring + 1], ringCols[ring + 1]);
		}
	}
	return mb.BuildMesh(r);
}

std::unique_ptr<Graphics::MeshObject> BuildHogbackMesh(Graphics::Renderer *r, std::unique_ptr<GeomTree> &outTree)
{
	MeshBuilder mb(true);
	const int ySegs = 5;
	const float wX = 0.55f;
	const float yMin = -0.45f;
	const float hY = 1.0f;
	const float thickZ = 0.22f;
	for (int iy = 0; iy < ySegs; ++iy) {
		const float u0 = float(iy) / float(ySegs);
		const float u1 = float(iy + 1) / float(ySegs);
		const float y0 = yMin + u0 * (hY - yMin);
		const float y1 = yMin + u1 * (hY - yMin);
		const float t0 = std::clamp(y0 / hY, 0.0f, 1.0f);
		const float t1 = std::clamp(y1 / hY, 0.0f, 1.0f);
		const float x0 = wX * (1.0f - 0.30f * t0);
		const float x1 = wX * (1.0f - 0.30f * t1);
		const float zOff0 = 0.58f * y0;
		const float zOff1 = 0.58f * y1;
		const float zF0 = zOff0 + thickZ * (1.0f - 0.24f * t0);
		const float zB0 = zOff0 - thickZ * (1.0f - 0.24f * t0);
		const float zF1 = zOff1 + thickZ * (1.0f - 0.24f * t1);
		const float zB1 = zOff1 - thickZ * (1.0f - 0.24f * t1);
		const float w0 = 0.5f + 0.5f * std::sin(t0 * 16.0f);
		const float w1 = 0.5f + 0.5f * std::sin(t1 * 16.0f);
		const Color c0(uint8_t(155 + 60 * w0), uint8_t(110 + 48 * w0), uint8_t(86 + 38 * w0), 255);
		const Color c1(uint8_t(155 + 60 * w1), uint8_t(110 + 48 * w1), uint8_t(86 + 38 * w1), 255);
		mb.AddQuad({ -x0, y0, zF0 }, { x0, y0, zF0 }, { x1, y1, zF1 }, { -x1, y1, zF1 }, c0, c0, c1, c1, true);
		mb.AddQuad({ x0, y0, zB0 }, { -x0, y0, zB0 }, { -x1, y1, zB1 }, { x1, y1, zB1 }, c0, c0, c1, c1, true);
		mb.AddQuad({ x0, y0, zF0 }, { x0, y0, zB0 }, { x1, y1, zB1 }, { x1, y1, zF1 }, c0, c0, c1, c1, true);
		mb.AddQuad({ -x0, y0, zB0 }, { -x0, y0, zF0 }, { -x1, y1, zF1 }, { -x1, y1, zB1 }, c0, c0, c1, c1, true);
		if (iy == ySegs - 1)
			mb.AddQuad({ -x1, y1, zF1 }, { x1, y1, zF1 }, { x1, y1, zB1 }, { -x1, y1, zB1 }, c1, c1, c1, c1, true);
	}
	outTree = mb.BuildGeomTree();
	return mb.BuildMesh(r);
}

std::unique_ptr<Graphics::MeshObject> BuildSlotButtressMesh(Graphics::Renderer *r, std::unique_ptr<GeomTree> &outTree)
{
	MeshBuilder mb(true);
	const int ySegs = 6;
	const float wX = 0.52f;
	const float yMin = -0.45f;
	const float hY = 1.0f;
	for (int iy = 0; iy < ySegs; ++iy) {
		const float u0 = float(iy) / float(ySegs);
		const float u1 = float(iy + 1) / float(ySegs);
		const float y0 = yMin + u0 * (hY - yMin);
		const float y1 = yMin + u1 * (hY - yMin);
		const float t0 = std::clamp(y0 / hY, 0.0f, 1.0f);
		const float t1 = std::clamp(y1 / hY, 0.0f, 1.0f);
		const float over0 = 0.36f * std::sin(t0 * float(M_PI) * 0.85f);
		const float over1 = 0.36f * std::sin(t1 * float(M_PI) * 0.85f);
		const float th0 = 0.24f + 0.14f * std::sin(t0 * float(M_PI));
		const float th1 = 0.24f + 0.14f * std::sin(t1 * float(M_PI));
		const float x0 = wX * (1.0f - 0.18f * t0);
		const float x1 = wX * (1.0f - 0.18f * t1);
		const float w0 = 0.5f + 0.5f * std::sin(t0 * 20.0f);
		const float w1 = 0.5f + 0.5f * std::sin(t1 * 20.0f);
		const Color c0(uint8_t(175 + 50 * w0), uint8_t(118 + 42 * w0), uint8_t(78 + 32 * w0), 255);
		const Color c1(uint8_t(175 + 50 * w1), uint8_t(118 + 42 * w1), uint8_t(78 + 32 * w1), 255);
		mb.AddQuad({ -x0, y0, over0 + th0 }, { x0, y0, over0 + th0 }, { x1, y1, over1 + th1 }, { -x1, y1, over1 + th1 }, c0, c0, c1, c1, true);
		mb.AddQuad({ x0, y0, over0 - th0 }, { -x0, y0, over0 - th0 }, { -x1, y1, over1 - th1 }, { x1, y1, over1 - th1 }, c0, c0, c1, c1, true);
		mb.AddQuad({ x0, y0, over0 + th0 }, { x0, y0, over0 - th0 }, { x1, y1, over1 - th1 }, { x1, y1, over1 + th1 }, c0, c0, c1, c1, true);
		mb.AddQuad({ -x0, y0, over0 - th0 }, { -x0, y0, over0 + th0 }, { -x1, y1, over1 + th1 }, { -x1, y1, over1 - th1 }, c0, c0, c1, c1, true);
		if (iy == ySegs - 1)
			mb.AddQuad({ -x1, y1, over1 + th1 }, { x1, y1, over1 + th1 }, { x1, y1, over1 - th1 }, { -x1, y1, over1 - th1 }, c1, c1, c1, c1, true);
	}
	outTree = mb.BuildGeomTree();
	return mb.BuildMesh(r);
}

std::unique_ptr<Graphics::MeshObject> BuildBasaltClusterMesh(Graphics::Renderer *r, std::unique_ptr<GeomTree> &outTree)
{
	MeshBuilder mb(true);
	struct ColSpec { float ox, oz, rad, h; };
	static constexpr ColSpec kCols[6] = {
		{  0.00f,  0.00f, 0.24f, 1.00f },
		{  0.34f,  0.12f, 0.20f, 0.80f },
		{ -0.32f,  0.15f, 0.19f, 0.86f },
		{  0.18f, -0.31f, 0.18f, 0.65f },
		{ -0.22f, -0.28f, 0.20f, 0.58f },
		{  0.02f,  0.36f, 0.18f, 0.50f }
	};
	for (int c = 0; c < 6; ++c) {
		const ColSpec &cs = kCols[c];
		const Color cBot(68, 70, 74, 255);
		const Color cTop(104, 108, 114, 255);
		const vector3f topCenter(cs.ox, cs.h, cs.oz);
		for (int s = 0; s < 6; ++s) {
			const float a0 = float(s) * (2.0f * float(M_PI) / 6.0f);
			const float a1 = float(s + 1) * (2.0f * float(M_PI) / 6.0f);
			const vector3f b0(cs.ox + cs.rad * std::cos(a0), -0.45f, cs.oz + cs.rad * std::sin(a0));
			const vector3f b1(cs.ox + cs.rad * std::cos(a1), -0.45f, cs.oz + cs.rad * std::sin(a1));
			const vector3f t0(b0.x, cs.h, b0.z);
			const vector3f t1(b1.x, cs.h, b1.z);
			mb.AddQuad(b0, b1, t1, t0, cBot, cBot, cTop, cTop, true);
			mb.AddTri(topCenter, t1, t0, cTop, cTop, cTop, true);
		}
	}
	outTree = mb.BuildGeomTree();
	return mb.BuildMesh(r);
}

std::unique_ptr<Graphics::MeshObject> BuildMonolithMesh(Graphics::Renderer *r, std::unique_ptr<GeomTree> &outTree)
{
	MeshBuilder mb(true);
	const int sides = 6;
	const float rBase = 0.42f;
	const float rMid = 0.36f;
	const float yMid = 0.48f;
	const vector3f apex(0.06f, 1.0f, -0.05f);
	const Color cBase(110, 124, 138, 255);
	const Color cMid(155, 178, 200, 255);
	const Color cTop(210, 232, 248, 255);
	for (int s = 0; s < sides; ++s) {
		const float a0 = float(s) * (2.0f * float(M_PI) / float(sides));
		const float a1 = float(s + 1) * (2.0f * float(M_PI) / float(sides));
		const float j0 = 1.0f + 0.16f * std::sin(float(s) * 2.7f);
		const float j1 = 1.0f + 0.16f * std::sin(float(s + 1) * 2.7f);
		const vector3f b0(rBase * j0 * std::cos(a0), -0.45f, rBase * j0 * std::sin(a0));
		const vector3f b1(rBase * j1 * std::cos(a1), -0.45f, rBase * j1 * std::sin(a1));
		const vector3f m0(rMid * j0 * std::cos(a0 + 0.10f), yMid, rMid * j0 * std::sin(a0 + 0.10f));
		const vector3f m1(rMid * j1 * std::cos(a1 + 0.10f), yMid, rMid * j1 * std::sin(a1 + 0.10f));
		mb.AddQuad(b0, b1, m1, m0, cBase, cBase, cMid, cMid, true);
		mb.AddTri(m0, m1, apex, cMid, cMid, cTop, true);
	}
	outTree = mb.BuildGeomTree();
	return mb.BuildMesh(r);
}

std::unique_ptr<Graphics::MeshObject> BuildWreckHullMesh(Graphics::Renderer *r, std::unique_ptr<GeomTree> &outTree)
{
	MeshBuilder mb(true);
	// Main fuselage (buried -1.5m skirt so it seats into slopes cleanly)
	mb.AddBox(vector3f(0.f, 1.4f, 0.f), vector3f(4.6f, 2.8f, 12.5f), Color(122, 128, 134, 255), true);
	// Angled forward cockpit canopy & nose cone
	mb.AddBox(vector3f(0.f, 2.8f, 9.2f), vector3f(2.6f, 1.4f, 3.8f), Color(42, 54, 68, 255), true);
	// Port & starboard broken delta wings
	mb.AddBox(vector3f(-8.2f, 1.2f, -2.0f), vector3f(5.4f, 0.9f, 6.2f), Color(96, 102, 108, 255), true);
	mb.AddBox(vector3f(7.4f, 1.7f, -3.5f), vector3f(4.0f, 0.9f, 5.2f), Color(142, 108, 78, 255), true);
	// Twin rear thruster nacelles
	mb.AddBox(vector3f(-2.6f, 2.0f, -13.0f), vector3f(1.8f, 1.8f, 3.2f), Color(58, 62, 68, 255), true);
	mb.AddBox(vector3f(2.6f, 2.0f, -13.0f), vector3f(1.8f, 1.8f, 3.2f), Color(58, 62, 68, 255), true);
	outTree = mb.BuildGeomTree();
	return mb.BuildMesh(r);
}

std::unique_ptr<Graphics::MeshObject> BuildTrenchSegMesh(Graphics::Renderer *r)
{
	MeshBuilder mb(true);
	// Scorched impact furrow + raised dirt berms on left/right (deep -1.8m skirt)
	const Color scorch(34, 30, 28, 255);
	const Color berm(72, 62, 54, 255);
	mb.AddBox(vector3f(0.f, -0.25f, 0.f), vector3f(5.2f, 0.45f, 8.5f), scorch);
	mb.AddBox(vector3f(-5.8f, 0.25f, 0.f), vector3f(1.6f, 1.1f, 8.5f), berm);
	mb.AddBox(vector3f(5.8f, 0.25f, 0.f), vector3f(1.6f, 1.1f, 8.5f), berm);
	return mb.BuildMesh(r);
}

std::unique_ptr<Graphics::MeshObject> BuildLifePodMesh(Graphics::Renderer *r)
{
	MeshBuilder mb(true);
	mb.AddBox(vector3f(0.f, 0.35f, 0.f), vector3f(1.25f, 0.95f, 0.72f), Color(228, 224, 214, 255));
	mb.AddBox(vector3f(0.f, 1.15f, 0.f), vector3f(0.55f, 0.22f, 0.74f), Color(240, 128, 36, 255));
	return mb.BuildMesh(r);
}

std::unique_ptr<Graphics::MeshObject> BuildBeaconMesh(Graphics::Renderer *r, const Color &col)
{
	MeshBuilder mb(false);
	const float s = 1.0f;
	mb.AddTri({ 0.f, s, 0.f }, { -s, 0.f, -s }, { s, 0.f, -s }, col, col, col);
	mb.AddTri({ 0.f, s, 0.f }, { s, 0.f, -s }, { s, 0.f, s }, col, col, col);
	mb.AddTri({ 0.f, s, 0.f }, { s, 0.f, s }, { -s, 0.f, s }, col, col, col);
	mb.AddTri({ 0.f, s, 0.f }, { -s, 0.f, s }, { -s, 0.f, -s }, col, col, col);
	mb.AddTri({ 0.f, -s, 0.f }, { s, 0.f, -s }, { -s, 0.f, -s }, col, col, col);
	mb.AddTri({ 0.f, -s, 0.f }, { s, 0.f, s }, { s, 0.f, -s }, col, col, col);
	mb.AddTri({ 0.f, -s, 0.f }, { -s, 0.f, s }, { s, 0.f, s }, col, col, col);
	mb.AddTri({ 0.f, -s, 0.f }, { -s, 0.f, -s }, { -s, 0.f, s }, col, col, col);
	return mb.BuildMesh(r);
}

} // namespace

SurfacePOIRenderer::SurfacePOIRenderer(Planet *planet) :
	m_planet(planet)
{
}

SurfacePOIRenderer::~SurfacePOIRenderer()
{
	ClearPOICollision();
}

void SurfacePOIRenderer::EnsureInitialized()
{
	if (m_poisInitialized || !m_planet || !m_planet->GetSystemBody())
		return;
	m_poisInitialized = true;

	const SystemBody *sb = m_planet->GetSystemBody();
	const double planetRad = std::max(100.0, sb->GetRadius());
	const Terrain *terrain = m_planet->GetBaseSphere() ? m_planet->GetBaseSphere()->GetTerrain() : nullptr;
	std::vector<SurfacePOI> pois = SurfaceFeatureGenerator::GetOrGeneratePOIs(sb, terrain);

	auto makeSnapElem = [&](const vector3d &centerDir, const vector3d &east, const vector3d &north,
		double offE, double offN, double sinkM, const vector3d &scale,
		MeshSlot mesh, ColliderSlot col, double yawRad, bool alignNormal, bool emissive = false, bool plume = false, bool strobe = false, double animPhase = 0.0) {
		POIElement e;
		const vector3d dir = (centerDir + (east * offE + north * offN) / planetRad).Normalized();
		const double h = m_planet->GetTerrainHeight(dir);
		const vector3d upDir = alignNormal ? SampleTerrainNormal(m_planet, dir, planetRad, 4.0) : dir;
		e.posRotM = dir * (h - sinkM);
		e.orient = BuildOrientedBasis(upDir, east, yawRad);
		e.scale = scale;
		e.mesh = mesh;
		e.collider = col;
		e.isEmissive = emissive;
		e.isPlume = plume;
		e.isStrobe = strobe;
		e.animPhase = animPhase;
		return e;
	};

	m_entries.clear();
	m_entries.reserve(pois.size());
	for (const auto &poi : pois) {
		POIRenderEntry entry;
		entry.poi = poi;
		entry.posRotM = poi.unitDir * m_planet->GetTerrainHeight(poi.unitDir);
		Random rng(poi.id ^ 0x9E3779B9u);
		const double baseYaw = rng.Double(0.0, 2.0 * M_PI);
		entry.tangentOrient = BuildTangentOrientation(poi.unitDir, baseYaw);

		vector3d east, north;
		PlanetaryGeology::GetTangentBasis(poi.unitDir, east, north);
		const vector3d strikeE = (east * std::cos(baseYaw) + north * std::sin(baseYaw)).Normalized();
		const vector3d strikeN = poi.unitDir.Cross(strikeE).Normalized();

		switch (poi.kind) {
		case SurfacePOIKind::GEYSER_PLUME: {
			entry.maxRenderDistM = 48000.0;
			const int count = 6;
			for (int i = 0; i < count; ++i) {
				const double ang = (double(i) / double(count)) * 2.0 * M_PI + rng.Double(-0.35, 0.35);
				const double r = (i == 0) ? 0.0 : rng.Double(14.0, 48.0);
				const double offE = r * std::cos(ang);
				const double offN = r * std::sin(ang);
				const double wM = rng.Double(5.5, 11.5);
				const double hM = rng.Double(4.5, 9.5);
				entry.elements.push_back(makeSnapElem(poi.unitDir, east, north, offE, offN, 0.8,
					vector3d(wM, hM, wM), MeshSlot::VENT_MOUND_CRYO, ColliderSlot::NONE, rng.Double(0.0, 6.28), true));
				if (i < 3) {
					const double pH = std::max(120.0, poi.plumeHeightM * ((i == 0) ? 1.0 : rng.Double(0.55, 0.82)));
					const double pW = rng.Double(16.0, 26.0);
					entry.elements.push_back(makeSnapElem(poi.unitDir, east, north, offE, offN, -hM * 0.4,
						vector3d(pW, pH, pW), MeshSlot::PLUME_CRYO, ColliderSlot::NONE, 0.0, false, false, true, false, rng.Double(0.0, 6.28)));
				}
			}
			break;
		}
		case SurfacePOIKind::FUMAROLE_VENT: {
			entry.maxRenderDistM = 42000.0;
			const int count = 6;
			for (int i = 0; i < count; ++i) {
				const double ang = (double(i) / double(count)) * 2.0 * M_PI + rng.Double(-0.35, 0.35);
				const double r = (i == 0) ? 0.0 : rng.Double(12.0, 42.0);
				const double offE = r * std::cos(ang);
				const double offN = r * std::sin(ang);
				const double wM = rng.Double(5.0, 10.0);
				const double hM = rng.Double(6.0, 14.0);
				entry.elements.push_back(makeSnapElem(poi.unitDir, east, north, offE, offN, 1.0,
					vector3d(wM, hM, wM), MeshSlot::VENT_CHIMNEY_SULFUR, ColliderSlot::NONE, rng.Double(0.0, 6.28), true));
				entry.elements.push_back(makeSnapElem(poi.unitDir, east, north, offE, offN, -hM * 0.2,
					vector3d(wM * 0.4, wM * 0.4, wM * 0.4), MeshSlot::VENT_THROAT_GLOW, ColliderSlot::NONE, 0.0, false, true));
				if (i < 3) {
					const double pH = std::max(90.0, poi.plumeHeightM * ((i == 0) ? 1.0 : rng.Double(0.55, 0.85)));
					entry.elements.push_back(makeSnapElem(poi.unitDir, east, north, offE, offN, -hM * 0.5,
						vector3d(18.0, pH, 18.0), MeshSlot::PLUME_VOLCANIC, ColliderSlot::NONE, 0.0, false, false, true, false, rng.Double(0.0, 6.28)));
				}
			}
			break;
		}
		case SurfacePOIKind::VOLCANIC_CALDERA: {
			entry.maxRenderDistM = 55000.0;
			const int rimCount = 10;
			for (int i = 0; i < rimCount; ++i) {
				const double ang = (double(i) / double(rimCount)) * 2.0 * M_PI + rng.Double(-0.2, 0.2);
				const double r = rng.Double(68.0, 110.0);
				const double wM = rng.Double(22.0, 38.0);
				const double hM = rng.Double(20.0, 42.0);
				entry.elements.push_back(makeSnapElem(poi.unitDir, east, north, r * std::cos(ang), r * std::sin(ang), 2.5,
					vector3d(wM, hM, wM), MeshSlot::CALDERA_CRAG, ColliderSlot::BASALT_CLUSTER, rng.Double(0.0, 6.28), true));
			}
			for (int i = 0; i < 4; ++i) {
				const double ang = rng.Double(0.0, 6.28);
				const double r = (i == 0) ? 0.0 : rng.Double(15.0, 45.0);
				const double offE = r * std::cos(ang);
				const double offN = r * std::sin(ang);
				entry.elements.push_back(makeSnapElem(poi.unitDir, east, north, offE, offN, 0.5,
					vector3d(18.0, 2.5, 18.0), MeshSlot::MAGMA_CRUST, ColliderSlot::NONE, rng.Double(0.0, 6.28), true, true));
				if (i < 3) {
					const double pH = std::max(140.0, poi.plumeHeightM * rng.Double(0.75, 1.15));
					entry.elements.push_back(makeSnapElem(poi.unitDir, east, north, offE, offN, 0.0,
						vector3d(38.0, pH, 38.0), MeshSlot::PLUME_VOLCANIC, ColliderSlot::NONE, 0.0, false, false, true, false, rng.Double(0.0, 6.28)));
				}
			}
			break;
		}
		case SurfacePOIKind::DIAMOND_CRATER:
		case SurfacePOIKind::PRECIOUS_METAL_CRATER: {
			entry.maxRenderDistM = 28000.0;
			const bool isDiamond = (poi.kind == SurfacePOIKind::DIAMOND_CRATER);
			const MeshSlot mainMesh = isDiamond ? MeshSlot::DIAMOND_CRYSTAL : MeshSlot::METAL_LODE;
			const int count = 18;
			for (int i = 0; i < count; ++i) {
				const double ang = rng.Double(0.0, 2.0 * M_PI);
				const double r = (i < 3) ? rng.Double(0.0, 14.0) : rng.Double(16.0, 78.0);
				const double scW = (i < 3) ? rng.Double(8.0, 14.0) : rng.Double(3.5, 8.5);
				const double scH = (i < 3) ? rng.Double(12.0, 22.0) : rng.Double(5.0, 13.0);
				entry.elements.push_back(makeSnapElem(poi.unitDir, east, north, r * std::cos(ang), r * std::sin(ang), 1.0,
					vector3d(scW, scH, scW), mainMesh, (i < 6) ? ColliderSlot::CRYSTAL_SPIRE : ColliderSlot::NONE,
					rng.Double(0.0, 6.28), true));
			}
			break;
		}
		case SurfacePOIKind::HOGBACK_FORMATION: {
			entry.maxRenderDistM = 38000.0;
			const int finCount = 8;
			for (int i = 0; i < finCount; ++i) {
				const double along = (double(i) - 3.5) * 26.0 + rng.Double(-6.0, 6.0);
				const double across = rng.Double(-28.0, 28.0);
				const double sc = rng.Double(28.0, 68.0);
				entry.elements.push_back(makeSnapElem(poi.unitDir, strikeE, strikeN, along, across, sc * 0.14,
					vector3d(sc * 1.1, sc, sc * 0.9), MeshSlot::HOGBACK_FIN, ColliderSlot::HOGBACK_FIN,
					rng.Double(-0.22, 0.22), false));
			}
			break;
		}
		case SurfacePOIKind::SLOT_CANYON: {
			entry.maxRenderDistM = 38000.0;
			const int pairs = 5;
			for (int i = 0; i < pairs; ++i) {
				const double along = (double(i) - 2.0) * 44.0;
				const double meander = std::sin(double(i) * 0.95) * 14.0;
				const double halfGap = rng.Double(16.0, 24.0);
				const double scL = rng.Double(32.0, 58.0);
				const double scR = rng.Double(32.0, 58.0);
				entry.elements.push_back(makeSnapElem(poi.unitDir, strikeE, strikeN, along, meander - halfGap, scL * 0.14,
					vector3d(scL, scL, scL), MeshSlot::SLOT_BUTTRESS, ColliderSlot::SLOT_BUTTRESS, 0.15, false));
				entry.elements.push_back(makeSnapElem(poi.unitDir, strikeE, strikeN, along, meander + halfGap, scR * 0.14,
					vector3d(scR, scR, scR), MeshSlot::SLOT_BUTTRESS, ColliderSlot::SLOT_BUTTRESS, M_PI - 0.15, false));
			}
			break;
		}
		case SurfacePOIKind::BASALT_PILLARS: {
			entry.maxRenderDistM = 38000.0;
			const int clusters = 12;
			for (int i = 0; i < clusters; ++i) {
				const double ang = (double(i) / double(clusters)) * 2.0 * M_PI + rng.Double(-0.25, 0.25);
				const double r = (i < 2) ? rng.Double(0.0, 18.0) : rng.Double(24.0, 68.0);
				const double sc = rng.Double(22.0, 52.0);
				entry.elements.push_back(makeSnapElem(poi.unitDir, east, north, r * std::cos(ang), r * std::sin(ang), sc * 0.14,
					vector3d(sc * 0.95, sc, sc * 0.95), MeshSlot::BASALT_CLUSTER, ColliderSlot::BASALT_CLUSTER,
					rng.Double(0.0, 6.28), false));
			}
			break;
		}
		case SurfacePOIKind::CRATER_MONOLITH: {
			entry.maxRenderDistM = 42000.0;
			const double mainH = rng.Double(62.0, 98.0);
			entry.elements.push_back(makeSnapElem(poi.unitDir, east, north, 0.0, 0.0, mainH * 0.12,
				vector3d(mainH * 0.55, mainH, mainH * 0.55), MeshSlot::MONOLITH_SPIRE, ColliderSlot::MONOLITH_SPIRE,
				rng.Double(0.0, 6.28), false));
			for (int i = 0; i < 6; ++i) {
				const double ang = (double(i) / 6.0) * 2.0 * M_PI + rng.Double(-0.25, 0.25);
				const double r = rng.Double(24.0, 52.0);
				const double hS = rng.Double(20.0, 42.0);
				entry.elements.push_back(makeSnapElem(poi.unitDir, east, north, r * std::cos(ang), r * std::sin(ang), hS * 0.14,
					vector3d(hS * 0.6, hS, hS * 0.6), MeshSlot::MONOLITH_SPIRE, ColliderSlot::MONOLITH_SPIRE,
					rng.Double(0.0, 6.28), true));
			}
			break;
		}
		case SurfacePOIKind::CRASHED_WRECK: {
			entry.maxRenderDistM = 36000.0;
			// Multi-segment terrain-conforming scorched impact trench trailing aft (-strikeN)
			for (int s = 0; s < 5; ++s) {
				const double along = -10.0 - double(s) * 14.5;
				entry.elements.push_back(makeSnapElem(poi.unitDir, strikeE, strikeN, 0.0, along, 0.1,
					vector3d(1.0, 1.0, 1.0), MeshSlot::TRENCH_SEG, ColliderSlot::NONE, baseYaw, true));
			}
			// Main crashed Pioneer-class hull
			entry.elements.push_back(makeSnapElem(poi.unitDir, strikeE, strikeN, 0.0, 0.0, 0.6,
				vector3d(1.0, 1.0, 1.0), MeshSlot::WRECK_HULL, ColliderSlot::WRECK_HULL, baseYaw, true));
			// Scattered aft hull debris
			for (int d = 0; d < 4; ++d) {
				const double offE = rng.Double(-12.0, 12.0);
				const double offN = rng.Double(-48.0, -8.0);
				const double sc = rng.Double(1.8, 3.6);
				entry.elements.push_back(makeSnapElem(poi.unitDir, strikeE, strikeN, offE, offN, 0.4,
					vector3d(sc, sc * 0.65, sc * 1.3), MeshSlot::WRECK_DEBRIS, ColliderSlot::NONE, rng.Double(0.0, 6.28), true));
			}
			// 3 emergency life pods beside the hull
			const double podOffsets[3][2] = { { 9.5, 6.0 }, { -8.5, 9.5 }, { 11.0, -5.0 } };
			for (int p = 0; p < 3; ++p) {
				entry.elements.push_back(makeSnapElem(poi.unitDir, strikeE, strikeN, podOffsets[p][0], podOffsets[p][1], 0.25,
					vector3d(1.0, 1.0, 1.0), MeshSlot::LIFE_POD, ColliderSlot::NONE, rng.Double(0.0, 6.28), true));
			}
			// Pulsing distress strobe + vertical flare column
			entry.elements.push_back(makeSnapElem(poi.unitDir, strikeE, strikeN, 0.0, 3.0, -5.5,
				vector3d(1.6, 1.6, 1.6), MeshSlot::BEACON_STROBE, ColliderSlot::NONE, 0.0, false, true, false, true, rng.Double(0.0, 6.28)));
			entry.elements.push_back(makeSnapElem(poi.unitDir, strikeE, strikeN, 0.0, 3.0, -3.0,
				vector3d(2.2, 65.0, 2.2), MeshSlot::FLARE_BEAM, ColliderSlot::NONE, 0.0, false, false, true, true, rng.Double(0.0, 6.28)));
			break;
		}
		default:
			break;
		}

		m_entries.push_back(std::move(entry));
	}
}

void SurfacePOIRenderer::EnsureGraphicsResources(Graphics::Renderer *r)
{
	if (m_gpuInitialized || !r)
		return;
	m_gpuInitialized = true;

	m_meshes[size_t(MeshSlot::DIAMOND_CRYSTAL)] = BuildCrystalOrOreMesh(r, Color(95, 185, 225, 255), Color(195, 245, 255, 255), true, &m_crystalGeomTree);
	m_meshes[size_t(MeshSlot::METAL_LODE)] = BuildCrystalOrOreMesh(r, Color(115, 105, 92, 255), Color(235, 195, 105, 255), false);
	m_meshes[size_t(MeshSlot::VENT_MOUND_CRYO)] = BuildVentMoundMesh(r, Color(165, 182, 196, 255), Color(225, 242, 252, 255));
	m_meshes[size_t(MeshSlot::VENT_CHIMNEY_SULFUR)] = BuildVentMoundMesh(r, Color(85, 72, 58, 255), Color(218, 196, 64, 255));
	m_meshes[size_t(MeshSlot::VENT_THROAT_GLOW)] = BuildBeaconMesh(r, Color(255, 130, 35, 255));
	m_meshes[size_t(MeshSlot::PLUME_CRYO)] = BuildPlumeConeMesh(r, Color(215, 238, 255, 175), Color(235, 248, 255, 18));
	m_meshes[size_t(MeshSlot::PLUME_VOLCANIC)] = BuildPlumeConeMesh(r, Color(230, 145, 78, 180), Color(95, 88, 82, 20));
	m_meshes[size_t(MeshSlot::HOGBACK_FIN)] = BuildHogbackMesh(r, m_hogbackGeomTree);
	m_meshes[size_t(MeshSlot::SLOT_BUTTRESS)] = BuildSlotButtressMesh(r, m_slotGeomTree);
	m_meshes[size_t(MeshSlot::BASALT_CLUSTER)] = BuildBasaltClusterMesh(r, m_basaltGeomTree);
	m_meshes[size_t(MeshSlot::MONOLITH_SPIRE)] = BuildMonolithMesh(r, m_monolithGeomTree);
	m_meshes[size_t(MeshSlot::CALDERA_CRAG)] = BuildCrystalOrOreMesh(r, Color(52, 48, 46, 255), Color(92, 74, 64, 255), false);
	m_meshes[size_t(MeshSlot::MAGMA_CRUST)] = BuildBeaconMesh(r, Color(255, 95, 22, 255));
	m_meshes[size_t(MeshSlot::WRECK_HULL)] = BuildWreckHullMesh(r, m_wreckGeomTree);
	m_meshes[size_t(MeshSlot::WRECK_DEBRIS)] = BuildCrystalOrOreMesh(r, Color(85, 90, 96, 255), Color(128, 112, 92, 255), false);
	m_meshes[size_t(MeshSlot::TRENCH_SEG)] = BuildTrenchSegMesh(r);
	m_meshes[size_t(MeshSlot::LIFE_POD)] = BuildLifePodMesh(r);
	m_meshes[size_t(MeshSlot::BEACON_STROBE)] = BuildBeaconMesh(r, Color(255, 115, 35, 245));
	m_meshes[size_t(MeshSlot::FLARE_BEAM)] = BuildPlumeConeMesh(r, Color(255, 120, 40, 155), Color(255, 175, 80, 10));

	Graphics::MaterialDescriptor solidDesc;
	solidDesc.lighting = true;
	solidDesc.vertexColors = true;
	Graphics::RenderStateDesc solidRsd;
	m_solidMat.reset(r->CreateMaterial("vtxColor", solidDesc, solidRsd, m_meshes[0]->GetFormat()));
	m_solidMat->specular = Color(165, 175, 185, 255);
	m_solidMat->shininess = 24.0f;

	Graphics::MaterialDescriptor plumeDesc;
	plumeDesc.lighting = false;
	plumeDesc.vertexColors = true;
	Graphics::RenderStateDesc plumeRsd;
	plumeRsd.blendMode = Graphics::BLEND_ALPHA;
	plumeRsd.depthWrite = false;
	plumeRsd.cullMode = Graphics::CULL_NONE;
	m_plumeMat.reset(r->CreateMaterial("vtxColor", plumeDesc, plumeRsd, m_meshes[size_t(MeshSlot::PLUME_CRYO)]->GetFormat()));

	Graphics::MaterialDescriptor emDesc;
	emDesc.lighting = false;
	emDesc.vertexColors = true;
	Graphics::RenderStateDesc emRsd;
	m_emissiveMat.reset(r->CreateMaterial("vtxColor", emDesc, emRsd, m_meshes[size_t(MeshSlot::BEACON_STROBE)]->GetFormat()));
}

void SurfacePOIRenderer::ClearPOICollision()
{
	if (!m_activeGeoms.empty()) {
		Frame *rf = Frame::GetFrame(m_geomFrame);
		for (auto &kv : m_activeGeoms) {
			if (rf && kv.second)
				rf->RemoveStaticGeom(kv.second);
			delete kv.second;
		}
		m_activeGeoms.clear();
	}
	m_geomFrame = FrameId{};
}

void SurfacePOIRenderer::UpdatePOICollision(const vector3d &playerPosRotM)
{
	if (!m_planet)
		return;
	Frame *pf = Frame::GetFrame(m_planet->GetFrame());
	if (!pf)
		return;
	FrameId rotFrameId = pf->GetRotFrame();
	Frame *rf = Frame::GetFrame(rotFrameId);
	if (!rf)
		return;

	if (m_geomFrame != rotFrameId) {
		ClearPOICollision();
		m_geomFrame = rotFrameId;
	}

	auto getTree = [&](ColliderSlot slot) -> GeomTree * {
		switch (slot) {
		case ColliderSlot::WRECK_HULL: return m_wreckGeomTree.get();
		case ColliderSlot::HOGBACK_FIN: return m_hogbackGeomTree.get();
		case ColliderSlot::SLOT_BUTTRESS: return m_slotGeomTree.get();
		case ColliderSlot::BASALT_CLUSTER: return m_basaltGeomTree.get();
		case ColliderSlot::MONOLITH_SPIRE: return m_monolithGeomTree.get();
		case ColliderSlot::CRYSTAL_SPIRE: return m_crystalGeomTree.get();
		default: return nullptr;
		}
	};

	for (const auto &entry : m_entries) {
		const double dist = (playerPosRotM - entry.posRotM).Length();
		const bool wantActive = (dist < 3500.0);
		for (size_t ei = 0; ei < entry.elements.size(); ++ei) {
			const POIElement &elem = entry.elements[ei];
			if (elem.collider == ColliderSlot::NONE)
				continue;
			// Only register unscaled or nearly uniform elements that share the tree's scale, or skip non-unit scale for now unless unit
			const uint64_t key = (uint64_t(entry.poi.id) << 16) | uint64_t(ei);
			auto it = m_activeGeoms.find(key);
			if (wantActive) {
				if (it == m_activeGeoms.end()) {
					GeomTree *tree = getTree(elem.collider);
					if (tree && std::abs(elem.scale.x - 1.0) < 0.05 && std::abs(elem.scale.y - 1.0) < 0.05) {
						Geom *g = new Geom(tree, matrix4x4d(elem.orient), elem.posRotM, m_planet);
						rf->AddStaticGeom(g);
						m_activeGeoms[key] = g;
					}
				}
			} else if (it != m_activeGeoms.end()) {
				rf->RemoveStaticGeom(it->second);
				delete it->second;
				m_activeGeoms.erase(it);
			}
		}
	}
}

void SurfacePOIRenderer::TimeStepUpdate(float timeStep)
{
	m_animTime += double(timeStep);

	EnsureInitialized();
	if (!Pi::game || !m_planet || !m_planet->GetSystemBody())
		return;
	Player *player = Pi::game->GetPlayer();
	if (!player)
		return;

	Frame *pf = Frame::GetFrame(m_planet->GetFrame());
	if (!pf)
		return;
	FrameId rotFrameId = pf->GetRotFrame();
	if (!rotFrameId.valid())
		return;

	const FrameId playerFrameId = player->GetFrame();
	if (playerFrameId != m_planet->GetFrame() && playerFrameId != rotFrameId)
		return;

	const vector3d playerPosRotM = player->GetPositionRelTo(rotFrameId);
	const SystemBody *sb = m_planet->GetSystemBody();
	const SystemPath bodyPath = sb->GetPath();
	const bool bodyScanned = sb->GetStarSystem() && sb->GetStarSystem()->HasBodySurfaceGlobe(sb);
	UpdatePOICollision(playerPosRotM);

	for (const auto &entry : m_entries) {
		const SurfacePOI &poi = entry.poi;
		const vector3d deltaVec = playerPosRotM - entry.posRotM;
		const double distM = deltaVec.Length();

		if (distM > 20000.0)
			continue;

		SurfacePOIDelta delta = SurfaceFeatureGenerator::GetDelta(bodyPath, poi.id);
		if (distM < 8000.0 && !delta.discovered) {
			SurfaceFeatureGenerator::MarkDiscovered(bodyPath, poi.id);
			if (!bodyScanned) {
				LuaEvent::Queue("onSurfacePOIDiscovered", player, poi.unidentifiedName,
					poi.orbitalClass, poi.cartographyBonusCr, bodyPath);
			}
		}
		const double scanRangeM = (poi.searchRadiusM > 0.0) ? 3500.0 : 4500.0;
		if (distM < scanRangeM && !delta.scanned) {
			SurfaceFeatureGenerator::MarkScanned(bodyPath, poi.id);
			LuaEvent::Queue("onSurfacePOIScanned", player, int(poi.id), poi.name,
				SurfaceFeatureGenerator::KindToString(poi.kind), poi.cartographyBonusCr, bodyPath,
				entry.posRotM.x, entry.posRotM.y, entry.posRotM.z,
				poi.latDeg, poi.lonDeg, poi.elevationM);
		}

		// Thermal updraft inside geyser/fumarole/caldera plumes
		if (poi.plumeHeightM > 0.0 && distM < poi.plumeHeightM * 1.4) {
			const double radialAlt = deltaVec.Dot(poi.unitDir);
			const double lateralDist = (deltaVec - poi.unitDir * radialAlt).Length();
			if (radialAlt > 0.0 && radialAlt < poi.plumeHeightM * 1.15 && lateralDist < 75.0) {
				const double strength = std::clamp(1.0 - (radialAlt / (poi.plumeHeightM * 1.15)), 0.1, 1.0);
				const double updraftAccel = (poi.kind == SurfacePOIKind::GEYSER_PLUME ? 28.0 : 18.0) * strength;
				vector3d forceRot = poi.unitDir * (player->GetMass() * updraftAccel);
				if (playerFrameId == rotFrameId) {
					player->AddForce(forceRot);
				} else if (Frame *rf = Frame::GetFrame(rotFrameId)) {
					vector3d forceParent = rf->GetOrient() * forceRot;
					player->AddForce(forceParent);
				}
			}
		}
	}
}

void SurfacePOIRenderer::Render(Graphics::Renderer *r, const matrix4x4d &viewTran, const vector3d &camPos)
{
	const SystemBody *sb = m_planet ? m_planet->GetSystemBody() : nullptr;
	if (!sb || !r)
		return;
	const double planetRad = std::max(1.0, sb->GetRadius());
	const double renderRad = vector3d(viewTran[0], viewTran[1], viewTran[2]).Length();
	if (renderRad < 1e-3 || renderRad < planetRad * 0.5)
		return;

	EnsureInitialized();
	if (m_entries.empty())
		return;
	EnsureGraphicsResources(r);
	if (!m_solidMat || !m_plumeMat || !m_emissiveMat)
		return;

	// viewTran is scaled by planetRad and rotated to camera space; camPos is -camRotM / planetRad
	const vector3d camRotM = (-camPos) * planetRad;
	const matrix3x3d viewRot = viewTran.GetOrient() * matrix3x3d::Scale(1.0 / renderRad);

	for (const auto &entry : m_entries) {
		const double distCam = (entry.posRotM - camRotM).Length();
		if (distCam > entry.maxRenderDistM)
			continue;

		for (const POIElement &elem : entry.elements) {
			Graphics::MeshObject *mesh = m_meshes[size_t(elem.mesh)].get();
			if (!mesh)
				continue;

			vector3d sc = elem.scale;
			if (elem.isStrobe) {
				const double blink = 0.5 + 0.5 * std::sin(m_animTime * 4.2 + elem.animPhase);
				if (blink <= 0.35)
					continue;
				if (!elem.isPlume)
					sc *= (0.85 + 0.85 * blink);
			} else if (elem.isPlume) {
				const double pulse = 0.82 + 0.18 * std::sin(m_animTime * 1.7 + elem.animPhase);
				sc.y *= pulse;
				sc.x *= (0.90 + 0.12 * std::cos(m_animTime * 1.3 + elem.animPhase));
				sc.z = sc.x;
			}

			const vector3d relViewM = viewRot * (elem.posRotM - camRotM);
			const matrix4x4d mv = matrix4x4d::Translation(relViewM) *
				matrix4x4d(viewRot * elem.orient) *
				matrix4x4d::ScaleMatrix(sc.x, sc.y, sc.z);
			r->SetTransform(matrix4x4f(mv));

			Graphics::Material *mat = elem.isPlume
				? m_plumeMat.get()
				: (elem.isEmissive ? m_emissiveMat.get() : m_solidMat.get());
			r->DrawMesh(mesh, mat);
		}
	}
}
