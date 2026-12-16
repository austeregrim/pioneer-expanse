// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "SurfaceScatter.h"

#include "Body.h"
#include "Frame.h"
#include "Game.h"
#include "GameConfig.h"
#include "GeoSphere.h"
#include "MathUtil.h"
#include "Pi.h"
#include "Planet.h"
#include "Random.h"
#include "Space.h"
#include "SpaceStation.h"
#include "collider/Geom.h"
#include "collider/GeomTree.h"
#include "galaxy/SystemBody.h"
#include "graphics/Light.h"
#include "graphics/Material.h"
#include "graphics/RenderState.h"
#include "graphics/Renderer.h"
#include "graphics/TextureBuilder.h"
#include "graphics/Types.h"
#include "graphics/VertexArray.h"
#include "graphics/VertexBuffer.h"
#include "perlin.h"
#include "planet/WeatherSystem.h"
#include "profiler/Profiler.h"
#include "terrain/PlanetaryGeology.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace {

constexpr int MAX_HULL_VERTS = 48;
constexpr double kMegaBucketScales[4] = { 18.0, 32.0, 56.0, 90.0 };

inline uint64_t SplitMix64(uint64_t x)
{
	x += 0x9E3779B97F4A7C15ULL;
	x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ULL;
	x = (x ^ (x >> 27)) * 0x94D049BB133111EBULL;
	return x ^ (x >> 31);
}

inline uint64_t HashCell(int face, uint8_t tier, int64_t gx, int64_t gz, uint32_t seed)
{
	uint64_t h = SplitMix64(uint64_t(gx) ^ 0xA5A5A5A5A5A5A5A5ULL);
	h ^= SplitMix64(uint64_t(gz) + 0x5555555555555555ULL);
	h ^= SplitMix64((uint64_t(seed) << 16) | (uint64_t(face) << 8) | uint64_t(tier));
	return SplitMix64(h);
}

inline double NextRand01(uint64_t &state)
{
	state = SplitMix64(state);
	return double(state >> 11) * (1.0 / 9007199254740992.0);
}

inline int64_t FloorCell(double coord, double cellSize)
{
	return static_cast<int64_t>(std::floor(coord / cellSize));
}

inline double Smoothstep(double edge0, double edge1, double x)
{
	const double t = Clamp((x - edge0) / (edge1 - edge0), 0.0, 1.0);
	return t * t * (3.0 - 2.0 * t);
}

inline double SmoothMin(double a, double b, double k)
{
	const double h = Clamp(0.5 + 0.5 * (b - a) / k, 0.0, 1.0);
	return MathUtil::mix(b, a, h) - k * h * (1.0 - h);
}

inline float SrgbToLinear(float c)
{
	return (c <= 0.04045f) ? (c / 12.92f) : std::pow((c + 0.055f) / 1.055f, 2.4f);
}

struct CellOffset {
	int64_t dx;
	int64_t dz;
	int64_t distSq;
};

const std::vector<CellOffset> &GetSortedCellOffsets(int range)
{
	thread_local std::unordered_map<int, std::vector<CellOffset>> s_cache;
	auto it = s_cache.find(range);
	if (it != s_cache.end())
		return it->second;

	std::vector<CellOffset> offsets;
	const int span = 2 * range + 1;
	offsets.reserve(size_t(span) * size_t(span));
	for (int64_t dz = -range; dz <= range; ++dz) {
		for (int64_t dx = -range; dx <= range; ++dx) {
			offsets.push_back({ dx, dz, dx * dx + dz * dz });
		}
	}
	std::sort(offsets.begin(), offsets.end(), [](const CellOffset &a, const CellOffset &b) {
		return a.distSq < b.distSq;
	});
	return s_cache.emplace(range, std::move(offsets)).first->second;
}

struct PolyFace {
	std::vector<vector3d> pts;
	vector3d normal;
};

std::vector<PolyFace> BuildCubePolyhedron(double halfExtent)
{
	const double h = halfExtent;
	return {
		{ { { h, -h, h }, { h, -h, -h }, { h, h, -h }, { h, h, h } }, { 1, 0, 0 } },
		{ { { -h, -h, -h }, { -h, -h, h }, { -h, h, h }, { -h, h, -h } }, { -1, 0, 0 } },
		{ { { -h, h, h }, { h, h, h }, { h, h, -h }, { -h, h, -h } }, { 0, 1, 0 } },
		{ { { -h, -h, -h }, { h, -h, -h }, { h, -h, h }, { -h, -h, h } }, { 0, -1, 0 } },
		{ { { -h, -h, h }, { h, -h, h }, { h, h, h }, { -h, h, h } }, { 0, 0, 1 } },
		{ { { h, -h, -h }, { -h, -h, -h }, { -h, h, -h }, { h, h, -h } }, { 0, 0, -1 } },
	};
}

void ClipPolyhedronByPlane(std::vector<PolyFace> &faces, const vector3d &planeN, double planeD)
{
	constexpr double kEps = 1e-6;
	std::vector<vector3d> capPts;
	std::vector<PolyFace> nextFaces;
	nextFaces.reserve(faces.size() + 1);

	auto addCapPt = [&](const vector3d &pt) {
		for (const vector3d &q : capPts) {
			if ((pt - q).LengthSqr() < 1e-10)
				return;
		}
		capPts.push_back(pt);
	};

	for (const PolyFace &f : faces) {
		const size_t n = f.pts.size();
		if (n < 3)
			continue;

		std::vector<double> dist(n);
		for (size_t i = 0; i < n; ++i)
			dist[i] = f.pts[i].Dot(planeN) - planeD;

		std::vector<vector3d> out;
		out.reserve(n + 2);
		for (size_t i = 0; i < n; ++i) {
			const size_t j = (i + 1 < n) ? (i + 1) : 0;
			const vector3d &a = f.pts[i];
			const vector3d &b = f.pts[j];
			const double da = dist[i];
			const double db = dist[j];
			const bool aIn = (da <= kEps);
			const bool bIn = (db <= kEps);

			if (aIn) {
				out.push_back(a);
				if (std::abs(da) <= kEps)
					addCapPt(a);
			}
			if (aIn != bIn) {
				const double denom = da - db;
				const double t = (std::abs(denom) > 1e-12) ? Clamp(da / denom, 0.0, 1.0) : 0.5;
				const vector3d inter = a + (b - a) * t;
				out.push_back(inter);
				addCapPt(inter);
			}
		}

		// Deduplicate adjacent tiny edges
		std::vector<vector3d> cleaned;
		cleaned.reserve(out.size());
		for (const vector3d &pt : out) {
			if (cleaned.empty() || (pt - cleaned.back()).LengthSqr() >= 1e-10)
				cleaned.push_back(pt);
		}
		if (cleaned.size() >= 2 && (cleaned.front() - cleaned.back()).LengthSqr() < 1e-10)
			cleaned.pop_back();

		if (cleaned.size() >= 3)
			nextFaces.push_back({ std::move(cleaned), f.normal });
	}

	if (capPts.size() >= 3) {
		vector3d centroid(0.0);
		for (const vector3d &pt : capPts)
			centroid += pt;
		centroid *= (1.0 / double(capPts.size()));

		const vector3d ref = (std::abs(planeN.y) < 0.90) ? vector3d(0.0, 1.0, 0.0) : vector3d(1.0, 0.0, 0.0);
		const vector3d uAxis = ref.Cross(planeN).Normalized();
		const vector3d vAxis = planeN.Cross(uAxis).Normalized();

		std::sort(capPts.begin(), capPts.end(), [&](const vector3d &a, const vector3d &b) {
			const vector3d da = a - centroid;
			const vector3d db = b - centroid;
			const double angA = std::atan2(da.Dot(vAxis), da.Dot(uAxis));
			const double angB = std::atan2(db.Dot(vAxis), db.Dot(uAxis));
			return angA < angB;
		});

		nextFaces.push_back({ std::move(capPts), planeN });
	}

	faces.swap(nextFaces);
}

template <typename ColorFn>
std::unique_ptr<Graphics::MeshObject> EmitClippedPolyhedronMesh(
	Graphics::Renderer *r,
	std::vector<PolyFace> &faces,
	const vector3f &axisScale,
	const vector3d &noiseOff,
	double centerWarpAmp,
	float uvScale,
	bool withTangents,
	ColorFn &&colorFn,
	std::vector<vector3f> &outShadowHull)
{
	outShadowHull.clear();

	for (PolyFace &f : faces) {
		for (vector3d &pt : f.pts) {
			pt.x *= double(axisScale.x);
			pt.y *= double(axisScale.y);
			pt.z *= double(axisScale.z);
			if (outShadowHull.size() < size_t(MAX_HULL_VERTS)) {
				const vector3f pf(float(pt.x), float(pt.y), float(pt.z));
				bool dup = false;
				for (const vector3f &q : outShadowHull) {
					if ((pf - q).LengthSqr() < 1e-4f) {
						dup = true;
						break;
					}
				}
				if (!dup)
					outShadowHull.push_back(pf);
			}
		}
		if (f.pts.size() >= 3) {
			f.normal = (f.pts[1] - f.pts[0]).Cross(f.pts[2] - f.pts[0]).NormalizedSafe();
		}
	}

	const Graphics::AttributeSet attribs = withTangents
		? (Graphics::ATTRIB_POSITION | Graphics::ATTRIB_NORMAL | Graphics::ATTRIB_DIFFUSE | Graphics::ATTRIB_UV0 | Graphics::ATTRIB_TANGENT)
		: (Graphics::ATTRIB_POSITION | Graphics::ATTRIB_NORMAL | Graphics::ATTRIB_DIFFUSE);
	Graphics::VertexArray va(attribs);

	auto projectTriUV = [uvScale](const vector3f &v, int domAxis) -> vector2f {
		if (domAxis == 0)
			return vector2f(v.z, v.y) * uvScale;
		if (domAxis == 1)
			return vector2f(v.x, v.z) * uvScale;
		return vector2f(v.x, v.y) * uvScale;
	};

	std::vector<uint16_t> indices;
	indices.reserve(faces.size() * 18);

	for (const PolyFace &f : faces) {
		const size_t n = f.pts.size();
		if (n < 3)
			continue;

		const vector3f faceN(float(f.normal.x), float(f.normal.y), float(f.normal.z));
		const float ax = std::abs(faceN.x), ay = std::abs(faceN.y), az = std::abs(faceN.z);
		int domAxis = 2;
		vector3f tAxis(1.0f, 0.0f, 0.0f);
		if (ax >= ay && ax >= az) {
			domAxis = 0;
			tAxis = vector3f(0.0f, 0.0f, 1.0f);
		} else if (ay >= ax && ay >= az) {
			domAxis = 1;
			tAxis = vector3f(1.0f, 0.0f, 0.0f);
		}

		vector3d center(0.0);
		for (const vector3d &pt : f.pts)
			center += pt;
		center *= (1.0 / double(n));
		if (centerWarpAmp > 0.0) {
			center += f.normal * (centerWarpAmp * noise(center * 3.5 + noiseOff));
		}
		const vector3f cPos(float(center.x), float(center.y), float(center.z));

		for (size_t i = 0; i < n; ++i) {
			const size_t j = (i + 1 < n) ? (i + 1) : 0;
			const vector3f p0(float(f.pts[i].x), float(f.pts[i].y), float(f.pts[i].z));
			const vector3f p1(float(f.pts[j].x), float(f.pts[j].y), float(f.pts[j].z));
			vector3f triN = (p0 - cPos).Cross(p1 - cPos).NormalizedSafe();
			if (triN.LengthSqr() < 0.01f)
				triN = faceN;

			const vector3f triVerts[3] = { cPos, p0, p1 };
			for (int k = 0; k < 3; ++k) {
				const vector3f &vp = triVerts[k];
				const Color vc = colorFn(vp, triN);
				const uint16_t mapped = uint16_t(va.GetNumVerts());
				if (withTangents) {
					vector3f tang = (tAxis - triN * triN.Dot(tAxis)).NormalizedSafe();
					if (tang.LengthSqr() < 0.01f)
						tang = vector3f(0.0f, 1.0f, 0.0f);
					va.Add(vp, vc, triN, projectTriUV(vp, domAxis), tang);
				} else {
					va.Add(vp, vc, triN);
				}
				indices.push_back(mapped);
			}
		}
	}

	Graphics::IndexBuffer *idxBuf = r->CreateIndexBuffer(Uint32(indices.size()), Graphics::BUFFER_USAGE_STATIC, Graphics::INDEX_BUFFER_16BIT);
	Uint16 *idxPtr = idxBuf->Map16(Graphics::BUFFER_MAP_WRITE);
	std::copy(indices.begin(), indices.end(), idxPtr);
	idxBuf->Unmap();

	return std::unique_ptr<Graphics::MeshObject>(r->CreateMeshObjectFromArray(&va, idxBuf));
}

inline float Cross2D(const vector2f &o, const vector2f &a, const vector2f &b)
{
	return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x);
}

// Andrew's monotone chain 2D convex hull on stack-allocated arrays (zero heap allocations)
int BuildConvexHull2D(vector2f *pts, int n, vector2f *outHull)
{
	if (n <= 0)
		return 0;
	if (n <= 2) {
		for (int i = 0; i < n; ++i)
			outHull[i] = pts[i];
		return n;
	}

	std::sort(pts, pts + n, [](const vector2f &a, const vector2f &b) {
		return (a.x < b.x) || (a.x == b.x && a.y < b.y);
	});

	int k = 0;
	for (int i = 0; i < n; ++i) {
		while (k >= 2 && Cross2D(outHull[k - 2], outHull[k - 1], pts[i]) <= 1e-6f)
			--k;
		outHull[k++] = pts[i];
	}
	const int t = k + 1;
	for (int i = n - 2; i >= 0; --i) {
		while (k >= t && Cross2D(outHull[k - 2], outHull[k - 1], pts[i]) <= 1e-6f)
			--k;
		outHull[k++] = pts[i];
	}
	return k - 1;
}

} // namespace

size_t SurfaceScatter::CellKeyHash::operator()(const CellKey &k) const noexcept
{
	uint64_t h = SplitMix64(uint64_t(k.gx));
	h ^= SplitMix64(uint64_t(k.gz) + 0x9E3779B97F4A7C15ULL);
	h ^= SplitMix64((uint64_t(k.face) << 8) | uint64_t(k.tier));
	return size_t(SplitMix64(h));
}

SurfaceScatter::SurfaceScatter(Planet *planet) :
	m_planet(planet),
	m_planetRadius(1.0),
	m_invPlanetRadius(1.0),
	m_baseSeed(1),
	m_hasOcean(false),
	m_hasLava(false),
	m_icyness(0.0),
	m_volcanicity(0.0),
	m_iceSupport(0.0),
	m_iceWorldBias(0.0),
	m_hasAtmosphere(false),
	m_atmosDensity(0.0),
	m_atmosColor(160, 185, 220, 255),
	m_dustColor(168, 152, 136, 255),
	m_shadowVerts(Graphics::ATTRIB_POSITION | Graphics::ATTRIB_DIFFUSE)
{
	const SystemBody *sbody = m_planet ? m_planet->GetSystemBody() : nullptr;
	if (sbody) {
		m_planetRadius = std::max(1.0, sbody->GetRadius());
		m_invPlanetRadius = 1.0 / m_planetRadius;
		m_baseSeed = sbody->GetSeed();
		m_hasOcean = (sbody->GetVolatileLiquid() > 0.05);
		m_icyness = Clamp(sbody->GetVolatileIces(), 0.0, 1.0);
		m_volcanicity = Clamp(sbody->GetVolcanicity(), 0.0, 1.0);
		m_hasLava = (m_volcanicity > 0.70);
		m_dustColor = sbody->CalcSurfaceDustColor();

		// Match GeoSphere.cpp:659-672 iceSupport & iceWorldBias logic
		const double avgTemp = double(sbody->GetAverageTemp());
		const char *colorName = m_planet->GetColorFractalName();
		const char *safeColorName = colorName ? colorName : "";
		const bool isStarOrBH = sbody->IsBlackHole() ||
			sbody->GetSuperType() == SystemBody::SUPERTYPE_STAR ||
			sbody->GetType() == SystemBody::TYPE_BROWN_DWARF;
		const bool isIceFractal = !isStarOrBH && (std::strcmp(safeColorName, "Ice") == 0);
		const bool isIcyDwarf = !isStarOrBH && (std::strcmp(safeColorName, "DwarfPlanet") == 0) && (m_icyness > 0.45);
		m_iceSupport = (isIceFractal || isIcyDwarf)
			? 1.0
			: (isStarOrBH ? 0.0 : Clamp(m_icyness / 0.03, 0.0, 1.0) * Clamp((350.0 - avgTemp) / 40.0, 0.0, 1.0));
		m_iceWorldBias = (isIceFractal || isIcyDwarf)
			? Clamp(0.65 + 0.35 * m_icyness, 0.65, 1.0)
			: Clamp((m_icyness - 0.45) / 0.50, 0.0, 1.0) * Clamp((265.0 - avgTemp) / 45.0, 0.0, 1.0);

		sbody->GetAtmosphereFlavor(&m_atmosColor, &m_atmosDensity);
		m_hasAtmosphere = (m_atmosDensity > 0.005);
	}
}

SurfaceScatter::~SurfaceScatter()
{
	ClearActiveCollisionGeoms();
}

void SurfaceScatter::ClearActiveCollisionGeoms()
{
	if (m_activeMegaGeoms.empty()) {
		m_registeredRotFrameId = FrameId::Invalid;
		return;
	}
	Frame *rf = m_registeredRotFrameId.valid() ? Frame::GetFrame(m_registeredRotFrameId) : nullptr;
	for (auto &kv : m_activeMegaGeoms) {
		if (kv.second.geom) {
			if (rf) {
				rf->RemoveStaticGeom(kv.second.geom);
			}
			delete kv.second.geom;
		}
	}
	m_activeMegaGeoms.clear();
	m_registeredRotFrameId = FrameId::Invalid;
}

std::unique_ptr<Graphics::MeshObject> SurfaceScatter::BuildMegaOutcropMesh(
	Graphics::Renderer *r,
	int archetype,
	bool withTangents,
	std::vector<vector3f> &outShadowHull,
	std::vector<vector3f> &outColVerts,
	std::vector<uint32_t> &outColIndices) const
{
	outShadowHull.clear();
	outColVerts.clear();
	outColIndices.clear();

	const Graphics::AttributeSet attribs = withTangents
		? (Graphics::ATTRIB_POSITION | Graphics::ATTRIB_NORMAL | Graphics::ATTRIB_DIFFUSE | Graphics::ATTRIB_UV0 | Graphics::ATTRIB_TANGENT)
		: (Graphics::ATTRIB_POSITION | Graphics::ATTRIB_NORMAL | Graphics::ATTRIB_DIFFUSE);
	Graphics::VertexArray va(attribs);
	std::vector<uint16_t> drawIndices;

	auto addShadowPt = [&](const vector3f &pt) {
		if (outShadowHull.size() >= size_t(MAX_HULL_VERTS))
			return;
		for (const vector3f &q : outShadowHull) {
			if ((pt - q).LengthSqr() < 1e-3f)
				return;
		}
		outShadowHull.push_back(pt);
	};

	auto pushTri = [&](const vector3f &a, const vector3f &b, const vector3f &c, const Color &ca, const Color &cb, const Color &cc) {
		const vector3f n = (b - a).Cross(c - a).NormalizedSafe();
		const float ax = std::abs(n.x), ay = std::abs(n.y), az = std::abs(n.z);
		int domAxis = 2;
		vector3f tAxis(1.0f, 0.0f, 0.0f);
		if (ax >= ay && ax >= az) {
			domAxis = 0;
			tAxis = vector3f(0.0f, 0.0f, 1.0f);
		} else if (ay >= ax && ay >= az) {
			domAxis = 1;
			tAxis = vector3f(1.0f, 0.0f, 0.0f);
		}
		auto projUV = [domAxis](const vector3f &v) -> vector2f {
			if (domAxis == 0) return vector2f(v.z, v.y) * 0.25f;
			if (domAxis == 1) return vector2f(v.x, v.z) * 0.25f;
			return vector2f(v.x, v.y) * 0.25f;
		};
		vector3f tang = (tAxis - n * n.Dot(tAxis)).NormalizedSafe();
		if (tang.LengthSqr() < 0.01f)
			tang = vector3f(0.0f, 1.0f, 0.0f);

		const vector3f pts[3] = { a, b, c };
		const Color cols[3] = { ca, cb, cc };
		for (int k = 0; k < 3; ++k) {
			const uint16_t idx = uint16_t(va.GetNumVerts());
			if (withTangents) {
				va.Add(pts[k], cols[k], n, projUV(pts[k]), tang);
			} else {
				va.Add(pts[k], cols[k], n);
			}
			drawIndices.push_back(idx);
			outColIndices.push_back(uint32_t(outColVerts.size()));
			outColVerts.push_back(pts[k]);
			addShadowPt(pts[k]);
		}
	};

	auto pushQuad = [&](const vector3f &v00, const vector3f &v10, const vector3f &v11, const vector3f &v01,
		const Color &c00, const Color &c10, const Color &c11, const Color &c01) {
		pushTri(v00, v10, v11, c00, c10, c11);
		pushTri(v00, v11, v01, c00, c11, c01);
	};

	auto strataCol = [&](float bedCoord, bool icy) -> Color {
		const float wave = 0.5f + 0.5f * std::sin(bedCoord * 18.0f);
		if (icy) {
			const uint8_t rC = uint8_t(190.0f + 45.0f * wave);
			const uint8_t gC = uint8_t(212.0f + 35.0f * wave);
			const uint8_t bC = uint8_t(230.0f + 25.0f * wave);
			return Color(rC, gC, bC, 255);
		}
		const uint8_t rC = uint8_t(165.0f + 65.0f * wave);
		const uint8_t gC = uint8_t(145.0f + 55.0f * wave);
		const uint8_t bC = uint8_t(128.0f + 48.0f * wave);
		return Color(rC, gC, bC, 255);
	};

	if (archetype == MEGA_HOGBACK_SLAB) {
		// Vasquez Rocks style tilted overhanging sandstone fin (sheared +Z by +0.62 * y, deep -0.45 foundation)
		const int ySegs = 6;
		const float wX = 0.85f;
		const float yMin = -0.45f;
		const float hY = 1.15f;
		const float thickZ = 0.28f;
		for (int iy = 0; iy < ySegs; ++iy) {
			const float u0 = float(iy) / float(ySegs);
			const float u1 = float(iy + 1) / float(ySegs);
			const float y0 = yMin + u0 * (hY - yMin);
			const float y1 = yMin + u1 * (hY - yMin);
			const float t0 = Clamp(y0 / hY, 0.0f, 1.0f);
			const float t1 = Clamp(y1 / hY, 0.0f, 1.0f);
			const float x0 = wX * (1.0f - 0.32f * t0);
			const float x1 = wX * (1.0f - 0.32f * t1);
			const float zOff0 = 0.62f * y0;
			const float zOff1 = 0.62f * y1;
			const float ledge0 = 0.04f * std::sin(t0 * 14.0f);
			const float ledge1 = 0.04f * std::sin(t1 * 14.0f);
			const float zF0 = zOff0 + thickZ * (1.0f - 0.25f * t0) + ledge0;
			const float zB0 = zOff0 - thickZ * (1.0f - 0.25f * t0);
			const float zF1 = zOff1 + thickZ * (1.0f - 0.25f * t1) + ledge1;
			const float zB1 = zOff1 - thickZ * (1.0f - 0.25f * t1);
			const Color c0 = strataCol(t0, false);
			const Color c1 = strataCol(t1, false);
			pushQuad({ -x0, y0, zF0 }, { x0, y0, zF0 }, { x1, y1, zF1 }, { -x1, y1, zF1 }, c0, c0, c1, c1);
			pushQuad({ x0, y0, zB0 }, { -x0, y0, zB0 }, { -x1, y1, zB1 }, { x1, y1, zB1 }, c0, c0, c1, c1);
			pushQuad({ x0, y0, zF0 }, { x0, y0, zB0 }, { x1, y1, zB1 }, { x1, y1, zF1 }, c0, c0, c1, c1);
			pushQuad({ -x0, y0, zB0 }, { -x0, y0, zF0 }, { -x1, y1, zF1 }, { -x1, y1, zB1 }, c0, c0, c1, c1);
			if (iy == 0) {
				pushQuad({ -x0, y0, zB0 }, { x0, y0, zB0 }, { x0, y0, zF0 }, { -x0, y0, zF0 }, c0, c0, c0, c0);
			}
			if (iy == ySegs - 1) {
				pushQuad({ -x1, y1, zF1 }, { x1, y1, zF1 }, { x1, y1, zB1 }, { -x1, y1, zB1 }, c1, c1, c1, c1);
			}
		}
	} else if (archetype == MEGA_SLOT_CANYON_RIB) {
		// Antelope Canyon curved, undercut overhanging sandstone buttress (deep -0.45 foundation)
		const int ySegs = 7;
		const float wX = 0.72f;
		const float yMin = -0.45f;
		const float hY = 1.10f;
		for (int iy = 0; iy < ySegs; ++iy) {
			const float u0 = float(iy) / float(ySegs);
			const float u1 = float(iy + 1) / float(ySegs);
			const float y0 = yMin + u0 * (hY - yMin);
			const float y1 = yMin + u1 * (hY - yMin);
			const float t0 = Clamp(y0 / hY, 0.0f, 1.0f);
			const float t1 = Clamp(y1 / hY, 0.0f, 1.0f);
			const float overhang0 = 0.42f * std::sin(t0 * float(M_PI) * 0.85f);
			const float overhang1 = 0.42f * std::sin(t1 * float(M_PI) * 0.85f);
			const float thick0 = 0.22f + 0.16f * std::sin(t0 * float(M_PI));
			const float thick1 = 0.22f + 0.16f * std::sin(t1 * float(M_PI));
			const float x0 = wX * (1.0f - 0.18f * t0);
			const float x1 = wX * (1.0f - 0.18f * t1);
			const Color c0 = strataCol(t0 * 1.2f, false);
			const Color c1 = strataCol(t1 * 1.2f, false);
			pushQuad({ -x0, y0, overhang0 + thick0 }, { x0, y0, overhang0 + thick0 }, { x1, y1, overhang1 + thick1 }, { -x1, y1, overhang1 + thick1 }, c0, c0, c1, c1);
			pushQuad({ x0, y0, overhang0 - thick0 }, { -x0, y0, overhang0 - thick0 }, { -x1, y1, overhang1 - thick1 }, { x1, y1, overhang1 - thick1 }, c0, c0, c1, c1);
			pushQuad({ x0, y0, overhang0 + thick0 }, { x0, y0, overhang0 - thick0 }, { x1, y1, overhang1 - thick1 }, { x1, y1, overhang1 + thick1 }, c0, c0, c1, c1);
			pushQuad({ -x0, y0, overhang0 - thick0 }, { -x0, y0, overhang0 + thick0 }, { -x1, y1, overhang1 + thick1 }, { -x1, y1, overhang1 - thick1 }, c0, c0, c1, c1);
			if (iy == 0) {
				pushQuad({ -x0, y0, overhang0 - thick0 }, { x0, y0, overhang0 - thick0 }, { x0, y0, overhang0 + thick0 }, { -x0, y0, overhang0 + thick0 }, c0, c0, c0, c0);
			}
			if (iy == ySegs - 1) {
				pushQuad({ -x1, y1, overhang1 + thick1 }, { x1, y1, overhang1 + thick1 }, { x1, y1, overhang1 - thick1 }, { -x1, y1, overhang1 - thick1 }, c1, c1, c1, c1);
			}
		}
	} else if (archetype == MEGA_BASALT_PILLAR_CLUSTER) {
		// 6 hexagonal basalt columns of staggered heights (deep -0.45 foundation)
		struct ColSpec { float ox, oz, rad, h; };
		static constexpr ColSpec kCols[6] = {
			{  0.00f,  0.00f, 0.28f, 1.15f },
			{  0.42f,  0.14f, 0.24f, 0.88f },
			{ -0.40f,  0.18f, 0.23f, 0.96f },
			{  0.22f, -0.38f, 0.22f, 0.72f },
			{ -0.26f, -0.34f, 0.24f, 0.64f },
			{  0.02f,  0.44f, 0.21f, 0.54f }
		};
		for (int c = 0; c < 6; ++c) {
			const ColSpec &cs = kCols[c];
			const Color cBot = strataCol(0.1f + 0.12f * float(c), false);
			const Color cTop = strataCol(0.75f + 0.08f * float(c), false);
			const vector3f topCenter(cs.ox, cs.h, cs.oz);
			for (int s = 0; s < 6; ++s) {
				const float a0 = float(s) * (2.0f * float(M_PI) / 6.0f);
				const float a1 = float(s + 1) * (2.0f * float(M_PI) / 6.0f);
				const vector3f b0(cs.ox + cs.rad * std::cos(a0), -0.45f, cs.oz + cs.rad * std::sin(a0));
				const vector3f b1(cs.ox + cs.rad * std::cos(a1), -0.45f, cs.oz + cs.rad * std::sin(a1));
				const vector3f t0(b0.x, cs.h, b0.z);
				const vector3f t1(b1.x, cs.h, b1.z);
				pushQuad(b0, b1, t1, t0, cBot, cBot, cTop, cTop);
				pushTri(topCenter, t1, t0, cTop, cTop, cTop);
			}
		}
	} else {
		// MEGA_CRATER_MONOLITH: tall angular shatter-cone / cryo-ice spire (deep -0.45 foundation)
		const int sides = 6;
		const float rBase = 0.48f;
		const float rMid = 0.52f;
		const float yMid = 0.55f;
		const float yTop = 1.32f;
		const vector3f apex(0.08f, yTop, -0.06f);
		const Color cBase = strataCol(0.15f, true);
		const Color cMid = strataCol(0.55f, true);
		const Color cTop = strataCol(0.95f, true);
		for (int s = 0; s < sides; ++s) {
			const float a0 = float(s) * (2.0f * float(M_PI) / float(sides));
			const float a1 = float(s + 1) * (2.0f * float(M_PI) / float(sides));
			const float j0 = 1.0f + 0.16f * std::sin(float(s) * 2.7f);
			const float j1 = 1.0f + 0.16f * std::sin(float(s + 1) * 2.7f);
			const vector3f b0(rBase * j0 * std::cos(a0), -0.45f, rBase * j0 * std::sin(a0));
			const vector3f b1(rBase * j1 * std::cos(a1), -0.45f, rBase * j1 * std::sin(a1));
			const vector3f m0(rMid * j0 * std::cos(a0 + 0.12f), yMid, rMid * j0 * std::sin(a0 + 0.12f));
			const vector3f m1(rMid * j1 * std::cos(a1 + 0.12f), yMid, rMid * j1 * std::sin(a1 + 0.12f));
			pushQuad(b0, b1, m1, m0, cBase, cBase, cMid, cMid);
			pushTri(m0, m1, apex, cMid, cMid, cTop);
		}
	}

	Graphics::IndexBuffer *idxBuf = r->CreateIndexBuffer(Uint32(drawIndices.size()), Graphics::BUFFER_USAGE_STATIC, Graphics::INDEX_BUFFER_16BIT);
	Uint16 *idxPtr = idxBuf->Map16(Graphics::BUFFER_MAP_WRITE);
	std::copy(drawIndices.begin(), drawIndices.end(), idxPtr);
	idxBuf->Unmap();

	return std::unique_ptr<Graphics::MeshObject>(r->CreateMeshObjectFromArray(&va, idxBuf));
}

void SurfaceScatter::InitGraphics(Graphics::Renderer *r, int quality, bool enhanced)
{
	ClearActiveCollisionGeoms();

	const int subdivs = (quality <= 1) ? 1 : 2;
	const bool useNormalMap = (quality >= 2) && enhanced;

	Graphics::MaterialDescriptor rockDesc;
	rockDesc.lighting = true;
	rockDesc.vertexColors = true;
	if (useNormalMap) {
		rockDesc.textures = 1;
		rockDesc.normalMap = true;
	}

	Graphics::RenderStateDesc rockRsd;
	for (int i = 0; i < NUM_VARIANTS; ++i) {
		m_rockMeshes[i] = BuildRockMesh(r, m_baseSeed + uint32_t(i) * 4999U + 271U, i, subdivs, useNormalMap, m_rockShadowHulls[i]);
		m_iceMeshes[i] = BuildIceMesh(r, m_baseSeed + uint32_t(i) * 7919U + 613U, i, subdivs, useNormalMap, m_iceShadowHulls[i]);
	}
	for (int a = 0; a < NUM_MEGA_ARCHETYPES; ++a) {
		std::vector<vector3f> colVerts;
		std::vector<uint32_t> colIndices;
		m_megaMeshes[a] = BuildMegaOutcropMesh(r, a, useNormalMap, m_megaShadowHulls[a], colVerts, colIndices);
		const std::vector<Uint32> triFlags(colIndices.size() / 3, 0u);
		for (int b = 0; b < NUM_MEGA_BUCKETS; ++b) {
			const float sc = float(kMegaBucketScales[b]);
			std::vector<vector3f> scaledVerts(colVerts.size());
			for (size_t vi = 0; vi < colVerts.size(); ++vi) {
				scaledVerts[vi] = colVerts[vi] * sc;
			}
			m_megaGeomTrees[a][b] = std::make_unique<GeomTree>(
				int(scaledVerts.size()), int(colIndices.size() / 3),
				scaledVerts, colIndices, triFlags);
		}
	}

	Graphics::VertexFormatDesc vtxFormat = m_rockMeshes[0]->GetFormat();
	size_t ai = vtxFormat.GetNumAttribs();
	vtxFormat.attribs[ai++] = { Graphics::ATTRIB_FORMAT_MAT4x4, 6, 1, uint16_t(offsetof(RockInstanceGPU, modelView)) };
	vtxFormat.attribs[ai++] = { Graphics::ATTRIB_FORMAT_FLOAT4, 10, 1, uint16_t(offsetof(RockInstanceGPU, diffuse)) };
	vtxFormat.attribs[ai++] = { Graphics::ATTRIB_FORMAT_FLOAT4, 11, 1, uint16_t(offsetof(RockInstanceGPU, emissive)) };
	vtxFormat.bindings[1] = { sizeof(RockInstanceGPU), true, Graphics::ATTRIB_RATE_INSTANCE };

	m_rockMaterial.reset(r->CreateMaterial("rock_instanced", rockDesc, rockRsd, vtxFormat));
	m_rockMaterial->diffuse = Color::WHITE;
	m_rockMaterial->specular = Color(18, 17, 16, 255);
	m_rockMaterial->shininess = 5.0f;
	m_rockMaterial->SetPushConstant("rockLightScale"_hash, Color4f(1.0f, 1.0f, 1.0f, 1.0f));
	m_rockMaterial->SetPushConstant("surfaceEnv"_hash, Color4f(0.0f, 0.0f, 0.0f, 1.0f));
	if (useNormalMap) {
		m_rockMaterial->SetTexture("diffuse"_hash,
			Graphics::TextureBuilder::Model("textures/surface_rock_diffuse.png").GetOrCreateTexture(r, "model"));
		m_rockMaterial->SetTexture("normal"_hash,
			Graphics::TextureBuilder::Normal("textures/surface_rock_normal.png").GetOrCreateTexture(r, "model"));
	}

	m_iceMaterial.reset(r->CreateMaterial("rock_instanced", rockDesc, rockRsd, vtxFormat));
	m_iceMaterial->diffuse = Color::WHITE;
	m_iceMaterial->specular = Color(215, 236, 255, 255);
	m_iceMaterial->shininess = 112.0f;
	m_iceMaterial->SetPushConstant("rockLightScale"_hash, Color4f(1.0f, 1.0f, 1.0f, 1.0f));
	m_iceMaterial->SetPushConstant("surfaceEnv"_hash, Color4f(0.0f, 0.0f, 0.0f, 1.0f));
	if (useNormalMap) {
		m_iceMaterial->SetTexture("diffuse"_hash,
			Graphics::TextureBuilder::Model("textures/ice_diffuse.png").GetOrCreateTexture(r, "model"));
		m_iceMaterial->SetTexture("normal"_hash,
			Graphics::TextureBuilder::Normal("textures/ice_normal.png").GetOrCreateTexture(r, "model"));
	}

	if (!m_shadowMaterial) {
		Graphics::MaterialDescriptor shadowDesc;
		Graphics::RenderStateDesc shadowRsd;
		shadowRsd.blendMode = Graphics::BLEND_ALPHA;
		shadowRsd.depthWrite = false;
		shadowRsd.cullMode = Graphics::CULL_NONE;
		shadowRsd.primitiveType = Graphics::TRIANGLES;

		auto shadowVfmt = Graphics::VertexFormatDesc::FromAttribSet(Graphics::ATTRIB_POSITION | Graphics::ATTRIB_DIFFUSE);
		m_shadowMaterial.reset(r->CreateMaterial("vtxColor", shadowDesc, shadowRsd, shadowVfmt));
	}
	m_builtQuality = quality;
	m_builtEnhanced = enhanced;
}

std::unique_ptr<Graphics::MeshObject> SurfaceScatter::BuildRockMesh(Graphics::Renderer *r, uint32_t seed, int variant, int subdivs, bool withTangents, std::vector<vector3f> &outShadowHull) const
{
	(void)subdivs;
	Random rng(seed);
	const vector3d noiseOff(rng.Double(0.0, 256.0), rng.Double(0.0, 256.0), rng.Double(0.0, 256.0));

	// 6 distinct grounded geological proportions (Image 3 angular fractured blocks & cobbles)
	vector3f axisScale;
	switch (variant % 6) {
	case 0: // Chunky angular trapezoidal boulder
		axisScale = vector3f(float(rng.Double(1.05, 1.24)), float(rng.Double(0.70, 0.86)), float(rng.Double(0.88, 1.06)));
		break;
	case 1: // Asymmetric fractured wedge
		axisScale = vector3f(float(rng.Double(1.18, 1.44)), float(rng.Double(0.72, 0.88)), float(rng.Double(0.78, 0.96)));
		break;
	case 2: // Broad angular outcrop block with flat broken top
		axisScale = vector3f(float(rng.Double(1.22, 1.46)), float(rng.Double(0.56, 0.70)), float(rng.Double(0.96, 1.18)));
		break;
	case 3: // Tall jagged angular crag
		axisScale = vector3f(float(rng.Double(0.86, 1.04)), float(rng.Double(0.96, 1.20)), float(rng.Double(0.80, 0.98)));
		break;
	case 4: // Fractured cobble clast
		axisScale = vector3f(float(rng.Double(1.04, 1.24)), float(rng.Double(0.62, 0.76)), float(rng.Double(0.84, 1.02)));
		break;
	default: // Elongated angular stone fragment
		axisScale = vector3f(float(rng.Double(1.20, 1.46)), float(rng.Double(0.54, 0.68)), float(rng.Double(0.72, 0.88)));
		break;
	}

	std::vector<PolyFace> faces = BuildCubePolyhedron(1.8);

	// Broad flat bottom cleavage plane so every boulder seats firmly into the ground
	ClipPolyhedronByPlane(faces, vector3d(rng.Double(-0.10, 0.10), -1.0, rng.Double(-0.10, 0.10)).Normalized(), rng.Double(0.36, 0.46));

	// 1-2 broad tilted top cleavage faces
	const int topCount = 1 + int(rng.Int32(0, 1));
	for (int k = 0; k < topCount; ++k) {
		const double ang = rng.Double(0.0, 2.0 * M_PI);
		const double tilt = (k == 0) ? rng.Double(0.08, 0.34) : rng.Double(0.36, 0.68);
		const vector3d n(std::cos(ang) * tilt, rng.Double(0.68, 0.96), std::sin(ang) * tilt);
		ClipPolyhedronByPlane(faces, n.Normalized(), rng.Double(0.44, 0.68));
	}

	// 5-6 steep angular side cleavage faces
	const int sideCount = 5 + int(rng.Int32(0, 1));
	const double baseAng = rng.Double(0.0, 2.0 * M_PI);
	for (int k = 0; k < sideCount; ++k) {
		const double ang = baseAng + (double(k) / double(sideCount)) * 2.0 * M_PI + rng.Double(-0.28, 0.28);
		const vector3d n(std::cos(ang), rng.Double(-0.15, 0.38), std::sin(ang));
		ClipPolyhedronByPlane(faces, n.Normalized(), rng.Double(0.54, 0.86));
	}

	// 1-2 corner-chip bevel planes
	const int bevelCount = 1 + int(rng.Int32(0, 1));
	for (int k = 0; k < bevelCount; ++k) {
		const double ang = rng.Double(0.0, 2.0 * M_PI);
		const vector3d n(std::cos(ang), rng.Double(0.25, 0.65), std::sin(ang));
		ClipPolyhedronByPlane(faces, n.Normalized(), rng.Double(0.68, 0.84));
	}

	if (faces.size() < 4)
		faces = BuildCubePolyhedron(0.65);

	auto rockColorFn = [&](const vector3f &vp, const vector3f &) -> Color {
		const float hWeight = Clamp((vp.y / std::max(0.1f, axisScale.y) + 0.42f) / 1.05f, 0.0f, 1.0f);
		const int ao = Clamp(int((192.0 + 60.0 * hWeight) + 10.0 * noise(vector3d(vp) * 2.8 + noiseOff)), 184, 252);
		return Color(uint8_t(ao), uint8_t(ao), uint8_t(ao), 255);
	};

	return EmitClippedPolyhedronMesh(r, faces, axisScale, noiseOff, 0.018, 0.95f, withTangents, rockColorFn, outShadowHull);
}

std::unique_ptr<Graphics::MeshObject> SurfaceScatter::BuildIceMesh(Graphics::Renderer *r, uint32_t seed, int variant, int subdivs, bool withTangents, std::vector<vector3f> &outShadowHull) const
{
	(void)subdivs;
	Random rng(seed);
	const vector3d dustOff(rng.Double(0.0, 256.0), rng.Double(0.0, 256.0), rng.Double(0.0, 256.0));

	// 6 grounded ice-block & pressure-ridge serac silhouettes
	vector3f axisScale;
	switch (variant % 6) {
	case 0: // Stepped glacial ice block
		axisScale = vector3f(float(rng.Double(0.96, 1.18)), float(rng.Double(0.74, 0.92)), float(rng.Double(0.92, 1.12)));
		break;
	case 1: // Tilted glacial slab
		axisScale = vector3f(float(rng.Double(1.12, 1.36)), float(rng.Double(0.66, 0.82)), float(rng.Double(0.88, 1.08)));
		break;
	case 2: // Wedged pressure-ridge block
		axisScale = vector3f(float(rng.Double(1.06, 1.30)), float(rng.Double(0.82, 1.02)), float(rng.Double(0.82, 1.00)));
		break;
	case 3: // Jagged ice serac
		axisScale = vector3f(float(rng.Double(0.84, 1.02)), float(rng.Double(0.96, 1.24)), float(rng.Double(0.80, 1.00)));
		break;
	case 4: // Fractured ice cobble
		axisScale = vector3f(float(rng.Double(0.92, 1.12)), float(rng.Double(0.70, 0.86)), float(rng.Double(0.88, 1.06)));
		break;
	default: // Sharp ice shard
		axisScale = vector3f(float(rng.Double(1.14, 1.38)), float(rng.Double(0.70, 0.88)), float(rng.Double(0.74, 0.92)));
		break;
	}

	std::vector<PolyFace> faces = BuildCubePolyhedron(1.8);

	// Seated bottom + crisp upper/side cleavage facets
	ClipPolyhedronByPlane(faces, vector3d(rng.Double(-0.10, 0.10), -1.0, rng.Double(-0.10, 0.10)).Normalized(), rng.Double(0.38, 0.48));

	const int upperCount = 2 + int(rng.Int32(0, 1));
	for (int k = 0; k < upperCount; ++k) {
		const double ang = rng.Double(0.0, 2.0 * M_PI);
		const double tilt = rng.Double(0.16, 0.62);
		const vector3d n(std::cos(ang) * tilt, rng.Double(0.68, 0.98), std::sin(ang) * tilt);
		ClipPolyhedronByPlane(faces, n.Normalized(), rng.Double(0.48, 0.72));
	}

	const int sideCount = 5 + int(rng.Int32(0, 1));
	const double baseAng = rng.Double(0.0, 2.0 * M_PI);
	for (int k = 0; k < sideCount; ++k) {
		const double ang = baseAng + (double(k) / double(sideCount)) * 2.0 * M_PI + rng.Double(-0.30, 0.30);
		const vector3d n(std::cos(ang), rng.Double(-0.18, 0.36), std::sin(ang));
		ClipPolyhedronByPlane(faces, n.Normalized(), rng.Double(0.56, 0.88));
	}

	if (faces.size() < 4)
		faces = BuildCubePolyhedron(0.65);

	auto iceColorFn = [&](const vector3f &vp, const vector3f &fn) -> Color {
		const double dustMask = Clamp(
			Smoothstep(0.32, 0.78, double(fn.y)) * 0.65 + Smoothstep(-0.10, 0.38, noise(vector3d(vp) * 1.4 + dustOff)) * 0.65,
			0.0, 1.0);
		const uint8_t cr = uint8_t(Clamp(int(218.0 + 18.0 * dustMask), 185, 248));
		const uint8_t cg = uint8_t(Clamp(int(234.0 + 6.0 * dustMask), 198, 252));
		const uint8_t cb = uint8_t(Clamp(int(250.0 - 12.0 * dustMask), 210, 255));
		const uint8_t glossA = uint8_t(Clamp(int(std::round((1.0 - dustMask) * 255.0)), 20, 255));
		return Color(cr, cg, cb, glossA);
	};

	return EmitClippedPolyhedronMesh(r, faces, axisScale, dustOff, 0.0, 1.35f, withTangents, iceColorFn, outShadowHull);
}

vector3d SurfaceScatter::CubeMetersToUnit(int face, double uM, double vM) const
{
	const double su = uM * m_invPlanetRadius;
	const double sv = vM * m_invPlanetRadius;
	vector3d v;
	switch (face) {
	case 0: v = vector3d(1.0, su, sv); break;
	case 1: v = vector3d(-1.0, su, sv); break;
	case 2: v = vector3d(su, 1.0, sv); break;
	case 3: v = vector3d(su, -1.0, sv); break;
	case 4: v = vector3d(su, sv, 1.0); break;
	default: v = vector3d(su, sv, -1.0); break;
	}
	return v.Normalized();
}

SurfaceScatter::CachedCell *SurfaceScatter::GetOrBuildCell(int face, uint8_t tier, int64_t gx, int64_t gz, int &newCellsBuilt)
{
	const CellKey key{ gx, gz, uint8_t(face), tier };
	auto it = m_cellCache.find(key);
	if (it != m_cellCache.end()) {
		m_lruList.splice(m_lruList.begin(), m_lruList, it->second.lruIt);
		return &it->second;
	}

	if (newCellsBuilt >= MAX_NEW_CELLS_PER_FRAME)
		return nullptr;
	++newCellsBuilt;

	if (m_cellCache.size() >= MAX_CACHED_CELLS) {
		const CellKey &evictKey = m_lruList.back();
		m_cellCache.erase(evictKey);
		m_lruList.pop_back();
	}

	std::vector<RockInstance> rocks;
	const double cellSize = (tier == 2) ? CELL_MEGA : ((tier == 0) ? CELL_LARGE : CELL_SMALL);
	uint64_t state = HashCell(face, tier, gx, gz, m_baseSeed);

	const PlanetaryGeology *geo = (tier == 2 && m_planet && m_planet->GetBaseSphere() && m_planet->GetBaseSphere()->GetTerrain())
		? m_planet->GetBaseSphere()->GetTerrain()->GetPlanetaryGeology()
		: nullptr;
	if (tier == 2 && (!geo || geo->IsAsteroid())) {
		const vector3d cellCenterUnit = CubeMetersToUnit(face, (double(gx) + 0.5) * cellSize, (double(gz) + 0.5) * cellSize);
		const double cellCenterH = m_planet->GetTerrainHeight(cellCenterUnit);
		m_lruList.push_front(key);
		CachedCell entry;
		entry.lruIt = m_lruList.begin();
		entry.centerPosRotM = cellCenterUnit * (cellCenterH + 2.0);
		return &m_cellCache.emplace(key, std::move(entry)).first->second;
	}

	const int maxAttempts = (tier == 2) ? 3 : ((tier == 0) ? 7 : 8);
	rocks.reserve(size_t(maxAttempts));
	std::vector<const GeologicalFeature *> nearFeats;

	for (int i = 0; i < maxAttempts; ++i) {
		const double uOff = NextRand01(state);
		const double vOff = NextRand01(state);
		const double uM = (double(gx) + uOff) * cellSize;
		const double vM = (double(gz) + vOff) * cellSize;

		const vector3d unitDir = CubeMetersToUnit(face, uM, vM);

		// Fast-path Tier-2 pre-rejection before 5x GetTerrainHeight + GetTerrainColor
		MacroSample tier2Ms{};
		bool nearCraterMonolith = false;
		bool craterIce = false;
		if (tier == 2) {
			tier2Ms = geo->SampleMacro(unitDir);
			geo->GetFeaturesNear(unitDir, 0.08, nearFeats);
			for (const GeologicalFeature *f : nearFeats) {
				if ((f->kind == GeoFeatureKind::IMPACT_CRATER_MAJOR || f->kind == GeoFeatureKind::IMPACT_CRATER_MINERAL) &&
					(f->hasIceMonolith || f->freshness > 0.72f)) {
					const double ang = std::acos(Clamp(f->unitDir.Dot(unitDir), -1.0, 1.0));
					if (ang < f->angularRadiusRad * 0.38) {
						nearCraterMonolith = true;
						craterIce = f->hasIceMonolith || (m_icyness > 0.55);
						break;
					}
				}
			}
			if (!nearCraterMonolith && tier2Ms.hogback <= 0.26 && tier2Ms.slotCanyon <= 0.24 &&
				tier2Ms.volcanicAlt <= 0.32 && m_volcanicity <= 0.45) {
				continue;
			}
		}

		const double h0 = m_planet->GetTerrainHeight(unitDir);

		// Exclude submerged ocean beds
		if (m_hasOcean && h0 <= m_planetRadius + 2.0)
			continue;

		// Exclude low-elevation active lava basins on highly volcanic planets
		if (m_hasLava && h0 <= m_planetRadius + 18.0)
			continue;

		// Unbiased 4-point central-difference local tangent frame for terrain slope & chord-aware seating
		const vector3d refAxis = (std::abs(unitDir.y) < 0.92) ? vector3d(0.0, 1.0, 0.0) : vector3d(1.0, 0.0, 0.0);
		const vector3d east = refAxis.Cross(unitDir).Normalized();
		const vector3d north = unitDir.Cross(east).Normalized();

		const double epsM = (tier == 2) ? 18.0 : ((tier == 0) ? 4.0 : 1.8);
		const double epsRad = epsM * m_invPlanetRadius;
		const vector3d uE = (unitDir + east * epsRad).Normalized();
		const vector3d uN = (unitDir + north * epsRad).Normalized();

		const double hE = m_planet->GetTerrainHeight(uE);
		const double hN = m_planet->GetTerrainHeight(uN);
		const vector3d p0 = unitDir * h0;
		const vector3d pE = uE * hE;
		const vector3d pN = uN * hN;

		vector3d surfNormal;
		double hSeated = h0;
		if (tier == 1) {
			const double maxStep = std::max(std::abs(hE - h0), std::abs(hN - h0));
			if (maxStep > epsM * 1.45)
				continue;
			surfNormal = (pE - p0).Cross(pN - p0).NormalizedSafe();
			hSeated = std::min(h0, (h0 + hE + hN) * (1.0 / 3.0));
		} else {
			const vector3d uW = (unitDir - east * epsRad).Normalized();
			const vector3d uS = (unitDir - north * epsRad).Normalized();
			const double hW = m_planet->GetTerrainHeight(uW);
			const double hS = m_planet->GetTerrainHeight(uS);
			const double maxStep = std::max({ std::abs(hE - h0), std::abs(hW - h0), std::abs(hN - h0), std::abs(hS - h0) });
			if (maxStep > epsM * 1.45)
				continue;
			const vector3d pW = uW * hW;
			const vector3d pS = uS * hS;
			surfNormal = (pE - pW).Cross(pN - pS).NormalizedSafe();
			const double hAvg4 = 0.25 * (hE + hW + hN + hS);
			const double hMinAxis = 0.5 * (std::min(hE, hW) + std::min(hN, hS));
			hSeated = std::min(h0, 0.5 * (hAvg4 + hMinAxis));
		}
		if (surfNormal.Dot(unitDir) < 0.0)
			surfNormal = -surfNormal;

		const double cosSlope = Clamp(surfNormal.Dot(unitDir), 0.0, 1.0);
		const double slope = 1.0 - cosSlope;

		// Skip steep cliffs for loose scatter so boulders never jut sideways or hover
		const double maxAllowedSlope = (tier == 2) ? 0.65 : 0.42;
		if (slope > maxAllowedSlope)
			continue;

		// Sample local terrain biome color and evaluate exact GPU iceMask
		const double heightNorm = std::max(0.0, (h0 - m_planetRadius) * m_invPlanetRadius);
		const vector3d groundCol = m_planet->GetTerrainColor(unitDir, heightNorm, surfNormal);
		const double cMax = std::max({ groundCol.x, groundCol.y, groundCol.z });
		const double cMin = std::min({ groundCol.x, groundCol.y, groundCol.z });
		const double sat = (cMax > 0.001) ? (cMax - cMin) / cMax : 0.0;
		const double lum = groundCol.x * 0.2126 + groundCol.y * 0.7152 + groundCol.z * 0.0722;
		const double coolBias = Clamp((groundCol.z - groundCol.x) * 2.5 + 0.5, 0.0, 1.0);
		const double lumLo = MathUtil::mix(0.46, 0.28, m_iceWorldBias);
		const double lumHi = MathUtil::mix(0.76, 0.62, m_iceWorldBias);
		const double satHi = MathUtil::mix(0.36, 0.48, m_iceWorldBias);
		const double iceMask = Smoothstep(lumLo, lumHi, lum) * (1.0 - Smoothstep(0.16, satHi, sat)) * (0.80 + 0.20 * coolBias) * m_iceSupport;

		// Regional clumping + scree/talus affinity
		const double clump = noise(unitDir * 2200.0);
		bool isIceChunk = false;
		double spawnProb = 0.0;

		if (tier == 2) {
			const MacroSample &ms = tier2Ms;
			uint8_t archetype = 255;
			bool megaIce = false;
			double megaProb = 0.0;
			if (nearCraterMonolith) {
				archetype = MEGA_CRATER_MONOLITH;
				megaIce = craterIce;
				megaProb = 0.55;
			} else if (ms.hogback > 0.26) {
				archetype = MEGA_HOGBACK_SLAB;
				megaProb = Clamp(ms.hogback * 0.65, 0.15, 0.62);
			} else if (ms.slotCanyon > 0.24 && slope > 0.10) {
				archetype = MEGA_SLOT_CANYON_RIB;
				megaProb = Clamp(ms.slotCanyon * 0.60, 0.15, 0.55);
			} else if ((ms.volcanicAlt > 0.32 || m_volcanicity > 0.45) && slope > 0.14) {
				archetype = MEGA_BASALT_PILLAR_CLUSTER;
				megaProb = 0.38;
			}
			if (archetype == 255 || NextRand01(state) > megaProb)
				continue;

			RockInstance inst;
			inst.isMega = true;
			inst.variant = archetype;
			inst.isIce = megaIce;
			inst.sizeBucket = uint8_t(int(NextRand01(state) * double(NUM_MEGA_BUCKETS)) % NUM_MEGA_BUCKETS);
			inst.scale = kMegaBucketScales[inst.sizeBucket];
			inst.maxDist = 5200.0;
			inst.groundPosRotM = unitDir * hSeated;
			inst.unitDir = unitDir;
			inst.surfNormal = surfNormal;
			inst.slope = slope;
			inst.instanceId = SplitMix64(HashCell(face, tier, gx, gz, m_baseSeed) ^ uint64_t(i + 1));

			vector3d gEast, gNorth;
			PlanetaryGeology::GetTangentBasis(unitDir, gEast, gNorth);
			const vector3d dipDir = gEast * ms.dipEast + gNorth * ms.dipNorth;
			vector3d bX0 = (archetype == MEGA_HOGBACK_SLAB && dipDir.LengthSqr() > 1e-6)
				? unitDir.Cross(dipDir).Normalized()
				: ((std::abs(unitDir.y) < 0.92) ? vector3d(0.0, 1.0, 0.0) : vector3d(1.0, 0.0, 0.0)).Cross(unitDir).Normalized();
			const vector3d bZ0 = bX0.Cross(unitDir).Normalized();
			const double yawJitter = (archetype == MEGA_HOGBACK_SLAB) ? (NextRand01(state) - 0.5) * 0.35 : (NextRand01(state) * 2.0 * M_PI);
			inst.orient = matrix3x3d::FromVectors(bX0, unitDir, bZ0) * matrix3x3d::RotateY(yawJitter);

			const double gR = Clamp(groundCol.x, 0.06, 1.0) * 255.0;
			const double gG = Clamp(groundCol.y, 0.06, 1.0) * 255.0;
			const double gB = Clamp(groundCol.z, 0.06, 1.0) * 255.0;
			const double tone = 0.85 + 0.25 * NextRand01(state);
			inst.color = megaIce
				? Color(222, 236, 250, 255)
				: Color(uint8_t(Clamp(gR * tone, 55.0, 240.0)), uint8_t(Clamp(gG * tone, 55.0, 240.0)), uint8_t(Clamp(gB * tone, 55.0, 240.0)), 255);
			rocks.push_back(inst);
			continue;
		}

		if (iceMask >= 0.06) {
			// Flat/gently rolling ice sheets stay completely clean; only steep broken ice ridges get clustered glacial ice blocks
			if (slope < 0.12 || slope > 0.54 || clump <= 0.14)
				continue;
			isIceChunk = true;
			spawnProb = Clamp(0.16 + 0.34 * clump + (slope - 0.12) * 0.65, 0.08, 0.52);
		} else {
			// Rocky outcrops, dark highlands on icy worlds, barren/desert/volcanic/Earth-like terrain
			spawnProb = (tier == 0)
				? Clamp(0.28 + 0.38 * clump + (slope > 0.08 && slope < 0.45 ? 0.24 : 0.0), 0.10, 0.86)
				: Clamp(0.40 + 0.34 * clump + (slope > 0.06 ? 0.20 : 0.0), 0.18, 0.90);
		}

		if (NextRand01(state) > spawnProb)
			continue;

		RockInstance inst;
		const double uScale = NextRand01(state);
		if (tier == 0) {
			const bool megaOutcrop = !isIceChunk && (NextRand01(state) < 0.16);
			inst.scale = megaOutcrop ? (3.2 + 2.5 * std::pow(uScale, 1.4)) : (1.0 + 2.8 * std::pow(uScale, 1.6));
			inst.maxDist = megaOutcrop ? 650.0 : 360.0;
			inst.variant = uint8_t(NextRand01(state) * 4.0) % 4;
		} else {
			inst.scale = 0.22 + 0.58 * std::pow(uScale, 1.5);
			inst.maxDist = 115.0;
			inst.variant = uint8_t(4 + int(NextRand01(state) * 2.0) % 2);
		}

		inst.groundPosRotM = unitDir * hSeated;
		inst.unitDir = unitDir;
		inst.surfNormal = surfNormal;
		inst.slope = slope;
		inst.isIce = isIceChunk;

		// Align +Y to local terrain normal with slight radial blend & slope-damped yaw/tilt
		const vector3d upDir = (surfNormal * 0.88 + unitDir * 0.12).Normalized();
		const vector3d yawRef = (std::abs(upDir.y) < 0.92) ? vector3d(0.0, 1.0, 0.0) : vector3d(1.0, 0.0, 0.0);
		const vector3d bX0 = yawRef.Cross(upDir).Normalized();
		const vector3d bZ0 = bX0.Cross(upDir).Normalized();
		const double yaw = NextRand01(state) * 2.0 * M_PI;
		const double tiltDamp = 1.0 - Clamp(slope * 2.0, 0.0, 0.75);
		const double tilt = (NextRand01(state) - 0.5) * 0.14 * tiltDamp;
		const matrix3x3d localRot = matrix3x3d::RotateY(yaw) * matrix3x3d::RotateX(tilt);
		const matrix3x3d basis = matrix3x3d::FromVectors(bX0, upDir, bZ0);
		inst.orient = basis * localRot;

		// Biome mineral tinting (no forced icy blue wash on stone!)
		const double toneShift = 0.88 + 0.30 * NextRand01(state);
		if (isIceChunk) {
			const double iceLumMod = Clamp(lum * 1.15, 0.72, 1.05);
			const double rI = (220.0 + 24.0 * NextRand01(state)) * iceLumMod;
			const double gI = (230.0 + 18.0 * NextRand01(state)) * iceLumMod;
			const double bI = (238.0 + 17.0 * NextRand01(state)) * iceLumMod;
			inst.color = Color(
				uint8_t(Clamp(rI, 160.0, 250.0)),
				uint8_t(Clamp(gI, 170.0, 252.0)),
				uint8_t(Clamp(bI, 180.0, 255.0)),
				255);
		} else {
			const double gR = Clamp(groundCol.x, 0.04, 1.0) * 255.0;
			const double gG = Clamp(groundCol.y, 0.04, 1.0) * 255.0;
			const double gB = Clamp(groundCol.z, 0.04, 1.0) * 255.0;

			const double stoneR = 182.0;
			const double stoneG = 178.0;
			const double stoneB = 172.0;
			const double mineralVar = 1.0 + (NextRand01(state) - 0.5) * 0.16;

			double rC = MathUtil::mix(stoneR, gR, 0.72) * toneShift * mineralVar;
			double gC = MathUtil::mix(stoneG, gG, 0.72) * toneShift;
			double bC = MathUtil::mix(stoneB, gB, 0.72) * toneShift * (2.0 - mineralVar);

			if (m_volcanicity > 0.65) {
				const double basaltMix = (m_volcanicity - 0.65) / 0.35;
				rC = MathUtil::mix(rC, 78.0 * toneShift, basaltMix * 0.55);
				gC = MathUtil::mix(gC, 72.0 * toneShift, basaltMix * 0.55);
				bC = MathUtil::mix(bC, 70.0 * toneShift, basaltMix * 0.55);
			}

			inst.color = Color(
				uint8_t(Clamp(rC, 58.0, 244.0)),
				uint8_t(Clamp(gC, 58.0, 244.0)),
				uint8_t(Clamp(bC, 58.0, 244.0)),
				255);
		}

		rocks.push_back(inst);
	}

	const vector3d cellCenterUnit = CubeMetersToUnit(face, (double(gx) + 0.5) * cellSize, (double(gz) + 0.5) * cellSize);
	const double cellCenterH = m_planet->GetTerrainHeight(cellCenterUnit);

	m_lruList.push_front(key);
	CachedCell entry;
	entry.rocks = std::move(rocks);
	entry.lruIt = m_lruList.begin();
	entry.centerPosRotM = cellCenterUnit * (cellCenterH + 8.0);
	return &m_cellCache.emplace(key, std::move(entry)).first->second;
}

void SurfaceScatter::Render(Graphics::Renderer *r, const matrix4x4d &viewTran, const vector3d &camPos)
{
	PROFILE_SCOPED()
	if (!m_planet || !r)
		return;

	const int quality = Pi::config ? Clamp(Pi::config->Int("SurfaceScatterQuality", 3), 0, 4) : 3;
	if (quality <= 0)
		return;
	const int amount = Pi::config ? Clamp(Pi::config->Int("SurfaceScatterAmount", 2), 0, 4) : 2;
	const bool enhanced = r->IsEnhancedGraphicsEnabled();

	double distMult = 1.0;
	switch (quality) {
	case 1: distMult = 0.60; break;
	case 2: distMult = 0.85; break;
	case 4: distMult = 1.35; break;
	case 3:
	default: distMult = 1.00; break;
	}

	// -camPos * m_planetRadius is camera position in planet rotating frame (meters)
	const vector3d camRotM = (-camPos) * m_planetRadius;
	const double camLen = camRotM.Length();
	if (camLen < 1.0)
		return;

	const vector3d camUnit = camRotM / camLen;
	const double camTerrainRad = m_planet->GetTerrainHeight(camUnit);
	const double agl = camLen - camTerrainRad;
	if (agl > 5500.0 * distMult) {
		ClearActiveCollisionGeoms();
		return;
	}

	if (!m_rockMaterial || !m_iceMaterial || m_builtQuality != quality || m_builtEnhanced != enhanced)
		InitGraphics(r, quality, enhanced);

	// Collect ground starport positions once per frame to exclude landing pads from rocks
	std::vector<vector3d> portPositions;
	const FrameId planetFrameId = m_planet->GetFrame();
	if (Pi::game && Pi::game->GetSpace()) {
		for (const Body *b : Pi::game->GetSpace()->GetBodies()) {
			if (b->IsType(ObjectType::SPACESTATION) && b->GetFrame() == planetFrameId) {
				const SpaceStation *st = static_cast<const SpaceStation *>(b);
				if (st->IsGroundStation())
					portPositions.push_back(st->GetInterpPosition());
			}
		}
	}

	const matrix3x3d viewRotInvR = viewTran.GetOrient() * matrix3x3d::Scale(m_invPlanetRadius);

	// Day/night solar elevation, planet horizon occlusion, and overcast darkening
	float lightScale[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
	vector3d starDirRot(0.0, 1.0, 0.0);
	double sunElev = 1.0;
	Color4f primaryLightCol(1.0f, 1.0f, 1.0f, 1.0f);
	const uint32_t numLights = std::min<uint32_t>(r->GetNumLights(), 4);
	for (uint32_t li = 0; li < numLights; ++li) {
		const Graphics::Light &lt = r->GetLight(li);
		const vector3d lDirView = vector3d(lt.GetPosition()).NormalizedSafe();
		const vector3d lDirRot = (viewRotInvR.Transpose() * lDirView).NormalizedSafe();
		const double lElev = camUnit.Dot(lDirRot);
		lightScale[li] = float(Smoothstep(-0.025, 0.02, lElev));
		if (li == 0) {
			starDirRot = lDirRot;
			sunElev = lElev;
			primaryLightCol = lt.GetDiffuse().ToColor4f();
		}
	}
	const double dayFactor = (numLights > 0) ? Smoothstep(-0.08, 0.18, sunElev) : 1.0;
	const double gameTime = Pi::game ? Pi::game->GetTime() : 0.0;
	const WeatherState weather = m_planet->GetWeatherState(camRotM, gameTime);
	const double cloudAtten = weather.hasAtmosphere
		? Clamp(1.0 - weather.lowerCloudCover * 0.62 - weather.stormIntensity * 0.22, 0.22, 1.0)
		: 1.0;
	const double cloudDiffuse = weather.hasAtmosphere
		? Clamp(1.0 - weather.lowerCloudCover * 0.18 - weather.stormIntensity * 0.10, 0.72, 1.0)
		: 1.0;
	const float airlessBoost = (!m_hasAtmosphere && !weather.hasAtmosphere) ? 1.85f : 1.0f;
	for (uint32_t li = 0; li < numLights; ++li)
		lightScale[li] *= float(cloudAtten) * airlessBoost;

	// Planetary sky + ground hemisphere linear bounce (replaces space-environment purple band)
	float starR = SrgbToLinear(Clamp(primaryLightCol.r, 0.0f, 1.0f));
	float starG = SrgbToLinear(Clamp(primaryLightCol.g, 0.0f, 1.0f));
	float starB = SrgbToLinear(Clamp(primaryLightCol.b, 0.0f, 1.0f));
	const float lMax = std::max({ starR, starG, starB });
	const float lMin = std::min({ starR, starG, starB });
	const float lSat = (lMax > 0.001f) ? (lMax - lMin) / lMax : 0.0f;
	const float lLum = starR * 0.2126f + starG * 0.7152f + starB * 0.0722f;
	const float wb = float(Smoothstep(0.45, 0.88, double(lSat))) * 0.24f;
	starR = MathUtil::mix(starR, std::max(lLum, 0.12f), wb);
	starG = MathUtil::mix(starG, std::max(lLum, 0.12f), wb);
	starB = MathUtil::mix(starB, std::max(lLum, 0.12f), wb);

	Color4f surfaceEnv(0.0f, 0.0f, 0.0f, 1.0f);
	if (m_hasAtmosphere || weather.hasAtmosphere) {
		const Color4f atmC = m_atmosColor.ToColor4f();
		const Color4f dustC = m_dustColor.ToColor4f();
		const float skyR = MathUtil::mix(SrgbToLinear(dustC.r), SrgbToLinear(atmC.r), 0.55f);
		const float skyG = MathUtil::mix(SrgbToLinear(dustC.g), SrgbToLinear(atmC.g), 0.55f);
		const float skyB = MathUtil::mix(SrgbToLinear(dustC.b), SrgbToLinear(atmC.b), 0.55f);
		const float fill = float(0.14 * dayFactor * (0.50 + 0.50 * cloudAtten) + 0.010 * Smoothstep(-0.18, 0.02, sunElev));
		surfaceEnv.r = skyR * starR * fill;
		surfaceEnv.g = skyG * starG * fill;
		surfaceEnv.b = skyB * starB * fill;
	} else {
		const Color4f dustC = m_dustColor.ToColor4f();
		const float regR = MathUtil::mix(0.45f, SrgbToLinear(dustC.r), 0.55f);
		const float regG = MathUtil::mix(0.45f, SrgbToLinear(dustC.g), 0.55f);
		const float regB = MathUtil::mix(0.45f, SrgbToLinear(dustC.b), 0.55f);
		const float fill = float(0.065 * dayFactor) + 0.004f;
		surfaceEnv.r = regR * starR * fill;
		surfaceEnv.g = regG * starG * fill;
		surfaceEnv.b = regB * starB * fill;
	}

	// Dominant cube-sphere face for camera
	const double ax = std::abs(camUnit.x), ay = std::abs(camUnit.y), az = std::abs(camUnit.z);
	int face = 0;
	double su = 0.0, sv = 0.0;
	if (ax >= ay && ax >= az) {
		face = (camUnit.x >= 0.0) ? 0 : 1;
		su = camUnit.y / ax;
		sv = camUnit.z / ax;
	} else if (ay >= ax && ay >= az) {
		face = (camUnit.y >= 0.0) ? 2 : 3;
		su = camUnit.x / ay;
		sv = camUnit.z / ay;
	} else {
		face = (camUnit.z >= 0.0) ? 4 : 5;
		su = camUnit.x / az;
		sv = camUnit.y / az;
	}
	const double camUM = su * m_planetRadius;
	const double camVM = sv * m_planetRadius;

	int maxTotalRocks = 750;
	int range0 = 6, budget0 = 420;
	int range1 = 5, budget1 = 330;
	double keep0 = 0.72, keep1 = 0.75;
	switch (amount) {
	case 0: // Low
		maxTotalRocks = 160;
		range0 = 4; budget0 = 160; keep0 = 0.35;
		range1 = 0; budget1 = 0;   keep1 = 0.00;
		break;
	case 1: // Medium
		maxTotalRocks = 420;
		range0 = 5; budget0 = 260; keep0 = 0.55;
		range1 = 4; budget1 = 160; keep1 = 0.45;
		break;
	case 3: // Very High
		maxTotalRocks = 1050;
		range0 = 7; budget0 = 580; keep0 = 0.88;
		range1 = 6; budget1 = 470; keep1 = 0.88;
		break;
	case 4: // Extreme
		maxTotalRocks = MAX_VISIBLE_ROCKS;
		range0 = 8; budget0 = 780; keep0 = 1.00;
		range1 = 7; budget1 = 620; keep1 = 1.00;
		break;
	case 2: // High (default)
	default:
		break;
	}

	int rendered = 0;
	const double aglFade = Clamp(1.0 - (agl - 650.0 * distMult) / (500.0 * distMult), 0.0, 1.0);
	const double smallAglFade = Clamp(1.0 - (agl - 140.0 * distMult) / (140.0 * distMult), 0.0, 1.0);
	const double megaAglFade = 1.0 - Smoothstep(3800.0 * distMult, 5500.0 * distMult, agl);
	const int range2 = (quality >= 3) ? 14 : 10;
	const int budget2 = 160;
	const double maxFeatureRadiusM = std::max(m_planetRadius + 1.0, m_planet->GetMaxFeatureRadius());

	m_shadowVerts.Clear();
	for (auto &b : m_rockBuckets)
		b.clear();
	for (auto &b : m_iceBuckets)
		b.clear();
	for (auto &b : m_megaRockBuckets)
		b.clear();
	for (auto &b : m_megaIceBuckets)
		b.clear();

	struct MegaCollisionCandidate {
		const RockInstance *inst;
		vector3d posRotM;
		double dist;
	};
	std::vector<MegaCollisionCandidate> megaCollisionCandidates;
	++m_frameCounter;

	const uint8_t shR = weather.hasAtmosphere ? 5 : 0;
	const uint8_t shG = weather.hasAtmosphere ? 8 : 0;
	const uint8_t shB = weather.hasAtmosphere ? 14 : 0;

	auto emitHullPolygon = [&](
		const vector3f &originView,
		const vector3f &dirView,
		const vector3f &sideView,
		const vector2f *hull,
		int hullCount,
		float umbraFrac,
		float penumbraScale,
		const Color &cUmbra,
		const Color &cEdge) {
		if (hullCount < 3)
			return;
		vector2f centroid(0.0f, 0.0f);
		for (int k = 0; k < hullCount; ++k)
			centroid += hull[k];
		centroid *= (1.0f / float(hullCount));

		const vector3f cView = originView + dirView * centroid.x + sideView * centroid.y;
		for (int k = 0; k < hullCount; ++k) {
			const int kn = (k + 1 < hullCount) ? (k + 1) : 0;
			const vector2f d0 = hull[k] - centroid;
			const vector2f d1 = hull[kn] - centroid;
			const vector2f u0p = centroid + d0 * umbraFrac;
			const vector2f u1p = centroid + d1 * umbraFrac;
			const vector2f p0p = centroid + d0 * penumbraScale;
			const vector2f p1p = centroid + d1 * penumbraScale;

			const vector3f u0 = originView + dirView * u0p.x + sideView * u0p.y;
			const vector3f u1 = originView + dirView * u1p.x + sideView * u1p.y;
			const vector3f p0 = originView + dirView * p0p.x + sideView * p0p.y;
			const vector3f p1 = originView + dirView * p1p.x + sideView * p1p.y;

			m_shadowVerts.Add(cView, cUmbra);
			m_shadowVerts.Add(u0, cUmbra);
			m_shadowVerts.Add(u1, cUmbra);

			m_shadowVerts.Add(u0, cUmbra);
			m_shadowVerts.Add(p0, cEdge);
			m_shadowVerts.Add(p1, cEdge);

			m_shadowVerts.Add(u0, cUmbra);
			m_shadowVerts.Add(p1, cEdge);
			m_shadowVerts.Add(u1, cUmbra);
		}
	};

	int newCellsBuilt = 0;
	int rayVisUpdates = 0;
	auto renderTier = [&](uint8_t tier, double cellSize, int range, double tierFade, int budget, double keepProb) {
		if (tierFade <= 0.01 || rendered >= maxTotalRocks || budget <= 0 || keepProb <= 0.0)
			return;

		const int64_t cx = FloorCell(camUM, cellSize);
		const int64_t cz = FloorCell(camVM, cellSize);
		const double shadowMaxDist = (tier == 2) ? (1200.0 * distMult) : ((tier == 0) ? (320.0 * distMult) : 55.0);
		const double shadowMaxDistSq = shadowMaxDist * shadowMaxDist;
		const int64_t maxCellDistSq = int64_t(range) * int64_t(range);
		int tierCount = 0;

		for (const CellOffset &off : GetSortedCellOffsets(range)) {
			if (off.distSq > maxCellDistSq)
				break;
			const int64_t gx = cx + off.dx;
			const int64_t gz = cz + off.dz;
			CachedCell *cellPtr = GetOrBuildCell(face, tier, gx, gz, newCellsBuilt);
			if (!cellPtr)
				continue;
			CachedCell &cell = *cellPtr;
			const std::vector<RockInstance> &cellRocks = cell.rocks;
			if (cellRocks.empty())
				continue;

			// Per-cell terrain-ridge visibility (refreshed on gameTime/sunDir change for time-dilation safety)
			float cellSunVis = 1.0f;
			if (numLights == 0 || sunElev < -0.025) {
				cellSunVis = 0.0f;
			} else if (sunElev <= 0.35) {
				const bool stale = (std::abs(gameTime - cell.sunVisGameTime) > 1.0) ||
					(cell.sunVisStarDir.Dot(starDirRot) < 0.99998);
				if (stale && rayVisUpdates < 8) {
					++rayVisUpdates;
					cell.cachedSunVis = WeatherSystem::ComputeTerrainRayVisibility(
						cell.centerPosRotM, starDirRot, 1.0e11,
						m_planetRadius, maxFeatureRadiusM, 0.0045,
						[p = m_planet](const vector3d &u) { return p->GetTerrainHeight(u); });
					cell.sunVisGameTime = gameTime;
					cell.sunVisStarDir = starDirRot;
				}
				const float sunlitFloor = float(Smoothstep(0.05, 0.24, sunElev) * 0.78);
				cellSunVis = std::max(cell.cachedSunVis, sunlitFloor);
			}
			const double effDay = dayFactor * (0.35 + 0.65 * double(cellSunVis));

			for (size_t idx = 0; idx < cellRocks.size(); ++idx) {
				if (keepProb < 0.999) {
					const uint64_t gateHash = SplitMix64(
						uint64_t(gx) * 73856093ULL ^ uint64_t(gz) * 19349663ULL ^ (uint64_t(idx) << 8) ^ uint64_t(tier));
					if (double(gateHash & 0xFFFFu) * (1.0 / 65535.0) > keepProb)
						continue;
				}
				const RockInstance &inst = cellRocks[idx];
				// Exclude rocks within 650m of ground starport centers
				bool nearPort = false;
				for (const vector3d &pPos : portPositions) {
					if ((inst.groundPosRotM - pPos).LengthSqr() < (650.0 * 650.0)) {
						nearPort = true;
						break;
					}
				}
				if (nearPort)
					continue;

				const vector3d centerRelM = inst.groundPosRotM - camRotM;
				const double distSq = centerRelM.LengthSqr();
				const double effMaxDist = inst.maxDist * distMult;
				if (distSq > effMaxDist * effMaxDist)
					continue;

				const double dist = std::sqrt(distSq);
				const double fadeOut = inst.isMega
					? ((dist <= 3800.0) ? 1.0 : (1.0 - Smoothstep(3800.0, effMaxDist, dist)))
					: (1.0 - Smoothstep(effMaxDist * 0.68, effMaxDist, dist));
				const double s = inst.scale * fadeOut * tierFade;
				if (s <= 0.04)
					continue;

				// Anchor embedded base to live scale with slope-proportional sinkage along surface normal
				const double cosS = Clamp(1.0 - inst.slope, 0.0, 1.0);
				const double sinSlope = std::sqrt(std::max(0.0, 1.0 - cosS * cosS));
				const double sinkM = inst.isMega
					? (s * (0.24 + 0.42 * sinSlope))
					: (s * (0.12 + 0.30 * sinSlope));
				const vector3d posRotM = inst.groundPosRotM - inst.surfNormal * sinkM;
				if (inst.isMega && dist <= 3600.0) {
					megaCollisionCandidates.push_back({ &inst, posRotM, dist });
				}
				const vector3d posView = viewRotInvR * (posRotM - camRotM);
				if (posView.z > s * 2.0)
					continue;

				const double forwardDist = std::max(1.0, -posView.z);
				const double frustumThresh = forwardDist * 1.65 + s * 3.0;
				if (posView.x * posView.x + posView.y * posView.y > frustumThresh * frustumThresh)
					continue;

				const matrix3x3d m3 = viewRotInvR * inst.orient * matrix3x3d::Scale(s);
				const Color4f baseCol = inst.color.ToColor4f();

				RockInstanceGPU gpu;
				gpu.modelView = matrix4x4f::Identity;
				gpu.modelView[0] = float(m3[0]);
				gpu.modelView[1] = float(m3[3]);
				gpu.modelView[2] = float(m3[6]);
				gpu.modelView[4] = float(m3[1]);
				gpu.modelView[5] = float(m3[4]);
				gpu.modelView[6] = float(m3[7]);
				gpu.modelView[8] = float(m3[2]);
				gpu.modelView[9] = float(m3[5]);
				gpu.modelView[10] = float(m3[8]);
				gpu.modelView[12] = float(posView.x);
				gpu.modelView[13] = float(posView.y);
				gpu.modelView[14] = float(posView.z);
				gpu.diffuse = Color4f(
					Clamp(baseCol.r * float(cloudDiffuse), 0.0f, 1.0f),
					Clamp(baseCol.g * float(cloudDiffuse), 0.0f, 1.0f),
					Clamp(baseCol.b * float(cloudDiffuse), 0.0f, 1.0f),
					1.0f);
				gpu.emissive = Color4f(0.0f, 0.0f, 0.0f, cellSunVis);

				if (inst.isMega) {
					if (inst.isIce)
						m_megaIceBuckets[inst.variant].push_back(gpu);
					else
						m_megaRockBuckets[inst.variant].push_back(gpu);
				} else if (inst.isIce)
					m_iceBuckets[inst.variant].push_back(gpu);
				else
					m_rockBuckets[inst.variant].push_back(gpu);

				// Projected angular convex-hull shadow + tight contact AO skirt
				if (distSq < shadowMaxDistSq) {
					const double shFade = (1.0 - Smoothstep(shadowMaxDist * 0.65, shadowMaxDist, dist)) * fadeOut * tierFade;
					if (shFade > 0.02) {
						vector3d shDir = (inst.surfNormal * inst.surfNormal.Dot(starDirRot) - starDirRot).NormalizedSafe();
						if (shDir.LengthSqr() < 0.01)
							shDir = inst.orient.VectorX();
						const vector3d shSide = inst.surfNormal.Cross(shDir).NormalizedSafe();

						const std::vector<vector3f> &hullProxy = inst.isMega
							? m_megaShadowHulls[inst.variant]
							: (inst.isIce ? m_iceShadowHulls[inst.variant] : m_rockShadowHulls[inst.variant]);
						const int nPts = std::min<int>(int(hullProxy.size()), MAX_HULL_VERTS);

						double uArr[MAX_HULL_VERTS];
						double vArr[MAX_HULL_VERTS];
						double hArr[MAX_HULL_VERTS];

						const matrix3x3d scaledOrient = inst.orient * matrix3x3d::Scale(s);
						const vector3d sinkVec = inst.surfNormal * sinkM;

						double maxH = -1e30;
						double cU = 0.0, cV = 0.0, cH = 0.0;
						int aboveCount = 0;

						for (int k = 0; k < nPts; ++k) {
							const vector3d pRel = scaledOrient * vector3d(hullProxy[k]) - sinkVec;
							const double u = pRel.Dot(shDir);
							const double v = pRel.Dot(shSide);
							const double h = pRel.Dot(inst.surfNormal);
							uArr[k] = u;
							vArr[k] = v;
							hArr[k] = h;
							if (h > maxH)
								maxH = h;
							if (h > 0.0) {
								cU += u;
								cV += v;
								cH += h;
								++aboveCount;
							}
						}

						if (aboveCount > 0 && maxH > 0.03 * s) {
							const double invAbove = 1.0 / double(aboveCount);
							cU *= invAbove;
							cV *= invAbove;
							cH *= invAbove;

							const double zBias = Clamp(
								std::min(s * 0.035, 0.035) + inst.slope * std::min(s * 0.04, 0.06) + dist * 0.0010,
								0.008, 0.16);
							const vector3f shOriginView(viewRotInvR * (inst.groundPosRotM + inst.surfNormal * zBias - camRotM));
							const vector3f dirView(viewRotInvR * shDir);
							const vector3f sideView(viewRotInvR * shSide);

							vector2f basePts[MAX_HULL_VERTS];
							vector2f castPts[2 * MAX_HULL_VERTS];
							vector2f hullOut[2 * MAX_HULL_VERTS];

							const double localSunElev = inst.surfNormal.Dot(starDirRot);
							const bool emitCast = (numLights > 0 && cellSunVis > 0.04f && localSunElev > 0.025 && sunElev > 0.02);
							const double cotElev = emitCast
								? Clamp(std::sqrt(std::max(0.0, 1.0 - localSunElev * localSunElev)) / std::max(localSunElev, 0.24), 0.0, 2.0)
								: 0.0;

							int castN = 0;
							for (int k = 0; k < nPts; ++k) {
								if (hArr[k] >= 0.0) {
									basePts[k] = vector2f(float(uArr[k]), float(vArr[k]));
								} else {
									const double t = Clamp(-hArr[k] / std::max(cH - hArr[k], 1e-4), 0.0, 1.0);
									basePts[k] = vector2f(
										float(uArr[k] + (cU - uArr[k]) * t),
										float(vArr[k] + (cV - vArr[k]) * t));
								}
								if (emitCast) {
									castPts[castN++] = basePts[k];
								}
							}
							if (emitCast) {
								for (int k = 0; k < nPts; ++k) {
									if (hArr[k] > 0.0) {
										castPts[castN++] = vector2f(float(uArr[k] + hArr[k] * cotElev), float(vArr[k]));
									}
								}
							}

							// Tight contact AO skirt directly beneath the rock footprint
							if (dayFactor > 0.03) {
								const uint8_t aoAlpha = uint8_t(Clamp(52.0 * effDay * shFade, 0.0, 60.0));
								if (aoAlpha > 2) {
									const int aoCount = BuildConvexHull2D(basePts, nPts, hullOut);
									emitHullPolygon(
										shOriginView, dirView, sideView,
										hullOut, aoCount, 0.78f, 1.06f,
										Color(shR, shG, shB, aoAlpha), Color(shR, shG, shB, 0));
								}
							}

							// Directional cast shadow projected strictly away from the primary star
							if (emitCast && castN >= 3) {
								const double sunElevFade = Smoothstep(0.008, 0.07, localSunElev) * Smoothstep(0.0, 0.05, sunElev);
								const double overcastShadowAtten = Clamp(0.32 + 0.68 * cloudAtten, 0.32, 1.0);
								const double maxAlpha = weather.hasAtmosphere ? 118.0 : 148.0;
								const uint8_t castAlpha = uint8_t(Clamp(
									maxAlpha * sunElevFade * double(cellSunVis) * overcastShadowAtten * shFade,
									0.0, 150.0));
								if (castAlpha > 3) {
									const float umbraFrac = weather.hasAtmosphere
										? float(Clamp(0.80 - weather.lowerCloudCover * 0.22, 0.58, 0.80))
										: 0.84f;
									const int castCount = BuildConvexHull2D(castPts, castN, hullOut);
									emitHullPolygon(
										shOriginView, dirView, sideView,
										hullOut, castCount, umbraFrac, 1.04f,
										Color(shR, shG, shB, castAlpha), Color(shR, shG, shB, 0));
								}
							}
						}
					}
				}

				++rendered;
				++tierCount;
				if (rendered >= maxTotalRocks || tierCount >= budget)
					return;
			}
		}
	};

	renderTier(0, CELL_LARGE, range0, aglFade, budget0, keep0);
	renderTier(1, CELL_SMALL, range1, smallAglFade, budget1, keep1);
	renderTier(2, CELL_MEGA, range2, megaAglFade, budget2, 1.0);

	// Update close-range rotating-frame collision Geoms for Tier-2 mega-outcrops
	if (!Pi::game || !m_planet || !m_planet->GetFrame().valid() || agl > 4200.0) {
		ClearActiveCollisionGeoms();
	} else {
		Frame *pf = Frame::GetFrame(m_planet->GetFrame());
		FrameId rotId = (pf && pf->GetRotFrame().valid()) ? pf->GetRotFrame() : FrameId{};
		Frame *rf = rotId.valid() ? Frame::GetFrame(rotId) : nullptr;
		if (!rf) {
			ClearActiveCollisionGeoms();
		} else {
			if (m_registeredRotFrameId.valid() && m_registeredRotFrameId != rotId) {
				ClearActiveCollisionGeoms();
			}
			m_registeredRotFrameId = rotId;

			for (const MegaCollisionCandidate &cand : megaCollisionCandidates) {
				const RockInstance &inst = *cand.inst;
				auto it = m_activeMegaGeoms.find(inst.instanceId);
				if (it != m_activeMegaGeoms.end()) {
					it->second.lastSeenFrame = m_frameCounter;
				} else if (cand.dist <= 3200.0) {
					GeomTree *tree = m_megaGeomTrees[inst.variant][inst.sizeBucket].get();
					if (tree) {
						Geom *g = new Geom(tree, matrix4x4d(inst.orient), cand.posRotM, m_planet);
						rf->AddStaticGeom(g);
						m_activeMegaGeoms.emplace(inst.instanceId, ActiveMegaGeom{ g, m_frameCounter });
					}
				}
			}

			for (auto it = m_activeMegaGeoms.begin(); it != m_activeMegaGeoms.end();) {
				if (it->second.lastSeenFrame != m_frameCounter) {
					if (it->second.geom) {
						rf->RemoveStaticGeom(it->second.geom);
						delete it->second.geom;
					}
					it = m_activeMegaGeoms.erase(it);
				} else {
					++it;
				}
			}
		}
	}

	if (!m_shadowVerts.IsEmpty() && m_shadowMaterial) {
		r->SetTransform(matrix4x4f::Identity);
		r->DrawBuffer(&m_shadowVerts, m_shadowMaterial.get());
	}

	if (rendered > 0) {
		Graphics::BufferBinding<Graphics::VertexBuffer> ib = r->CreateTempVertexBuffer(uint32_t(rendered), sizeof(RockInstanceGPU));
		RockInstanceGPU *dst = ib.buffer->MapRange<RockInstanceGPU>(ib, Graphics::BUFFER_MAP_WRITE);
		uint32_t rockOffsets[NUM_VARIANTS] = {};
		uint32_t rockCounts[NUM_VARIANTS] = {};
		uint32_t iceOffsets[NUM_VARIANTS] = {};
		uint32_t iceCounts[NUM_VARIANTS] = {};
		uint32_t megaRockOffsets[NUM_MEGA_ARCHETYPES] = {};
		uint32_t megaRockCounts[NUM_MEGA_ARCHETYPES] = {};
		uint32_t megaIceOffsets[NUM_MEGA_ARCHETYPES] = {};
		uint32_t megaIceCounts[NUM_MEGA_ARCHETYPES] = {};
		uint32_t cursor = 0;

		if (dst) {
			for (int v = 0; v < NUM_VARIANTS; ++v) {
				const auto &bucket = m_rockBuckets[v];
				if (bucket.empty())
					continue;
				rockOffsets[v] = cursor;
				rockCounts[v] = uint32_t(bucket.size());
				std::copy(bucket.begin(), bucket.end(), dst + cursor);
				cursor += rockCounts[v];
			}
			for (int v = 0; v < NUM_VARIANTS; ++v) {
				const auto &bucket = m_iceBuckets[v];
				if (bucket.empty())
					continue;
				iceOffsets[v] = cursor;
				iceCounts[v] = uint32_t(bucket.size());
				std::copy(bucket.begin(), bucket.end(), dst + cursor);
				cursor += iceCounts[v];
			}
			for (int v = 0; v < NUM_MEGA_ARCHETYPES; ++v) {
				const auto &bucket = m_megaRockBuckets[v];
				if (bucket.empty())
					continue;
				megaRockOffsets[v] = cursor;
				megaRockCounts[v] = uint32_t(bucket.size());
				std::copy(bucket.begin(), bucket.end(), dst + cursor);
				cursor += megaRockCounts[v];
			}
			for (int v = 0; v < NUM_MEGA_ARCHETYPES; ++v) {
				const auto &bucket = m_megaIceBuckets[v];
				if (bucket.empty())
					continue;
				megaIceOffsets[v] = cursor;
				megaIceCounts[v] = uint32_t(bucket.size());
				std::copy(bucket.begin(), bucket.end(), dst + cursor);
				cursor += megaIceCounts[v];
			}
			ib.buffer->UnmapRange(false);
		}

		if (cursor > 0) {
			r->SetTransform(matrix4x4f::Identity);
			const Color4f lScale(lightScale[0], lightScale[1], lightScale[2], lightScale[3]);

			m_rockMaterial->SetPushConstant("rockLightScale"_hash, lScale);
			m_rockMaterial->SetPushConstant("surfaceEnv"_hash, surfaceEnv);
			for (int v = 0; v < NUM_VARIANTS; ++v) {
				if (rockCounts[v] == 0)
					continue;
				Graphics::BufferBinding<Graphics::VertexBuffer> slice{ ib.buffer, ib.offset + rockOffsets[v], rockCounts[v] };
				const Graphics::BufferBinding<Graphics::VertexBuffer> vtxBindings[2] = {
					{ m_rockMeshes[v]->GetVertexBuffer() },
					slice
				};
				Graphics::IndexBuffer *idxBuf = m_rockMeshes[v]->GetIndexBuffer();
				r->Draw({ vtxBindings, 2 }, idxBuf, m_rockMaterial.get(), idxBuf->GetIndexCount(), rockCounts[v]);
			}
			for (int v = 0; v < NUM_MEGA_ARCHETYPES; ++v) {
				if (megaRockCounts[v] == 0 || !m_megaMeshes[v])
					continue;
				Graphics::BufferBinding<Graphics::VertexBuffer> slice{ ib.buffer, ib.offset + megaRockOffsets[v], megaRockCounts[v] };
				const Graphics::BufferBinding<Graphics::VertexBuffer> vtxBindings[2] = {
					{ m_megaMeshes[v]->GetVertexBuffer() },
					slice
				};
				Graphics::IndexBuffer *idxBuf = m_megaMeshes[v]->GetIndexBuffer();
				r->Draw({ vtxBindings, 2 }, idxBuf, m_rockMaterial.get(), idxBuf->GetIndexCount(), megaRockCounts[v]);
			}

			m_iceMaterial->SetPushConstant("rockLightScale"_hash, lScale);
			m_iceMaterial->SetPushConstant("surfaceEnv"_hash, surfaceEnv);
			for (int v = 0; v < NUM_VARIANTS; ++v) {
				if (iceCounts[v] == 0)
					continue;
				Graphics::BufferBinding<Graphics::VertexBuffer> slice{ ib.buffer, ib.offset + iceOffsets[v], iceCounts[v] };
				const Graphics::BufferBinding<Graphics::VertexBuffer> vtxBindings[2] = {
					{ m_iceMeshes[v]->GetVertexBuffer() },
					slice
				};
				Graphics::IndexBuffer *idxBuf = m_iceMeshes[v]->GetIndexBuffer();
				r->Draw({ vtxBindings, 2 }, idxBuf, m_iceMaterial.get(), idxBuf->GetIndexCount(), iceCounts[v]);
			}
			for (int v = 0; v < NUM_MEGA_ARCHETYPES; ++v) {
				if (megaIceCounts[v] == 0 || !m_megaMeshes[v])
					continue;
				Graphics::BufferBinding<Graphics::VertexBuffer> slice{ ib.buffer, ib.offset + megaIceOffsets[v], megaIceCounts[v] };
				const Graphics::BufferBinding<Graphics::VertexBuffer> vtxBindings[2] = {
					{ m_megaMeshes[v]->GetVertexBuffer() },
					slice
				};
				Graphics::IndexBuffer *idxBuf = m_megaMeshes[v]->GetIndexBuffer();
				r->Draw({ vtxBindings, 2 }, idxBuf, m_iceMaterial.get(), idxBuf->GetIndexCount(), megaIceCounts[v]);
			}
		}
	}
}
