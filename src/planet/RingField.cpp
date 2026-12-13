// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "RingField.h"

#include "Body.h"
#include "CargoBody.h"
#include "Frame.h"
#include "Game.h"
#include "GameConfig.h"
#include "MathUtil.h"
#include "Pi.h"
#include "Planet.h"
#include "Player.h"
#include "Random.h"
#include "Sfx.h"
#include "Ship.h"
#include "Space.h"
#include "collider/CollisionContact.h"
#include "galaxy/Galaxy.h"
#include "galaxy/StarSystem.h"
#include "galaxy/SystemBody.h"
#include "graphics/Material.h"
#include "graphics/RenderState.h"
#include "graphics/Renderer.h"
#include "graphics/TextureBuilder.h"
#include "graphics/Types.h"
#include "graphics/VertexArray.h"
#include "graphics/VertexBuffer.h"
#include "lua/Lua.h"
#include "lua/LuaObject.h"
#include "lua/LuaUtils.h"
#include "perlin.h"
#include "profiler/Profiler.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace {

inline uint64_t SplitMix64(uint64_t x)
{
	x += 0x9E3779B97F4A7C15ULL;
	x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ULL;
	x = (x ^ (x >> 27)) * 0x94D049BB133111EBULL;
	return x ^ (x >> 31);
}

inline uint64_t HashCell(int64_t gx, int64_t gz, uint32_t seed, uint32_t salt)
{
	uint64_t h = SplitMix64(uint64_t(gx) ^ 0xA5A5A5A5A5A5A5A5ULL);
	h ^= SplitMix64(uint64_t(gz) + 0x5555555555555555ULL);
	h ^= SplitMix64((uint64_t(seed) << 32) | uint64_t(salt));
	return SplitMix64(h);
}

inline double NextRand01(uint64_t &state)
{
	state = SplitMix64(state);
	// Convert upper 53 bits to uniform double in [0, 1)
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

inline double PositiveFmod(double x, double m)
{
	const double r = std::fmod(x, m);
	return (r < 0.0) ? (r + m) : r;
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

bool RaySphereIntersect(const vector3d &start, const vector3d &dir, const vector3d &center, double radius, double maxLen, double &outT)
{
	const vector3d oc = start - center;
	const double b = oc.Dot(dir);
	const double c = oc.LengthSqr() - radius * radius;
	const double disc = b * b - c;
	if (disc < 0.0)
		return false;

	const double sqrtD = std::sqrt(disc);
	double t = -b - sqrtD;
	if (t < 0.0) {
		const double tExit = -b + sqrtD;
		if (tExit > 0.0)
			t = 0.001;
		else
			return false;
	}
	if (t > maxLen)
		return false;
	outT = t;
	return true;
}

struct IcoTri {
	int a, b, c;
};

} // namespace

size_t RingField::CellKeyHash::operator()(const CellKey &k) const noexcept
{
	uint64_t h = SplitMix64(uint64_t(k.gx));
	h ^= SplitMix64(uint64_t(k.gz) + 0x9E3779B97F4A7C15ULL);
	h ^= SplitMix64(uint64_t(k.tier));
	return size_t(SplitMix64(h));
}

RingField::RingField(Planet *planet) :
	m_planet(planet),
	m_planetRadius(1.0),
	m_axialTilt(0.0),
	m_axialRot(matrix3x3d::Identity),
	m_baseSeed(1),
	m_elapsedTime(0.0),
	m_dustVerts(Graphics::ATTRIB_POSITION | Graphics::ATTRIB_DIFFUSE),
	m_moteVerts(Graphics::ATTRIB_POSITION | Graphics::ATTRIB_DIFFUSE),
	m_headlightVerts(Graphics::ATTRIB_POSITION | Graphics::ATTRIB_DIFFUSE)
{
	const SystemBody *sbody = m_planet->GetSystemBody();
	if (sbody) {
		m_planetRadius = std::max(1.0, sbody->GetRadius());
		m_axialTilt = sbody->GetAxialTilt();
		m_axialRot = matrix3x3d::RotateX(m_axialTilt);
		m_baseSeed = sbody->GetSeed();
	}
}

RingField::~RingField() = default;

FrameId RingField::GetOrbitalFrameId() const
{
	const FrameId planetFrameId = m_planet->GetFrame();
	const Frame *pf = Frame::GetFrame(planetFrameId);
	return pf ? pf->GetNonRotFrame() : planetFrameId;
}

void RingField::InitGraphics(Graphics::Renderer *r, int quality, bool enhanced)
{
	const int subdivs = (quality >= 2) ? 2 : 1;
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
		m_rockMeshes[i] = BuildRockMesh(r, m_baseSeed + uint32_t(i) * 7919U + 131U, i, subdivs, useNormalMap);
		m_iceMeshes[i] = BuildIceMesh(r, m_baseSeed + uint32_t(i) * 104729U + 4099U, subdivs, useNormalMap);
	}
	Graphics::VertexFormatDesc vtxFormat = m_rockMeshes[0]->GetFormat();
	size_t ai = vtxFormat.GetNumAttribs();
	vtxFormat.attribs[ai++] = { Graphics::ATTRIB_FORMAT_MAT4x4, 6, 1, uint16_t(offsetof(RockInstanceGPU, modelView)) };
	vtxFormat.attribs[ai++] = { Graphics::ATTRIB_FORMAT_FLOAT4, 10, 1, uint16_t(offsetof(RockInstanceGPU, diffuse)) };
	vtxFormat.attribs[ai++] = { Graphics::ATTRIB_FORMAT_FLOAT4, 11, 1, uint16_t(offsetof(RockInstanceGPU, emissive)) };
	vtxFormat.bindings[1] = { sizeof(RockInstanceGPU), true, Graphics::ATTRIB_RATE_INSTANCE };

	m_rockMaterial.reset(r->CreateMaterial("rock_instanced", rockDesc, rockRsd, vtxFormat));
	m_rockMaterial->diffuse = Color::WHITE;
	m_rockMaterial->specular = Color(22, 22, 24, 255);
	m_rockMaterial->shininess = 6.0f;
	m_rockMaterial->SetPushConstant("rockLightScale"_hash, Color4f(1.0f, 1.0f, 1.0f, 1.0f));
	if (useNormalMap) {
		m_rockMaterial->SetTexture("diffuse"_hash,
			Graphics::TextureBuilder::Model("textures/rock_diffuse.png").GetOrCreateTexture(r, "model"));
		m_rockMaterial->SetTexture("normal"_hash,
			Graphics::TextureBuilder::Normal("textures/rock_normal.png").GetOrCreateTexture(r, "model"));
	}

	m_iceMaterial.reset(r->CreateMaterial("rock_instanced", rockDesc, rockRsd, vtxFormat));
	m_iceMaterial->diffuse = Color::WHITE;
	m_iceMaterial->specular = Color(215, 236, 255, 255);
	m_iceMaterial->shininess = 112.0f;
	m_iceMaterial->SetPushConstant("rockLightScale"_hash, Color4f(1.0f, 1.0f, 1.0f, 1.0f));
	if (useNormalMap) {
		m_iceMaterial->SetTexture("diffuse"_hash,
			Graphics::TextureBuilder::Model("textures/ice_diffuse.png").GetOrCreateTexture(r, "model"));
		m_iceMaterial->SetTexture("normal"_hash,
			Graphics::TextureBuilder::Normal("textures/ice_normal.png").GetOrCreateTexture(r, "model"));
	}
	m_builtQuality = quality;
	m_builtEnhanced = enhanced;

	if (!m_dustMaterial) {
		Graphics::MaterialDescriptor dustDesc;
		Graphics::RenderStateDesc dustRsd;
		dustRsd.blendMode = Graphics::BLEND_ALPHA;
		dustRsd.depthWrite = false;
		dustRsd.cullMode = Graphics::CULL_NONE;
		dustRsd.primitiveType = Graphics::TRIANGLES;

		auto dustVfmt = Graphics::VertexFormatDesc::FromAttribSet(Graphics::ATTRIB_POSITION | Graphics::ATTRIB_DIFFUSE);
		m_dustMaterial.reset(r->CreateMaterial("vtxColor", dustDesc, dustRsd, dustVfmt));
	}

	if (!m_headlightDustMaterial) {
		Graphics::MaterialDescriptor hlDesc;
		Graphics::RenderStateDesc hlRsd;
		hlRsd.blendMode = Graphics::BLEND_ALPHA_ONE;
		hlRsd.depthTest = true;
		hlRsd.depthWrite = false;
		hlRsd.cullMode = Graphics::CULL_NONE;
		hlRsd.primitiveType = Graphics::TRIANGLES;

		auto hlVfmt = Graphics::VertexFormatDesc::FromAttribSet(Graphics::ATTRIB_POSITION | Graphics::ATTRIB_DIFFUSE);
		m_headlightDustMaterial.reset(r->CreateMaterial("vtxColor", hlDesc, hlRsd, hlVfmt));
	}
}

std::unique_ptr<Graphics::MeshObject> RingField::BuildRockMesh(Graphics::Renderer *r, uint32_t seed, int variantIdx, int subdivs, bool withTangents) const
{
	Random rng(seed);
	const float phi = (1.0f + std::sqrt(5.0f)) * 0.5f;

	std::vector<vector3f> verts = {
		vector3f(-1, phi, 0).Normalized(), vector3f(1, phi, 0).Normalized(),
		vector3f(-1, -phi, 0).Normalized(), vector3f(1, -phi, 0).Normalized(),
		vector3f(0, -1, phi).Normalized(), vector3f(0, 1, phi).Normalized(),
		vector3f(0, -1, -phi).Normalized(), vector3f(0, 1, -phi).Normalized(),
		vector3f(phi, 0, -1).Normalized(), vector3f(phi, 0, 1).Normalized(),
		vector3f(-phi, 0, -1).Normalized(), vector3f(-phi, 0, 1).Normalized()
	};

	std::vector<IcoTri> tris = {
		{ 0, 11, 5 }, { 0, 5, 1 }, { 0, 1, 7 }, { 0, 7, 10 }, { 0, 10, 11 },
		{ 1, 5, 9 }, { 5, 11, 4 }, { 11, 10, 2 }, { 10, 7, 6 }, { 7, 1, 8 },
		{ 3, 9, 4 }, { 3, 4, 2 }, { 3, 2, 6 }, { 3, 6, 8 }, { 3, 8, 9 },
		{ 4, 9, 5 }, { 2, 4, 11 }, { 6, 2, 10 }, { 8, 6, 7 }, { 9, 8, 1 }
	};

	auto midpoint = [&](int i1, int i2, std::unordered_map<uint64_t, int> &cache) -> int {
		const uint32_t lo = std::min(i1, i2);
		const uint32_t hi = std::max(i1, i2);
		const uint64_t key = (uint64_t(lo) << 32) | hi;
		auto it = cache.find(key);
		if (it != cache.end())
			return it->second;
		vector3f mid = (verts[i1] + verts[i2]).Normalized();
		int idx = int(verts.size());
		verts.push_back(mid);
		cache.emplace(key, idx);
		return idx;
	};

	for (int s = 0; s < subdivs; ++s) {
		std::unordered_map<uint64_t, int> cache;
		std::vector<IcoTri> nextTris;
		nextTris.reserve(tris.size() * 4);
		for (const IcoTri &t : tris) {
			int ab = midpoint(t.a, t.b, cache);
			int bc = midpoint(t.b, t.c, cache);
			int ca = midpoint(t.c, t.a, cache);
			nextTris.push_back({ t.a, ab, ca });
			nextTris.push_back({ t.b, bc, ab });
			nextTris.push_back({ t.c, ca, bc });
			nextTris.push_back({ ab, bc, ca });
		}
		tris.swap(nextTris);
	}

	const vector3d noiseOff(rng.Double(0.0, 256.0), rng.Double(0.0, 256.0), rng.Double(0.0, 256.0));
	// Eroded, rounded boulder silhouettes (including ball-shaped cobbles, smooth ovoids, and rounded oblongs)
	vector3f axisScale;
	const int shapeRoll = variantIdx % 8;
	if (shapeRoll < 4) {
		axisScale = vector3f(float(rng.Double(0.90, 1.12)), float(rng.Double(0.86, 1.06)), float(rng.Double(0.88, 1.10)));
	} else if (shapeRoll < 6) {
		axisScale = vector3f(float(rng.Double(1.12, 1.34)), float(rng.Double(0.78, 0.96)), float(rng.Double(0.86, 1.06)));
	} else {
		axisScale = vector3f(float(rng.Double(1.30, 1.48)), float(rng.Double(0.72, 0.88)), float(rng.Double(0.80, 0.96)));
	}

	std::array<vector3d, 3> craterDirs;
	for (int c = 0; c < 3; ++c) {
		craterDirs[c] = vector3d(rng.Double(-1.0, 1.0), rng.Double(-1.0, 1.0), rng.Double(-1.0, 1.0)).NormalizedSafe();
	}

	std::vector<uint8_t> vertShade(verts.size());
	for (size_t i = 0; i < verts.size(); ++i) {
		const vector3d dir = vector3d(verts[i]);
		const vector3d p = dir * 1.1 + noiseOff;
		double disp = 1.0 + 0.14 * noise(p) + 0.045 * noise(p * 1.8);
		for (int c = 0; c < 3; ++c) {
			const double ang = std::acos(Clamp(dir.Dot(craterDirs[c]), -1.0, 1.0));
			const double u = ang / 0.38;
			if (u < 1.0) {
				disp -= 0.11 * std::pow(1.0 - u * u, 1.5);
			}
		}
		vector3f sculpted(
			verts[i].x * axisScale.x * float(disp),
			verts[i].y * axisScale.y * float(disp),
			verts[i].z * axisScale.z * float(disp));
		verts[i] = sculpted;

		const int shade = Clamp(int(210.0 + 38.0 * noise(p * 1.4)), 145, 255);
		vertShade[i] = uint8_t(shade);
	}

	std::vector<vector3f> smoothNorms(verts.size(), vector3f(0.0f));
	for (const IcoTri &t : tris) {
		const vector3f faceN = (verts[t.b] - verts[t.a]).Cross(verts[t.c] - verts[t.a]);
		smoothNorms[t.a] += faceN;
		smoothNorms[t.b] += faceN;
		smoothNorms[t.c] += faceN;
	}
	for (vector3f &n : smoothNorms)
		n = n.NormalizedSafe();

	const Graphics::AttributeSet attribs = withTangents
		? (Graphics::ATTRIB_POSITION | Graphics::ATTRIB_NORMAL | Graphics::ATTRIB_DIFFUSE | Graphics::ATTRIB_UV0 | Graphics::ATTRIB_TANGENT)
		: (Graphics::ATTRIB_POSITION | Graphics::ATTRIB_NORMAL | Graphics::ATTRIB_DIFFUSE);
	Graphics::VertexArray va(attribs);

	auto projectTriUV = [](const vector3f &v, int domAxis) -> vector2f {
		constexpr float UV_SCALE = 1.6f;
		if (domAxis == 0)
			return vector2f(v.z, v.y) * UV_SCALE;
		if (domAxis == 1)
			return vector2f(v.x, v.z) * UV_SCALE;
		return vector2f(v.x, v.y) * UV_SCALE;
	};

	std::vector<uint16_t> indices;
	indices.reserve(tris.size() * 3);

	if (withTangents) {
		std::vector<int> vertMap(verts.size() * 3, -1);
		for (const IcoTri &t : tris) {
			const vector3f &v0 = verts[t.a];
			const vector3f &v1 = verts[t.b];
			const vector3f &v2 = verts[t.c];
			const vector3f faceNormal = (v1 - v0).Cross(v2 - v0).NormalizedSafe();

			const float ax = std::abs(faceNormal.x), ay = std::abs(faceNormal.y), az = std::abs(faceNormal.z);
			int domAxis = 2;
			vector3f tAxis(1.0f, 0.0f, 0.0f);
			if (ax >= ay && ax >= az) {
				domAxis = 0;
				tAxis = vector3f(0.0f, 0.0f, 1.0f);
			} else if (ay >= ax && ay >= az) {
				domAxis = 1;
				tAxis = vector3f(1.0f, 0.0f, 0.0f);
			}

			const int triVerts[3] = { t.a, t.b, t.c };
			for (int k = 0; k < 3; ++k) {
				const int vIdx = triVerts[k];
				int &mapped = vertMap[size_t(vIdx) * 3 + size_t(domAxis)];
				if (mapped < 0) {
					vector3f tang = (tAxis - smoothNorms[vIdx] * smoothNorms[vIdx].Dot(tAxis)).NormalizedSafe();
					if (tang.LengthSqr() < 0.01f)
						tang = vector3f(0.0f, 1.0f, 0.0f);
					mapped = int(va.GetNumVerts());
					const Color c(vertShade[vIdx], vertShade[vIdx], vertShade[vIdx], 255);
					va.Add(verts[vIdx], c, smoothNorms[vIdx], projectTriUV(verts[vIdx], domAxis), tang);
				}
				indices.push_back(uint16_t(mapped));
			}
		}
	} else {
		for (size_t i = 0; i < verts.size(); ++i) {
			const Color c(vertShade[i], vertShade[i], vertShade[i], 255);
			va.Add(verts[i], c, smoothNorms[i]);
		}
		for (const IcoTri &t : tris) {
			indices.push_back(uint16_t(t.a));
			indices.push_back(uint16_t(t.b));
			indices.push_back(uint16_t(t.c));
		}
	}

	Graphics::IndexBuffer *idxBuf = r->CreateIndexBuffer(Uint32(indices.size()), Graphics::BUFFER_USAGE_STATIC, Graphics::INDEX_BUFFER_16BIT);
	Uint16 *idxPtr = idxBuf->Map16(Graphics::BUFFER_MAP_WRITE);
	std::copy(indices.begin(), indices.end(), idxPtr);
	idxBuf->Unmap();

	return std::unique_ptr<Graphics::MeshObject>(r->CreateMeshObjectFromArray(&va, idxBuf));
}

std::unique_ptr<Graphics::MeshObject> RingField::BuildIceMesh(Graphics::Renderer *r, uint32_t seed, int subdivs, bool withTangents) const
{
	Random rng(seed);
	const float phi = (1.0f + std::sqrt(5.0f)) * 0.5f;

	std::vector<vector3f> verts = {
		vector3f(-1, phi, 0).Normalized(), vector3f(1, phi, 0).Normalized(),
		vector3f(-1, -phi, 0).Normalized(), vector3f(1, -phi, 0).Normalized(),
		vector3f(0, -1, phi).Normalized(), vector3f(0, 1, phi).Normalized(),
		vector3f(0, -1, -phi).Normalized(), vector3f(0, 1, -phi).Normalized(),
		vector3f(phi, 0, -1).Normalized(), vector3f(phi, 0, 1).Normalized(),
		vector3f(-phi, 0, -1).Normalized(), vector3f(-phi, 0, 1).Normalized()
	};

	std::vector<IcoTri> tris = {
		{ 0, 11, 5 }, { 0, 5, 1 }, { 0, 1, 7 }, { 0, 7, 10 }, { 0, 10, 11 },
		{ 1, 5, 9 }, { 5, 11, 4 }, { 11, 10, 2 }, { 10, 7, 6 }, { 7, 1, 8 },
		{ 3, 9, 4 }, { 3, 4, 2 }, { 3, 2, 6 }, { 3, 6, 8 }, { 3, 8, 9 },
		{ 4, 9, 5 }, { 2, 4, 11 }, { 6, 2, 10 }, { 8, 6, 7 }, { 9, 8, 1 }
	};

	auto midpoint = [&](int i1, int i2, std::unordered_map<uint64_t, int> &cache) -> int {
		const uint32_t lo = std::min(i1, i2);
		const uint32_t hi = std::max(i1, i2);
		const uint64_t key = (uint64_t(lo) << 32) | hi;
		auto it = cache.find(key);
		if (it != cache.end())
			return it->second;
		vector3f mid = (verts[i1] + verts[i2]).Normalized();
		int idx = int(verts.size());
		verts.push_back(mid);
		cache.emplace(key, idx);
		return idx;
	};

	for (int s = 0; s < subdivs; ++s) {
		std::unordered_map<uint64_t, int> cache;
		std::vector<IcoTri> nextTris;
		nextTris.reserve(tris.size() * 4);
		for (const IcoTri &t : tris) {
			int ab = midpoint(t.a, t.b, cache);
			int bc = midpoint(t.b, t.c, cache);
			int ca = midpoint(t.c, t.a, cache);
			nextTris.push_back({ t.a, ab, ca });
			nextTris.push_back({ t.b, bc, ab });
			nextTris.push_back({ t.c, ca, bc });
			nextTris.push_back({ ab, bc, ca });
		}
		tris.swap(nextTris);
	}

	const vector3d dustOff(rng.Double(0.0, 256.0), rng.Double(0.0, 256.0), rng.Double(0.0, 256.0));
	const vector3f axisScale(
		float(rng.Double(0.84, 1.24)),
		float(rng.Double(0.76, 1.14)),
		float(rng.Double(0.84, 1.22)));

	struct CleavePlane {
		vector3d n;
		double d;
	};
	std::array<CleavePlane, 12> planes;
	for (size_t k = 0; k < planes.size(); ++k) {
		planes[k].n = vector3d(rng.Double(-1.0, 1.0), rng.Double(-1.0, 1.0), rng.Double(-1.0, 1.0)).NormalizedSafe();
		planes[k].d = rng.Double(0.74, 0.96);
	}

	auto smoothstep = [](double e0, double e1, double x) {
		const double t = Clamp((x - e0) / (e1 - e0), 0.0, 1.0);
		return t * t * (3.0 - 2.0 * t);
	};

	std::vector<double> dustMasks(verts.size(), 0.0);
	std::vector<Color> vertCol(verts.size());
	for (size_t i = 0; i < verts.size(); ++i) {
		const vector3d dir = vector3d(verts[i]);
		double rFaceted = 1.25;
		for (const CleavePlane &pl : planes) {
			const double nd = dir.Dot(pl.n);
			if (nd > 0.12)
				rFaceted = std::min(rFaceted, pl.d / nd);
		}
		rFaceted = Clamp(rFaceted, 0.65, 1.18);

		const double rRoundedDusty = 0.92 + 0.10 * noise(dir * 1.15 + dustOff);
		const double dustMask = smoothstep(-0.12, 0.35, noise(dir * 1.05 + dustOff));
		dustMasks[i] = dustMask;

		const double disp = rFaceted * (1.0 - dustMask) + rRoundedDusty * dustMask;
		verts[i] = vector3f(
			verts[i].x * axisScale.x * float(disp),
			verts[i].y * axisScale.y * float(disp),
			verts[i].z * axisScale.z * float(disp));

		const uint8_t cr = uint8_t(Clamp(int(222.0 + 14.0 * dustMask), 185, 250));
		const uint8_t cg = uint8_t(Clamp(int(236.0 + 4.0 * dustMask), 195, 252));
		const uint8_t cb = uint8_t(Clamp(int(250.0 - 14.0 * dustMask), 205, 255));
		const uint8_t glossA = uint8_t(Clamp(int(std::round((1.0 - dustMask) * 255.0)), 18, 255));
		vertCol[i] = Color(cr, cg, cb, glossA);
	}

	std::vector<vector3f> smoothNorms(verts.size(), vector3f(0.0f));
	for (const IcoTri &t : tris) {
		const vector3f faceN = (verts[t.b] - verts[t.a]).Cross(verts[t.c] - verts[t.a]);
		smoothNorms[t.a] += faceN;
		smoothNorms[t.b] += faceN;
		smoothNorms[t.c] += faceN;
	}
	for (vector3f &n : smoothNorms)
		n = n.NormalizedSafe();

	const Graphics::AttributeSet attribs = withTangents
		? (Graphics::ATTRIB_POSITION | Graphics::ATTRIB_NORMAL | Graphics::ATTRIB_DIFFUSE | Graphics::ATTRIB_UV0 | Graphics::ATTRIB_TANGENT)
		: (Graphics::ATTRIB_POSITION | Graphics::ATTRIB_NORMAL | Graphics::ATTRIB_DIFFUSE);
	Graphics::VertexArray va(attribs);

	auto projectTriUV = [](const vector3f &v, int domAxis) -> vector2f {
		constexpr float UV_SCALE = 1.6f;
		if (domAxis == 0)
			return vector2f(v.z, v.y) * UV_SCALE;
		if (domAxis == 1)
			return vector2f(v.x, v.z) * UV_SCALE;
		return vector2f(v.x, v.y) * UV_SCALE;
	};

	std::vector<uint16_t> indices;
	indices.reserve(tris.size() * 3);

	for (const IcoTri &t : tris) {
		const vector3f &v0 = verts[t.a];
		const vector3f &v1 = verts[t.b];
		const vector3f &v2 = verts[t.c];
		const vector3f faceNormal = (v1 - v0).Cross(v2 - v0).NormalizedSafe();

		const float ax = std::abs(faceNormal.x), ay = std::abs(faceNormal.y), az = std::abs(faceNormal.z);
		int domAxis = 2;
		vector3f tAxis(1.0f, 0.0f, 0.0f);
		if (ax >= ay && ax >= az) {
			domAxis = 0;
			tAxis = vector3f(0.0f, 0.0f, 1.0f);
		} else if (ay >= ax && ay >= az) {
			domAxis = 1;
			tAxis = vector3f(1.0f, 0.0f, 0.0f);
		}

		const int triVerts[3] = { t.a, t.b, t.c };
		for (int k = 0; k < 3; ++k) {
			const int vIdx = triVerts[k];
			const double dm = dustMasks[vIdx];
			const float faceWeight = (dm < 0.45) ? float(1.0 - dm * 1.4) : 0.0f;
			const vector3f nrm = (faceNormal * faceWeight + smoothNorms[vIdx] * (1.0f - faceWeight)).NormalizedSafe();
			const uint16_t mapped = uint16_t(va.GetNumVerts());
			if (withTangents) {
				vector3f tang = (tAxis - nrm * nrm.Dot(tAxis)).NormalizedSafe();
				if (tang.LengthSqr() < 0.01f)
					tang = vector3f(0.0f, 1.0f, 0.0f);
				va.Add(verts[vIdx], vertCol[vIdx], nrm, projectTriUV(verts[vIdx], domAxis), tang);
			} else {
				va.Add(verts[vIdx], vertCol[vIdx], nrm);
			}
			indices.push_back(mapped);
		}
	}

	Graphics::IndexBuffer *idxBuf = r->CreateIndexBuffer(Uint32(indices.size()), Graphics::BUFFER_USAGE_STATIC, Graphics::INDEX_BUFFER_16BIT);
	Uint16 *idxPtr = idxBuf->Map16(Graphics::BUFFER_MAP_WRITE);
	std::copy(indices.begin(), indices.end(), idxPtr);
	idxBuf->Unmap();

	return std::unique_ptr<Graphics::MeshObject>(r->CreateMeshObjectFromArray(&va, idxBuf));
}

Color RingField::ComputeRockColor(const RingBand &band, uint64_t seed) const
{
	uint64_t s = seed;
	const double tone = NextRand01(s);
	const double tint = NextRand01(s);

	const Color bc = band.baseColor;
	double r = bc.r;
	double g = bc.g;
	double b = bc.b;

	switch (band.composition) {
	case RingComposition::ICE_WATER:
		// Frosty icy blues and bright snow-white chunks
		r = 0.72 * r + 0.28 * (195.0 + 55.0 * tone);
		g = 0.72 * g + 0.28 * (210.0 + 42.0 * tone);
		b = 0.72 * b + 0.28 * (225.0 + 30.0 * tone);
		break;
	case RingComposition::ICE_AMMONIA_METHANE:
		r = 0.75 * r + 0.25 * (135.0 + 60.0 * tone);
		g = 0.75 * g + 0.25 * (145.0 + 55.0 * tone);
		b = 0.75 * b + 0.25 * (175.0 + 60.0 * tone);
		break;
	case RingComposition::ROCKY_SILICATE:
		r = 0.65 * r + 0.35 * (118.0 + 72.0 * tone);
		g = 0.65 * g + 0.35 * (104.0 + 65.0 * tone);
		b = 0.65 * b + 0.35 * (92.0 + 55.0 * tone);
		break;
	case RingComposition::METAL_RICH:
		r = 0.62 * r + 0.38 * (132.0 + 75.0 * tone);
		g = 0.62 * g + 0.38 * (136.0 + 75.0 * tone);
		b = 0.62 * b + 0.38 * (148.0 + 78.0 * tone);
		break;
	case RingComposition::METALLIC_PRECIOUS:
		if (tint > 0.65) {
			// Golden / platinum vein sheen
			r = 0.55 * r + 0.45 * (205.0 + 45.0 * tone);
			g = 0.55 * g + 0.45 * (182.0 + 48.0 * tone);
			b = 0.55 * b + 0.45 * (128.0 + 52.0 * tone);
		} else {
			r = 0.60 * r + 0.40 * (162.0 + 68.0 * tone);
			g = 0.60 * g + 0.40 * (168.0 + 68.0 * tone);
			b = 0.60 * b + 0.40 * (182.0 + 66.0 * tone);
		}
		break;
	}

	return Color(
		uint8_t(Clamp(int(r), 45, 255)),
		uint8_t(Clamp(int(g), 45, 255)),
		uint8_t(Clamp(int(b), 45, 255)),
		255);
}

void RingField::GatherCellRocks(int64_t gx, int64_t gz, double cellSize, RockTier tier, std::vector<RockInstance> &out) const
{
	const SystemBody *sbody = m_planet->GetSystemBody();
	if (!sbody || !sbody->HasRings())
		return;

	const RingStyle &rings = sbody->GetRings();
	const double cx = (double(gx) + 0.5) * cellSize;
	const double cz = (double(gz) + 0.5) * cellSize;
	const double rCenter = std::hypot(cx, cz);

	RingBand band;
	if (!rings.TryGetBandAtRadius(rCenter / m_planetRadius, band))
		return;

	// Edge fade near Cassini/band edges so boulder density tapers naturally
	const double bandInnerM = band.minRadius.ToDouble() * m_planetRadius;
	const double bandOuterM = band.maxRadius.ToDouble() * m_planetRadius;
	const double edgeMargin = std::min(15000.0, (bandOuterM - bandInnerM) * 0.12);
	const double edgeFade = (edgeMargin > 1.0)
		? Clamp(std::min(rCenter - bandInnerM, bandOuterM - rCenter) / edgeMargin, 0.25, 1.0)
		: 1.0;

	const double tau = std::max(0.25, band.opticalDepth.ToDouble());
	const double halfThick = std::max(30.0, band.thickness.ToDouble());

	struct TierParams {
		uint32_t salt;
		uint32_t idOffset;
		double avgMult, avgMin, avgMax;
		double scaleBase, scaleExp, scaleRange;
	};
	static constexpr TierParams kTierParams[] = {
		{ 0xB1C200U, 3000U, 5.2, 1.8, 9.0, 0.9, 1.9, 10.6 },  // MICRO
		{ 0xF1E1D0U, 0U, 4.8, 2.0, 8.5, 2.5, 1.75, 41.5 },    // FINE
		{ 0xC0A5E2U, 1000U, 6.0, 2.5, 10.0, 14.0, 1.55, 72.0 }, // COARSE
		{ 0xFA4B00U, 2000U, 5.5, 2.0, 9.0, 28.0, 1.45, 117.0 }  // FAR
	};
	const TierParams &tp = kTierParams[static_cast<size_t>(tier)];

	uint64_t state = HashCell(gx, gz, m_baseSeed + band.seedOffset, tp.salt);
	const double avgCount = Clamp(tp.avgMult * tau * edgeFade, tp.avgMin, tp.avgMax);
	const int baseCount = int(avgCount);
	const int count = baseCount + (NextRand01(state) < (avgCount - baseCount) ? 1 : 0);

	for (int i = 0; i < count; ++i) {
		const double ox = (NextRand01(state) - 0.5) * cellSize * 0.88;
		const double oz = (NextRand01(state) - 0.5) * cellSize * 0.88;
		const double px = cx + ox;
		const double pz = cz + oz;
		const double rRock = std::hypot(px, pz);

		RingBand rockBand;
		if (!rings.TryGetBandAtRadius(rRock / m_planetRadius, rockBand))
			continue;

		const double uY = NextRand01(state) * 2.0 - 1.0;
		// Concentrate boulders near the equatorial midplane
		const double py = uY * std::abs(uY) * halfThick;

		const double rScale = NextRand01(state);
		const double scale = tp.scaleBase + std::pow(rScale, tp.scaleExp) * tp.scaleRange;

		const uint64_t rockId = SplitMix64(HashCell(gx, gz, m_baseSeed, tp.idOffset + uint32_t(i)));

		const double ax = NextRand01(state) * 2.0 - 1.0;
		const double ay = NextRand01(state) * 2.0 - 1.0;
		const double az = NextRand01(state) * 2.0 - 1.0;
		vector3d axis(ax, ay, az);
		if (axis.LengthSqr() < 1e-4)
			axis = vector3d(0.0, 1.0, 0.0);
		else
			axis.Normalize();

		RockInstance inst;
		inst.id = rockId;
		inst.pos = vector3d(px, py, pz);
		inst.posView = vector3d::Zero;
		inst.scale = scale;
		inst.collRadius = scale * 0.90;
		inst.spinAxis = axis;
		inst.spinRate = (NextRand01(state) - 0.5) * 0.28;
		inst.phase = NextRand01(state) * (2.0 * M_PI);
		inst.color = ComputeRockColor(rockBand, rockId);
		inst.variant = uint8_t(HashCell(gx, gz, uint32_t(rockId), 7U) % uint64_t(NUM_VARIANTS));
		inst.tier = tier;
		inst.isIcy = (rockBand.composition == RingComposition::ICE_WATER || rockBand.composition == RingComposition::ICE_AMMONIA_METHANE);
		out.push_back(inst);
	}
}

const std::vector<RingField::RockInstance> &RingField::GetOrBuildCell(int64_t gx, int64_t gz, double cellSize, RockTier tier) const
{
	const CellKey key{ gx, gz, static_cast<uint8_t>(tier) };
	auto it = m_cellCache.find(key);
	if (it != m_cellCache.end()) {
		m_lruList.splice(m_lruList.begin(), m_lruList, it->second.lruIt);
		return it->second.rocks;
	}

	if (m_cellCache.size() >= MAX_CACHED_CELLS) {
		const CellKey &evictKey = m_lruList.back();
		m_cellCache.erase(evictKey);
		m_lruList.pop_back();
	}

	std::vector<RockInstance> rocks;
	GatherCellRocks(gx, gz, cellSize, tier, rocks);

	m_lruList.push_front(key);
	CachedCell entry{ std::move(rocks), m_lruList.begin() };
	return m_cellCache.emplace(key, std::move(entry)).first->second.rocks;
}

void RingField::TimeStepUpdate(float timeStep)
{
	PROFILE_SCOPED()
	m_elapsedTime += timeStep;

	const SystemBody *sbody = m_planet ? m_planet->GetSystemBody() : nullptr;
	if (!sbody || !sbody->HasRings() || !Pi::game || !Pi::game->GetSpace())
		return;

	const RingStyle &rings = sbody->GetRings();
	const FrameId orbFrameId = GetOrbitalFrameId();
	const FrameId planetFrameId = m_planet->GetFrame();
	const vector3d planetPosOrb = m_planet->GetPositionRelTo(orbFrameId);
	const double minR = rings.minRadius.ToDouble() * m_planetRadius - 500.0;
	const double maxR = rings.maxRadius.ToDouble() * m_planetRadius + 500.0;

	std::vector<RockInstance> nearby;
	nearby.reserve(64);

	for (Body *b : Pi::game->GetSpace()->GetBodies()) {
		if (!b || b->IsDead() || !b->IsType(ObjectType::SHIP))
			continue;

		Ship *ship = static_cast<Ship *>(b);
		if (ship->GetFlightState() != Ship::FLYING)
			continue;

		const FrameId shipFrameId = ship->GetFrame();
		if (shipFrameId != orbFrameId && shipFrameId != planetFrameId)
			continue;

		vector3d shipPosOrb = ship->GetPosition();
		vector3d shipVelOrb = ship->GetVelocity();
		matrix3x3d shipFrameToOrb = matrix3x3d::Identity;
		if (shipFrameId != orbFrameId) {
			Frame *sf = Frame::GetFrame(shipFrameId);
			if (!sf)
				continue;
			shipFrameToOrb = sf->GetOrientRelTo(orbFrameId);
			shipPosOrb = shipFrameToOrb * shipPosOrb + sf->GetPositionRelTo(orbFrameId);
			shipVelOrb = shipFrameToOrb * shipVelOrb;
		}

		const vector3d shipRing = m_axialRot.Transpose() * (shipPosOrb - planetPosOrb);
		const double r = std::hypot(shipRing.x, shipRing.z);
		if (r < minR || r > maxR || std::abs(shipRing.y) > 450.0)
			continue;

		RingBand band;
		if (!rings.TryGetBandAtRadius(r / m_planetRadius, band))
			continue;
		if (std::abs(shipRing.y) > band.thickness.ToDouble() + 180.0)
			continue;

		nearby.clear();
		const int64_t fx = FloorCell(shipRing.x, CELL_FINE);
		const int64_t fz = FloorCell(shipRing.z, CELL_FINE);
		for (int64_t dz = -1; dz <= 1; ++dz) {
			for (int64_t dx = -1; dx <= 1; ++dx) {
				GatherCellRocks(fx + dx, fz + dz, CELL_FINE, RockTier::FINE, nearby);
			}
		}
		const int64_t cx = FloorCell(shipRing.x, CELL_COARSE);
		const int64_t cz = FloorCell(shipRing.z, CELL_COARSE);
		for (int64_t dz = -1; dz <= 1; ++dz) {
			for (int64_t dx = -1; dx <= 1; ++dx) {
				GatherCellRocks(cx + dx, cz + dz, CELL_COARSE, RockTier::COARSE, nearby);
			}
		}

		const double shipRad = std::max(5.0, ship->GetPhysRadius());
		const vector3d velRing = m_axialRot.Transpose() * shipVelOrb;

		for (const RockInstance &rock : nearby) {
			const vector3d delta = shipRing - rock.pos;
			const double combinedR = shipRad + rock.collRadius;
			const double distSqr = delta.LengthSqr();
			if (distSqr >= combinedR * combinedR)
				continue;

			const double dist = std::max(0.01, std::sqrt(distSqr));
			const vector3d normalRing = (dist > 0.02) ? (delta / dist) : vector3d(0.0, 1.0, 0.0);
			const double penDepth = combinedR - dist;
			const double velInto = velRing.Dot(normalRing);

			const vector3d normalOrb = m_axialRot * normalRing;
			const vector3d pushOrb = normalOrb * (penDepth + 0.35);

			if (shipFrameId == orbFrameId) {
				ship->SetPosition(ship->GetPosition() + pushOrb);
			} else {
				ship->SetPosition(ship->GetPosition() + shipFrameToOrb.Transpose() * pushOrb);
			}

			if (velInto < -0.5) {
				const double impactSpeed = -velInto;
				const vector3d bounceVelOrb = shipVelOrb - (1.42 * velInto) * normalOrb;
				if (shipFrameId == orbFrameId) {
					ship->SetVelocity(bounceVelOrb);
				} else {
					ship->SetVelocity(shipFrameToOrb.Transpose() * bounceVelOrb);
				}

				const vector3d spinAxis = shipVelOrb.Cross(normalOrb).NormalizedSafe();
				ship->SetAngVelocity(ship->GetAngVelocity() + spinAxis * Clamp(impactSpeed * 0.025, 0.05, 2.5));

				// Convert kinetic jolt into kg-scaled impact damage (1t hull ~ 1000 kgDamage).
				const float kgDamage = float(Clamp(impactSpeed * impactSpeed * 0.45 + 35.0, 40.0, 45000.0));
				const vector3d contactOrb = shipPosOrb - normalOrb * shipRad;
				CollisionContact contact;
				contact.pos = (shipFrameId == orbFrameId)
					? contactOrb
					: shipFrameToOrb.Transpose() * (contactOrb - Frame::GetFrame(shipFrameId)->GetPositionRelTo(orbFrameId));
				contact.normal = (shipFrameId == orbFrameId) ? normalOrb : (shipFrameToOrb.Transpose() * normalOrb);
				contact.depth = penDepth;
				ship->OnDamage(m_planet, kgDamage, contact);
			}

			break;
		}
	}
}

void RingField::Render(Graphics::Renderer *r, const matrix4x4d &viewTran, const vector3d &camPos)
{
	PROFILE_SCOPED()
	const SystemBody *sbody = m_planet ? m_planet->GetSystemBody() : nullptr;
	if (!sbody || !sbody->HasRings())
		return;

	const Frame *pf = Frame::GetFrame(m_planet->GetFrame());
	const FrameId orbFrameId = pf ? pf->GetNonRotFrame() : m_planet->GetFrame();
	const matrix3x3d spinMatrix = pf
		? (pf->GetInterpOrientRelTo(orbFrameId).Transpose() * m_axialRot)
		: matrix3x3d::Identity;

	// In TerrainBody::Render, -camPos * m_planetRadius is camera position in planet rotating frame (meters).
	const vector3d camInRotMeters = (-camPos) * m_planetRadius;
	const vector3d camInRing = spinMatrix.Transpose() * camInRotMeters;

	const RingStyle &rings = sbody->GetRings();
	const double camR = std::hypot(camInRing.x, camInRing.z);
	const double minR = rings.minRadius.ToDouble() * m_planetRadius;
	const double maxR = rings.maxRadius.ToDouble() * m_planetRadius;

	if (std::abs(camInRing.y) > 34000.0 || camR < minR - 34000.0 || camR > maxR + 34000.0)
		return;

	const int ringQuality = Pi::config ? Clamp(Pi::config->Int("VolumetricRings", 3), 0, 4) : 3;
	if (ringQuality <= 0)
		return;

	const bool enhanced = r->IsEnhancedGraphicsEnabled();
	if (!m_rockMaterial || m_builtQuality != ringQuality || m_builtEnhanced != enhanced)
		InitGraphics(r, ringQuality, enhanced);

	double maxHalfThick = std::max(80.0, rings.thickness.ToDouble());
	for (const RingBand &b : rings.bands)
		maxHalfThick = std::max(maxHalfThick, b.thickness.ToDouble());

	int maxVisible = MAX_VISIBLE_ROCKS;
	int budgetMicro = 950;
	int budgetFine = 1550;
	int budgetCoarse = 1300;
	int budgetFar = 700;
	int dustRange = 5;

	switch (ringQuality) {
	case 1: // Low
		maxVisible = 1000;
		budgetMicro = 300;
		budgetFine = 450;
		budgetCoarse = 250;
		budgetFar = 0;
		dustRange = 3;
		break;
	case 2: // Medium
		maxVisible = 2500;
		budgetMicro = 600;
		budgetFine = 1000;
		budgetCoarse = 600;
		budgetFar = 300;
		dustRange = 4;
		break;
	case 4: // Ultra
		maxVisible = 7500;
		budgetMicro = 1400;
		budgetFine = 2600;
		budgetCoarse = 2200;
		budgetFar = 1300;
		dustRange = 7;
		break;
	case 3: // High
	default:
		maxVisible = 4500;
		budgetMicro = 950;
		budgetFine = 1550;
		budgetCoarse = 1300;
		budgetFar = 700;
		dustRange = 5;
		break;
	}

	std::vector<RockInstance> visibleRocks;
	visibleRocks.reserve(maxVisible);

	const double invPlanetRadius = 1.0 / m_planetRadius;
	const double viewScale = viewTran.GetOrient().VectorX().Length() * invPlanetRadius;

	auto gatherTier = [&](RockTier tier, double cellSize, int range,
						  double innerInStart, double innerInEnd,
						  double outerFullEnd, double outerMax,
						  double maxRockScale, double densityBoost, int tierBudget) {
		if (densityBoost <= 0.0 || tierBudget <= 0 || int(visibleRocks.size()) >= maxVisible)
			return;

		const int64_t cx = FloorCell(camInRing.x, cellSize);
		const int64_t cz = FloorCell(camInRing.z, cellSize);
		const double cellBoundR = (0.65 * cellSize + maxHalfThick + maxRockScale * 3.0) * viewScale;
		const double maxCellHorizDist = outerMax + 0.65 * cellSize;
		const double maxCellHorizDistSq = maxCellHorizDist * maxCellHorizDist;
		const double outerMaxSq = outerMax * outerMax;
		const double innerInStartSq = innerInStart * innerInStart;
		const double innerInEndSq = innerInEnd * innerInEnd;
		const double outerFullEndSq = outerFullEnd * outerFullEnd;
		int added = 0;

		for (const CellOffset &off : GetSortedCellOffsets(range)) {
			const int64_t gx = cx + off.dx;
			const int64_t gz = cz + off.dz;
			const double cellCenterX = (double(gx) + 0.5) * cellSize;
			const double cellCenterZ = (double(gz) + 0.5) * cellSize;

			const double cdx = cellCenterX - camInRing.x;
			const double cdz = cellCenterZ - camInRing.z;
			if (cdx * cdx + cdz * cdz > maxCellHorizDistSq)
				continue;

			// Conservative cell-level frustum cull before generating rock instances
			const vector3d cellCenterRing(cellCenterX, 0.0, cellCenterZ);
			const vector3d cellView = viewTran * ((spinMatrix * cellCenterRing) * invPlanetRadius);
			if (cellView.z - cellBoundR > 0.0)
				continue;
			const double cellFwd = std::max(1.0, -cellView.z + cellBoundR);
			const double cellThresh = cellFwd * 1.65 + cellBoundR;
			if (cellView.x * cellView.x + cellView.y * cellView.y > cellThresh * cellThresh)
				continue;

			const std::vector<RockInstance> &cellRocks = GetOrBuildCell(gx, gz, cellSize, tier);
			for (const RockInstance &baseInst : cellRocks) {
				auto depIt = m_depletedYield.find(baseInst.id);
				if (depIt != m_depletedYield.end() && depIt->second <= 0.0f)
					continue;

				const double dSq = (baseInst.pos - camInRing).LengthSqr();
				if (dSq > outerMaxSq)
					continue;
				if (innerInEnd > 0.0 && dSq < innerInStartSq)
					continue;

				double fade = 1.0;
				const bool needInnerFade = (innerInEnd > innerInStart && dSq < innerInEndSq);
				const bool needOuterFade = (dSq > outerFullEndSq);
				if (needInnerFade || needOuterFade) {
					const double d = std::sqrt(dSq);
					if (needInnerFade)
						fade *= Smoothstep(innerInStart, innerInEnd, d);
					if (needOuterFade)
						fade *= (1.0 - Smoothstep(outerFullEnd, outerMax, d));
				}

				const double keepProb = fade * fade * densityBoost;
				const double uKeep = double((baseInst.id >> 16) & 0xFFFFU) * (1.0 / 65536.0);
				if (uKeep >= keepProb)
					continue;

				const double scaledSize = baseInst.scale * fade;
				if (scaledSize <= 0.05)
					continue;

				const vector3d posView = viewTran * ((spinMatrix * baseInst.pos) * invPlanetRadius);
				const double scaledViewSize = scaledSize * viewScale;
				if (posView.z > scaledViewSize * 2.5)
					continue;
				const double forwardDist = std::max(1.0, -posView.z);
				const double frustumThresh = forwardDist * 1.65 + scaledViewSize * 3.0;
				if (posView.x * posView.x + posView.y * posView.y > frustumThresh * frustumThresh)
					continue;

				RockInstance inst = baseInst;
				inst.scale = scaledSize;
				inst.posView = posView;
				visibleRocks.push_back(inst);
				++added;
				if (added >= tierBudget || int(visibleRocks.size()) >= maxVisible)
					return;
			}
		}
	};

	const double proxFactor = Clamp(1.0 - (std::abs(camInRing.y) - 60.0) / 1400.0, 0.0, 1.0);
	gatherTier(RockTier::MICRO, CELL_MICRO, 11, 0.0, 0.0, 320.0, 1150.0, 12.0, proxFactor, budgetMicro);
	gatherTier(RockTier::FINE, CELL_FINE, 20, 0.0, 0.0, 1800.0, 4200.0, 42.0, 1.0, budgetFine);
	gatherTier(RockTier::COARSE, CELL_COARSE, 19, 0.0, 0.0, 5500.0, 16000.0, 68.0, 1.0, budgetCoarse);
	gatherTier(RockTier::FAR, CELL_FAR, 16, 9000.0, 13500.0, 14000.0, 33000.0, 148.0, 1.0, budgetFar);

	// Bucket boulders by mesh variant (rock vs ice) and issue instanced draw calls.
	for (auto &b : m_variantBuckets)
		b.clear();
	for (auto &b : m_iceVariantBuckets)
		b.clear();

	const matrix3x3d viewSpinInvR = viewTran.GetOrient() * spinMatrix * matrix3x3d::Scale(invPlanetRadius);
	for (const RockInstance &inst : visibleRocks) {
		const vector3d &posView = inst.posView;

		const double angle = inst.phase + inst.spinRate * m_elapsedTime;
		const matrix3x3d rockRot = matrix3x3d::Rotate(angle, inst.spinAxis);
		const matrix3x3d m3 = viewSpinInvR * rockRot * matrix3x3d::Scale(inst.scale);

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
		gpu.diffuse = inst.color.ToColor4f();
		gpu.emissive = Color4f(0.0f, 0.0f, 0.0f, 1.0f);

		if (inst.isIcy)
			m_iceVariantBuckets[inst.variant].push_back(gpu);
		else
			m_variantBuckets[inst.variant].push_back(gpu);
	}

	const uint32_t totalInstances = uint32_t(visibleRocks.size());
	if (totalInstances > 0) {
		Graphics::BufferBinding<Graphics::VertexBuffer> ib = r->CreateTempVertexBuffer(totalInstances, sizeof(RockInstanceGPU));
		RockInstanceGPU *dst = ib.buffer->MapRange<RockInstanceGPU>(ib, Graphics::BUFFER_MAP_WRITE);
		uint32_t rockOffsets[NUM_VARIANTS] = {};
		uint32_t rockCounts[NUM_VARIANTS] = {};
		uint32_t iceOffsets[NUM_VARIANTS] = {};
		uint32_t iceCounts[NUM_VARIANTS] = {};
		uint32_t cursor = 0;

		if (dst) {
			for (int v = 0; v < NUM_VARIANTS; ++v) {
				const auto &bucket = m_variantBuckets[v];
				if (bucket.empty())
					continue;
				rockOffsets[v] = cursor;
				rockCounts[v] = uint32_t(bucket.size());
				std::copy(bucket.begin(), bucket.end(), dst + cursor);
				cursor += rockCounts[v];
			}
			for (int v = 0; v < NUM_VARIANTS; ++v) {
				const auto &bucket = m_iceVariantBuckets[v];
				if (bucket.empty())
					continue;
				iceOffsets[v] = cursor;
				iceCounts[v] = uint32_t(bucket.size());
				std::copy(bucket.begin(), bucket.end(), dst + cursor);
				cursor += iceCounts[v];
			}
			ib.buffer->UnmapRange(false);
		}

		if (cursor > 0) {
			r->SetTransform(matrix4x4f::Identity);
			m_rockMaterial->SetPushConstant("rockLightScale"_hash, Color4f(1.0f, 1.0f, 1.0f, 1.0f));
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

			m_iceMaterial->SetPushConstant("rockLightScale"_hash, Color4f(1.0f, 1.0f, 1.0f, 1.0f));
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
		}
	}

	// Pass 3: Soft translucent dust puffs around ship when flying inside the ring plane
	if (std::abs(camInRing.y) < 5000.0) {
		m_dustVerts.Clear();
		const double dustCell = 900.0;
		const int64_t cx = FloorCell(camInRing.x, dustCell);
		const int64_t cz = FloorCell(camInRing.z, dustCell);

		for (int64_t dz = -dustRange; dz <= dustRange; ++dz) {
			for (int64_t dx = -dustRange; dx <= dustRange; ++dx) {
				uint64_t st = HashCell(cx + dx, cz + dz, m_baseSeed, 0xD057ULL);

				const double px = (double(cx + dx) + 0.15 + 0.70 * NextRand01(st)) * dustCell;
				const double pz = (double(cz + dz) + 0.15 + 0.70 * NextRand01(st)) * dustCell;
				const double rDust = std::hypot(px, pz);

				RingBand band;
				if (!rings.TryGetBandAtRadius(rDust / m_planetRadius, band))
					continue;

				const bool bandIcy = (band.composition == RingComposition::ICE_WATER || band.composition == RingComposition::ICE_AMMONIA_METHANE);
				if (NextRand01(st) > 0.48)
					continue;

				const double py = (NextRand01(st) * 2.0 - 1.0) * std::max(45.0, band.thickness.ToDouble() * 1.4);
				const vector3d dustPosRing(px, py, pz);
				const double camDist = (dustPosRing - camInRing).Length();
				if (camDist < 160.0 || camDist > 5200.0)
					continue;

				const vector3d pViewD = viewTran * ((spinMatrix * dustPosRing) / m_planetRadius);
				if (pViewD.z > -40.0 * viewScale)
					continue;

				const double distFade = Clamp((camDist - 160.0) / 380.0, 0.0, 1.0) * Clamp((5200.0 - camDist) / 1400.0, 0.0, 1.0);
				const double maxAlpha = 28.0;
				const double baseAlpha = bandIcy ? 22.0 : 26.0;
				const int alpha = Clamp(int(baseAlpha * band.opticalDepth.ToDouble() * distFade), 0, int(maxAlpha));
				if (alpha <= 2)
					continue;

				const float radius = float((420.0 + 480.0 * NextRand01(st)) * viewScale);
				const vector3f center(float(pViewD.x), float(pViewD.y), float(pViewD.z));
				Color colCenter;
				if (bandIcy) {
					colCenter = Color(band.baseColor.r, band.baseColor.g, band.baseColor.b, uint8_t(alpha));
				} else {
					const double dirt = 0.62 + 0.38 * NextRand01(st);
					colCenter = Color(
						uint8_t(Clamp(int(band.baseColor.r * dirt), 45, 230)),
						uint8_t(Clamp(int(band.baseColor.g * dirt * 0.92), 40, 210)),
						uint8_t(Clamp(int(band.baseColor.b * dirt * 0.84), 35, 190)),
						uint8_t(alpha));
				}
				const Color colEdge(colCenter.r, colCenter.g, colCenter.b, 0);

				// 8-segment circular disc (zero square/diamond corners)
				constexpr int DUST_SEGS = 8;
				for (int s = 0; s < DUST_SEGS; ++s) {
					const float a0 = float(s) * (2.0f * float(M_PI) / float(DUST_SEGS));
					const float a1 = float(s + 1) * (2.0f * float(M_PI) / float(DUST_SEGS));
					const vector3f p0 = center + vector3f(std::cos(a0) * radius, std::sin(a0) * radius, 0.0f);
					const vector3f p1 = center + vector3f(std::cos(a1) * radius, std::sin(a1) * radius, 0.0f);
					m_dustVerts.Add(center, colCenter);
					m_dustVerts.Add(p0, colEdge);
					m_dustVerts.Add(p1, colEdge);
				}
			}
		}

		if (!m_dustVerts.IsEmpty()) {
			r->SetTransform(matrix4x4f::Identity);
			r->DrawBuffer(&m_dustVerts, m_dustMaterial.get());
		}
	}

	// Pass 4: Near-field toroidal micro-particles: raining snow-dust & shattered ice shards at ice rings, dirty grit/regolith at rocky/metallic rings
	if (camR >= minR - 2500.0 && camR <= maxR + 2500.0 && std::abs(camInRing.y) < std::max(4500.0, maxHalfThick * 8.0)) {
		RingBand localBand;
		const double rNorm = Clamp(camR / m_planetRadius, rings.minRadius.ToDouble(), rings.maxRadius.ToDouble());
		bool hasBand = rings.TryGetBandAtRadius(rNorm, localBand);
		if (!hasBand) {
			if (!rings.bands.empty()) {
				double bestDist = 1e30;
				for (const RingBand &b : rings.bands) {
					const double mid = 0.5 * (b.minRadius.ToDouble() + b.maxRadius.ToDouble());
					const double d = std::abs(rNorm - mid);
					if (d < bestDist) {
						bestDist = d;
						localBand = b;
					}
				}
				hasBand = true;
			} else {
				localBand.composition = rings.composition;
				localBand.baseColor = rings.baseColor;
				hasBand = true;
			}
		}
		if (hasBand) {
			const bool isIcy = (localBand.composition == RingComposition::ICE_WATER || localBand.composition == RingComposition::ICE_AMMONIA_METHANE);
			int moteCount = 1550;
			if (ringQuality == 1) moteCount = 550;
			else if (ringQuality == 2) moteCount = 1000;
			else if (ringQuality == 4) moteCount = 2100;

			m_moteVerts.Clear();
			m_headlightVerts.Clear();
			constexpr double BOX_SIZE = 260.0;
			constexpr double HALF_BOX = BOX_SIZE * 0.5;
			const vector3d driftVel = isIcy ? vector3d(1.6, -4.2, 0.9) : vector3d(0.6, -0.35, 0.4);
			const vector3d driftOffset = driftVel * m_elapsedTime;
			const matrix3x3d viewSpin = viewTran.GetOrient() * spinMatrix;

			bool headlightActive = false;
			bool headlightNearCam = true;
			vector3d headOriginCam = vector3d::Zero;
			vector3d headDirCam(0.0, 0.0, -1.0);
			float headStrength = 0.0f;
			if (Pi::game && Pi::player && !Pi::player->IsDead() && Pi::player->GetFlightState() == Ship::FLYING &&
				(Pi::player->GetForwardLightsEnabled() || Pi::player->GetLandingLightsEnabled()) && pf) {
				if (const Frame *sf = Frame::GetFrame(Pi::player->GetFrame())) {
					matrix4x4d shipToCam = (viewTran * pf->GetInterpTransformRelTo(m_planet->GetFrame()));
					// Fallback if player is in another frame: compute directly relative to planet frame
					const matrix3x3d sfToP = sf->GetInterpOrientRelTo(m_planet->GetFrame());
					matrix4x4d shipToPlanet = sfToP;
					shipToPlanet.SetTranslate(sf->GetInterpPositionRelTo(m_planet->GetFrame()));
					shipToPlanet = shipToPlanet * Pi::player->GetInterpMatrix();
					shipToCam = viewTran * shipToPlanet;
					// Convert from planet-radius units back to meters in camera space
					matrix4x4d shipToCamM = shipToCam;
					shipToCamM.SetTranslate((shipToCam.GetTranslate() * m_planetRadius) / std::max(1e-12, viewScale));
					// Normalize orientation (viewTran only rotates, invPlanetRadius wasn't applied)
					std::vector<Graphics::SpotLight> spotLights;
					Pi::player->CollectSpotLights(shipToCamM, spotLights);
					if (!spotLights.empty()) {
						vector3d avgPos = vector3d::Zero;
						vector3d avgDir = vector3d::Zero;
						for (const Graphics::SpotLight &sl : spotLights) {
							avgPos += vector3d(sl.position);
							avgDir += vector3d(sl.direction).NormalizedSafe();
						}
						headOriginCam = avgPos / double(spotLights.size());
						headDirCam = avgDir.NormalizedSafe();
					} else {
						headOriginCam = shipToCamM.GetTranslate();
						headDirCam = (-shipToCamM.GetOrient().VectorZ()).NormalizedSafe();
					}
					if (headDirCam.LengthSqr() > 0.5) {
						headlightActive = true;
						headlightNearCam = (headOriginCam.LengthSqr() < 22.0 * 22.0);
						headStrength = Pi::player->GetForwardLightsEnabled() ? 1.0f : 0.45f;
					}
				}
			}

			for (int i = 0; i < moteCount; ++i) {
				uint64_t st = SplitMix64(uint64_t(m_baseSeed) ^ (uint64_t(i) * 0x9E3779B97F4A7C15ULL) ^ 0xA1B2C3D4ULL);
				const double bx = NextRand01(st) * BOX_SIZE;
				const double by = NextRand01(st) * BOX_SIZE;
				const double bz = NextRand01(st) * BOX_SIZE;
				const double ph = NextRand01(st) * (2.0 * M_PI);
				const double freq = 1.1 + 2.5 * NextRand01(st);
				const double kindRoll = NextRand01(st);
				const double tone = NextRand01(st);

				const vector3d flutter(
					std::sin(m_elapsedTime * 1.1 + ph) * (isIcy ? 0.80 : 0.45),
					std::cos(m_elapsedTime * 0.75 + ph * 1.2) * 0.30,
					std::sin(m_elapsedTime * 0.95 + ph * 0.8) * (isIcy ? 0.80 : 0.45));

				const vector3d relRing(
					PositiveFmod(bx + driftOffset.x + flutter.x - camInRing.x, BOX_SIZE) - HALF_BOX,
					PositiveFmod(by + driftOffset.y + flutter.y - camInRing.y, BOX_SIZE) - HALF_BOX,
					PositiveFmod(bz + driftOffset.z + flutter.z - camInRing.z, BOX_SIZE) - HALF_BOX);

				const double camDist = relRing.Length();
				if (camDist < 4.0 || camDist > HALF_BOX)
					continue;

				const vector3d pView = (viewSpin * relRing) * invPlanetRadius;
				if (pView.z > -3.0 * viewScale)
					continue;

				const double fade = Clamp((camDist - 4.0) / 8.0, 0.0, 1.0) * Clamp((HALF_BOX - camDist) / 28.0, 0.0, 1.0);
				const vector3f center(float(pView.x), float(pView.y), float(pView.z));
				const float spinAngle = float(ph + m_elapsedTime * (0.4 + 1.4 * NextRand01(st)));
				const float skew = float(NextRand01(st) * 0.36 - 0.18);

				double beamLit = 0.0;
				if (headlightActive) {
					const vector3d pCamM = pView / std::max(1e-12, viewScale);
					const vector3d relSpot = pCamM - headOriginCam;
					const double dSpot = relSpot.Length();
					if (dSpot > 1.5 && dSpot < 130.0) {
						const double cosAng = (relSpot / dSpot).Dot(headDirCam);
						const double cone = Smoothstep(0.76, 0.95, cosAng);
						const double atten = 1.0 / (1.0 + (dSpot / 55.0) * (dSpot / 55.0));
						beamLit = cone * atten * double(headStrength);
					}
				}
				auto applyBeam = [&](Color c) -> Color {
					if (beamLit <= 0.01)
						return c;
					const double k = Clamp(beamLit * 0.85, 0.0, 0.92);
					return Color(
						uint8_t(Clamp(int(c.r + (255 - int(c.r)) * k), 0, 255)),
						uint8_t(Clamp(int(c.g + (252 - int(c.g)) * k), 0, 255)),
						uint8_t(Clamp(int(c.b + (246 - int(c.b)) * k), 0, 255)),
						uint8_t(Clamp(int(c.a + 110.0 * beamLit), 0, 252)));
				};

				auto emitShard = [&](float len, float width, const Color &colBright, const Color &colBody, const Color &colTail) {
					const float ca = std::cos(spinAngle), sa = std::sin(spinAngle);
					const vector3f dir(ca, sa, 0.0f);
					const vector3f perp(-sa, ca, 0.0f);
					const vector3f tip = center + dir * (0.58f * len);
					const vector3f wing1 = center + perp * (0.55f * width) + dir * (skew * len);
					const vector3f tail = center - dir * (0.42f * len);
					const vector3f wing2 = center - perp * (0.45f * width) - dir * (skew * 0.55f * len);
					m_moteVerts.Add(tip, colBright); m_moteVerts.Add(wing1, colBright); m_moteVerts.Add(tail, colTail);
					m_moteVerts.Add(tip, colBody); m_moteVerts.Add(tail, colTail); m_moteVerts.Add(wing2, colBody);
				};

				auto emitCircle = [&](float radius, const Color &colCenter, const Color &colEdge, int segs) {
					for (int s = 0; s < segs; ++s) {
						const float a0 = float(s) * (2.0f * float(M_PI) / float(segs));
						const float a1 = float(s + 1) * (2.0f * float(M_PI) / float(segs));
						const vector3f p0 = center + vector3f(std::cos(a0) * radius, std::sin(a0) * radius, 0.0f);
						const vector3f p1 = center + vector3f(std::cos(a1) * radius, std::sin(a1) * radius, 0.0f);
						m_moteVerts.Add(center, colCenter); m_moteVerts.Add(p0, colEdge); m_moteVerts.Add(p1, colEdge);
					}
				};

				auto emitBokehCircle = [&](float radius, const Color &colInner, const Color &colRing, const Color &colEdge, int segs) {
					const float rMid = radius * 0.74f;
					for (int s = 0; s < segs; ++s) {
						const float a0 = float(s) * (2.0f * float(M_PI) / float(segs));
						const float a1 = float(s + 1) * (2.0f * float(M_PI) / float(segs));
						const vector3f m0 = center + vector3f(std::cos(a0) * rMid, std::sin(a0) * rMid, 0.0f);
						const vector3f m1 = center + vector3f(std::cos(a1) * rMid, std::sin(a1) * rMid, 0.0f);
						const vector3f o0 = center + vector3f(std::cos(a0) * radius, std::sin(a0) * radius, 0.0f);
						const vector3f o1 = center + vector3f(std::cos(a1) * radius, std::sin(a1) * radius, 0.0f);
						m_moteVerts.Add(center, colInner); m_moteVerts.Add(m0, colRing); m_moteVerts.Add(m1, colRing);
						m_moteVerts.Add(m0, colRing); m_moteVerts.Add(o0, colEdge); m_moteVerts.Add(o1, colEdge);
						m_moteVerts.Add(m0, colRing); m_moteVerts.Add(o1, colEdge); m_moteVerts.Add(m1, colEdge);
					}
				};

				if (isIcy) {
					if (kindRoll < 0.62) {
						// Shattered glass / broken ice crystal splinter
						const float len = std::max(float(0.28 + 1.15 * NextRand01(st)), float(camDist * 0.0048)) * float(viewScale);
						const float width = len * float(0.24 + 0.22 * NextRand01(st));
						const double glint = std::pow(std::abs(std::sin(m_elapsedTime * freq * 1.9 + ph)), 5.0);
						const int aBright = Clamp(int((130.0 + 120.0 * glint) * fade), 0, 250);
						const int aBody = Clamp(int((75.0 + 90.0 * tone) * fade), 0, 175);
						const int aTail = Clamp(int(aBody * 0.45), 0, 95);
						if (aBright <= 3 && aBody <= 3)
							continue;
						const Color colBright = applyBeam(Color(uint8_t(225 + 30 * glint), uint8_t(242 + 13 * glint), 255, uint8_t(aBright)));
						const Color colBody = applyBeam(Color(uint8_t(175 + 45 * tone), uint8_t(212 + 32 * tone), 255, uint8_t(aBody)));
						const Color colTail = applyBeam(Color(155, 200, 245, uint8_t(aTail)));
						emitShard(len, width, colBright, colBody, colTail);
					} else if (kindRoll < 0.90) {
						// Fine circular ice-dust fleck
						const float r = std::max(float(0.05 + 0.14 * NextRand01(st)), float(camDist * 0.0018)) * float(viewScale);
						const int a = Clamp(int((95.0 + 105.0 * tone) * fade), 0, 200);
						if (a <= 3)
							continue;
						const Color colC = applyBeam(Color(uint8_t(212 + 40 * tone), uint8_t(232 + 23 * tone), 255, uint8_t(a)));
						emitCircle(r, colC, Color(colC.r, colC.g, colC.b, 0), 8);
					} else {
						// Subtle out-of-focus circular lens bokeh disc
						const float r = std::max(float(0.18 + 0.36 * NextRand01(st)), float(camDist * 0.0038)) * float(viewScale);
						const int aRing = Clamp(int((34.0 + 34.0 * tone) * fade), 0, 68);
						const int aIn = Clamp(int(aRing * 0.55), 0, 40);
						if (aRing <= 3)
							continue;
						const uint8_t cr = uint8_t(200 + 40 * tone), cg = uint8_t(224 + 28 * tone);
						const Color cIn = applyBeam(Color(cr, cg, 255, uint8_t(aIn)));
						const Color cRing = applyBeam(Color(cr, cg, 255, uint8_t(aRing)));
						emitBokehCircle(r, cIn, cRing, Color(cRing.r, cRing.g, cRing.b, 0), 10);
					}
				} else {
					if (kindRoll < 0.65) {
						// Irregular angular rocky/metallic grit sliver
						const float len = std::max(float(0.18 + 0.65 * NextRand01(st)), float(camDist * 0.0034)) * float(viewScale);
						const float width = len * float(0.28 + 0.24 * NextRand01(st));
						const double glint = std::pow(std::abs(std::sin(m_elapsedTime * freq * 1.6 + ph)), 5.0);
						const double shade = 0.48 + 0.52 * tone;
						const int aBody = Clamp(int((85.0 + 95.0 * tone) * fade), 0, 185);
						const int aBright = Clamp(int(aBody + 75.0 * glint * fade), 0, 235);
						if (aBright <= 3 && aBody <= 3)
							continue;
						const uint8_t rCol = uint8_t(Clamp(int(localBand.baseColor.r * shade), 42, 225));
						const uint8_t gCol = uint8_t(Clamp(int(localBand.baseColor.g * shade * 0.90), 36, 200));
						const uint8_t bCol = uint8_t(Clamp(int(localBand.baseColor.b * shade * 0.82), 32, 185));
						const Color colBright = applyBeam(Color(uint8_t(std::min(255, int(rCol) + 40)), uint8_t(std::min(255, int(gCol) + 35)), uint8_t(std::min(255, int(bCol) + 25)), uint8_t(aBright)));
						const Color colBody = applyBeam(Color(rCol, gCol, bCol, uint8_t(aBody)));
						const Color colTail = applyBeam(Color(rCol, gCol, bCol, uint8_t(aBody / 2)));
						emitShard(len, width, colBright, colBody, colTail);
					} else {
						// Soft circular regolith dust mote
						const float r = std::max(float(0.10 + 0.28 * NextRand01(st)), float(camDist * 0.0022)) * float(viewScale);
						const int a = Clamp(int((42.0 + 48.0 * tone) * fade), 0, 96);
						if (a <= 3)
							continue;
						const Color colC = applyBeam(Color(localBand.baseColor.r, localBand.baseColor.g, localBand.baseColor.b, uint8_t(a)));
						emitCircle(r, colC, Color(colC.r, colC.g, colC.b, 0), 8);
					}
				}
			}

			// Dedicated Rosetta-style Two-Shell Additive Headlight Micro-Dust Snow Flood
			if (headlightActive) {
				const double compScale = isIcy ? 1.0 : 0.85;
				const vector3d floodDriftVel = isIcy ? vector3d(1.8, -4.4, 1.1) : vector3d(0.75, -0.55, 0.55);
				const vector3d floodDrift = floodDriftVel * m_elapsedTime;
				const double orientScale = std::max(1e-12, viewTran.GetOrient().VectorX().Length());
				const matrix3x3d viewSpinUnit = matrix3x3d::Scale(1.0 / orientScale) * viewSpin;
				const vector3d playerVelRing = (Pi::player && !Pi::player->IsDead())
					? (m_axialRot.Transpose() * Pi::player->GetVelocityRelTo(orbFrameId))
					: vector3d::Zero;
				const vector3d dustRelVelCam = viewSpinUnit * (floodDriftVel - playerVelRing);
				const double relSpeed = dustRelVelCam.Length();
				const vector3f streakDir3D = (relSpeed > 1e-4)
					? vector3f(dustRelVelCam / relSpeed)
					: vector3f(0.0f, -1.0f, 0.0f);
				const double speedFrac = Smoothstep(5.0, 45.0, relSpeed);
				const double speckCutoff = 0.72 - 0.37 * speedFrac;
				const vector3d coneOrigin = headlightNearCam
					? (headOriginCam - headDirCam * 6.5)
					: headOriginCam;

				auto emitFloodShell = [&](double boxSize, double minDist, double maxDist, int baseCount, uint64_t salt, float sizeBoost) {
					const int shellCount = int(std::round(double(baseCount) * compScale));
					const double halfBox = boxSize * 0.5;
					for (int i = 0; i < shellCount; ++i) {
						uint64_t st = SplitMix64(uint64_t(m_baseSeed) ^ (uint64_t(i) * 0xBF58476D1CE4E5B9ULL) ^ salt);
						const double bx = NextRand01(st) * boxSize;
						const double by = NextRand01(st) * boxSize;
						const double bz = NextRand01(st) * boxSize;
						const double ph = NextRand01(st) * (2.0 * M_PI);
						const double kindRoll = NextRand01(st);
						const double tone = NextRand01(st);
						const double glintFreq = 1.6 + 2.8 * NextRand01(st);

						const vector3d relRing(
							PositiveFmod(bx + floodDrift.x + std::sin(m_elapsedTime * 1.3 + ph) * 0.32 - camInRing.x, boxSize) - halfBox,
							PositiveFmod(by + floodDrift.y + std::cos(m_elapsedTime * 0.9 + ph) * 0.24 - camInRing.y, boxSize) - halfBox,
							PositiveFmod(bz + floodDrift.z + std::sin(m_elapsedTime * 1.1 + ph) * 0.32 - camInRing.z, boxSize) - halfBox);

						const double camDist = relRing.Length();
						if (camDist < minDist || camDist > maxDist)
							continue;

						const vector3d pCamM = viewSpinUnit * relRing;
						if (pCamM.z > -1.6)
							continue;

						if (!headlightNearCam && (pCamM - headOriginCam).Dot(headDirCam) <= 0.5)
							continue;

						const vector3d relSpot = pCamM - coneOrigin;
						const double dSpot = relSpot.Length();
						if (dSpot < 1.0 || dSpot > maxDist + 18.0)
							continue;

						const double cosAng = (relSpot / dSpot).Dot(headDirCam);
						const double cone = Smoothstep(0.68, 0.92, cosAng);
						if (cone <= 0.02)
							continue;

						const double atten = 1.0 / (1.0 + (dSpot / 36.0) * (dSpot / 36.0));
						const double shellFade = Smoothstep(minDist, minDist + 2.2, camDist) * Smoothstep(maxDist, maxDist - 4.5, camDist);
						const double beamLit = cone * atten * shellFade * double(headStrength);
						if (beamLit <= 0.02)
							continue;

						const double twinkle = 0.70 + 0.30 * std::sin(m_elapsedTime * glintFreq + ph);
						const vector3f centerM(float(pCamM.x), float(pCamM.y), float(pCamM.z));
						const float invR = float(invPlanetRadius * orientScale);
						if (kindRoll < speckCutoff) {
							const float r = std::max(float((0.022 + 0.044 * NextRand01(st)) * sizeBoost), float(camDist * 0.0026)) * invR;
							const int a = Clamp(int((165.0 + 90.0 * tone) * beamLit * twinkle), 0, 255);
							if (a <= 4)
								continue;
							const Color colC = isIcy
								? Color(235, 248, 255, uint8_t(a))
								: Color(255, 248, 232, uint8_t(a));
							const Color colE(colC.r, colC.g, colC.b, 0);
							const vector3f center = centerM * invR;
							for (int s = 0; s < 6; ++s) {
								const float a0 = float(s) * (2.0f * float(M_PI) / 6.0f);
								const float a1 = float(s + 1) * (2.0f * float(M_PI) / 6.0f);
								m_headlightVerts.Add(center, colC);
								m_headlightVerts.Add(center + vector3f(std::cos(a0) * r, std::sin(a0) * r, 0.0f), colE);
								m_headlightVerts.Add(center + vector3f(std::cos(a1) * r, std::sin(a1) * r, 0.0f), colE);
							}
						} else {
							const float rawLen = float(relSpeed * (0.045 + 0.035 * NextRand01(st)));
							const float minLen = std::max(float(0.14 * sizeBoost), float(camDist * 0.0085));
							const float maxLen = float(std::min(5.5, camDist * 0.30));
							const float len = Clamp(rawLen, minLen, std::max(minLen, maxLen));
							const float halfW = 0.5f * std::max(float((0.015 + 0.022 * NextRand01(st)) * sizeBoost), float(camDist * 0.0014));

							vector3f head = centerM + streakDir3D * (0.5f * len);
							vector3f tail = centerM - streakDir3D * (0.5f * len);
							constexpr float NEAR_Z = -0.45f;
							if (head.z > NEAR_Z && tail.z > NEAR_Z)
								continue;
							if (head.z > NEAR_Z) {
								const float t = (NEAR_Z - tail.z) / (head.z - tail.z);
								head = tail + (head - tail) * Clamp(t, 0.0f, 1.0f);
							} else if (tail.z > NEAR_Z) {
								const float t = (NEAR_Z - head.z) / (tail.z - head.z);
								tail = head + (tail - head) * Clamp(t, 0.0f, 1.0f);
							}

							const vector3f seg = head - tail;
							const vector3f segDir = seg.NormalizedSafe();
							const vector3f viewDir = centerM.NormalizedSafe();
							vector3f side = viewDir.Cross(segDir);
							if (side.LengthSqr() < 1e-5f) {
								const vector3f upRef = (std::abs(viewDir.y) < 0.9f) ? vector3f(0.0f, 1.0f, 0.0f) : vector3f(1.0f, 0.0f, 0.0f);
								side = viewDir.Cross(upRef).NormalizedSafe();
							} else {
								side = side.Normalized();
							}

							const int a = Clamp(int((155.0 + 100.0 * tone) * beamLit * twinkle), 0, 255);
							if (a <= 4)
								continue;
							const Color colH = isIcy
								? Color(235, 248, 255, uint8_t(a))
								: Color(255, 248, 232, uint8_t(a));
							const Color colT(colH.r, colH.g, colH.b, 0);
							const vector3f mid = (head + tail) * 0.5f + seg * 0.12f;
							const vector3f p1 = (mid + side * halfW) * invR;
							const vector3f p3 = (mid - side * halfW) * invR;
							m_headlightVerts.Add(head * invR, colT); m_headlightVerts.Add(p1, colH); m_headlightVerts.Add(p3, colH);
							m_headlightVerts.Add(p1, colH); m_headlightVerts.Add(tail * invR, colT); m_headlightVerts.Add(p3, colH);
						}
					}
				};

				int q0 = 1900, q1 = 2200;
				if (ringQuality == 1) { q0 = 750; q1 = 850; }
				else if (ringQuality == 2) { q0 = 1300; q1 = 1500; }
				else if (ringQuality == 4) { q0 = 2600; q1 = 3000; }

				emitFloodShell(26.0, 1.8, 13.0, q0, 0xF100D01ULL, 1.0f);
				emitFloodShell(64.0, 9.0, 32.0, q1, 0xF100D02ULL, 1.15f);
			}

			if (!m_moteVerts.IsEmpty()) {
				r->SetTransform(matrix4x4f::Identity);
				r->DrawBuffer(&m_moteVerts, m_dustMaterial.get());
			}
			if (!m_headlightVerts.IsEmpty() && m_headlightDustMaterial) {
				r->SetTransform(matrix4x4f::Identity);
				r->DrawBuffer(&m_headlightVerts, m_headlightDustMaterial.get());
			}
		}
	}
}

void RingField::SpawnMiningFragment(const vector3d &hitPosOrb, const vector3d &normalOrb, const RingBand &band)
{
	const SystemBody *sbody = m_planet->GetSystemBody();
	if (!sbody || !Pi::game || !Pi::game->GetSpace() || !Pi::player)
		return;

	RefCountedPtr<StarSystem> s = Pi::game->GetGalaxy()->GetStarSystem(sbody->GetPath());
	SystemBody *liveBody = s ? s->GetBodyByPath(sbody->GetPath()) : nullptr;
	if (!liveBody)
		return;

	lua_State *l = Lua::manager->GetLuaState();
	LUA_DEBUG_START(l);
	LuaObject<Player>::PushToLua(Pi::player);
	lua_getfield(l, -1, "SpawnRingMiningContainer");
	if (lua_isfunction(l, -1)) {
		lua_pushvalue(l, -2); // self (Player)
		lua_remove(l, -3);
		LuaObject<SystemBody>::PushToLua(liveBody);
		lua_pushstring(l, RingStyle::GetCompositionName(band.composition));
		lua_pushstring(l, RingStyle::GetReserveGradeName(band.reserveGrade));
		pi_lua_protected_call(l, 4, 1);
	} else {
		lua_pop(l, 1);
		lua_getfield(l, -1, "SpawnMiningContainer");
		lua_pushvalue(l, -2);
		lua_remove(l, -3);
		LuaObject<SystemBody>::PushToLua(liveBody);
		pi_lua_protected_call(l, 2, 1);
	}

	if (lua_isnil(l, -1)) {
		lua_pop(l, 1);
		LUA_DEBUG_END(l, 0);
		return;
	}

	CargoBody *cargo = new CargoBody(LuaRef(l, -1), 480.0f);
	lua_pop(l, 1);
	LUA_DEBUG_END(l, 0);

	cargo->SetSourceTag(std::string("ring:") + RingStyle::GetCompositionName(band.composition) + ":" + RingStyle::GetReserveGradeName(band.reserveGrade));

	const FrameId orbFrameId = GetOrbitalFrameId();
	cargo->SetFrame(orbFrameId);
	cargo->SetPosition(hitPosOrb + normalOrb * 3.5);

	vector3d ejectDir = normalOrb.NormalizedSafe();
	const double rx = Pi::rng.Double();
	ejectDir.ArbRotate(vector3d(rx, 1.0 - rx, 0.0), Pi::rng.Double(-0.35, 0.35));
	cargo->SetVelocity(ejectDir * Pi::rng.Double(12.0, 28.0));

	Pi::game->GetSpace()->AddBody(cargo);
	SfxManager::Add(cargo, TYPE_DAMAGE);
}

bool RingField::TraceRay(FrameId rayFrameId, const vector3d &startPos, const vector3d &dir, double maxLen, bool isMining, double &outHitDist)
{
	const SystemBody *sbody = m_planet ? m_planet->GetSystemBody() : nullptr;
	if (!sbody || !sbody->HasRings() || maxLen <= 0.0)
		return false;

	const vector3d normDir = dir.NormalizedSafe();
	if (normDir.LengthSqr() < 0.5)
		return false;

	const FrameId orbFrameId = GetOrbitalFrameId();
	vector3d startOrb = startPos;
	vector3d dirOrb = normDir;
	if (rayFrameId != orbFrameId) {
		Frame *rf = Frame::GetFrame(rayFrameId);
		if (!rf)
			return false;
		const matrix3x3d rToOrb = rf->GetOrientRelTo(orbFrameId);
		startOrb = rToOrb * startPos + rf->GetPositionRelTo(orbFrameId);
		dirOrb = (rToOrb * normDir).NormalizedSafe();
	}

	const vector3d planetPosOrb = m_planet->GetPositionRelTo(orbFrameId);
	const vector3d startRing = m_axialRot.Transpose() * (startOrb - planetPosOrb);
	const vector3d dirRing = m_axialRot.Transpose() * dirOrb;
	const vector3d endRing = startRing + dirRing * maxLen;

	const double minY = std::min(startRing.y, endRing.y);
	const double maxY = std::max(startRing.y, endRing.y);
	if (minY > 900.0 || maxY < -900.0)
		return false;

	const RingStyle &rings = sbody->GetRings();
	const double minR = rings.minRadius.ToDouble() * m_planetRadius - 900.0;
	const double maxR = rings.maxRadius.ToDouble() * m_planetRadius + 900.0;
	const double rStart = std::hypot(startRing.x, startRing.z);
	const double rEnd = std::hypot(endRing.x, endRing.z);
	if (std::min(rStart, rEnd) > maxR && std::max(rStart, rEnd) > maxR) {
		if (startRing.x * endRing.x > 0 && startRing.z * endRing.z > 0)
			return false;
	}
	if (std::max(rStart, rEnd) < minR)
		return false;

	std::vector<RockInstance> candidates;
	candidates.reserve(64);

	auto gatherAlongSegment = [&](double cellSize, RockTier tier) {
		int64_t x0 = FloorCell(std::min(startRing.x, endRing.x), cellSize) - 1;
		int64_t x1 = FloorCell(std::max(startRing.x, endRing.x), cellSize) + 1;
		int64_t z0 = FloorCell(std::min(startRing.z, endRing.z), cellSize) - 1;
		int64_t z1 = FloorCell(std::max(startRing.z, endRing.z), cellSize) + 1;
		x0 = std::max(x0, x1 - 30);
		z0 = std::max(z0, z1 - 30);
		for (int64_t gz = z0; gz <= z1; ++gz) {
			for (int64_t gx = x0; gx <= x1; ++gx) {
				GatherCellRocks(gx, gz, cellSize, tier, candidates);
			}
		}
	};

	if (std::abs(startRing.y) < 1400.0)
		gatherAlongSegment(CELL_MICRO, RockTier::MICRO);
	gatherAlongSegment(CELL_FINE, RockTier::FINE);
	gatherAlongSegment(CELL_COARSE, RockTier::COARSE);

	bool hit = false;
	double bestT = maxLen;
	RockInstance bestRock{};

	for (const RockInstance &rock : candidates) {
		auto depIt = m_depletedYield.find(rock.id);
		if (depIt != m_depletedYield.end() && depIt->second <= 0.0f)
			continue;

		double t = 0.0;
		if (RaySphereIntersect(startRing, dirRing, rock.pos, rock.collRadius, bestT, t)) {
			bestT = t;
			bestRock = rock;
			hit = true;
		}
	}

	if (!hit)
		return false;

	outHitDist = bestT;

	if (isMining) {
		RingBand band;
		const double rHit = std::hypot(bestRock.pos.x, bestRock.pos.z);
		if (rings.TryGetBandAtRadius(rHit / m_planetRadius, band)) {
			float &yield = m_depletedYield.emplace(bestRock.id, 1.0f).first->second;
			if (yield > 0.0f) {
				const float drain = float(0.125 / RingStyle::GetReserveMultiplier(band.reserveGrade));
				yield = std::max(0.0f, yield - drain);

				const vector3d hitRing = startRing + dirRing * bestT;
				const vector3d normalRing = (hitRing - bestRock.pos).NormalizedSafe();
				const vector3d hitOrb = planetPosOrb + (m_axialRot * hitRing);
				const vector3d normalOrb = (m_axialRot * normalRing).NormalizedSafe();
				SpawnMiningFragment(hitOrb, normalOrb, band);

				// Keep yield cache bounded over long mining sessions
				if (m_depletedYield.size() > 4096) {
					m_depletedYield.clear();
				}
			}
		}
	}

	return true;
}
