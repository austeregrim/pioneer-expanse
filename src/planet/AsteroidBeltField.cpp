// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "AsteroidBeltField.h"

#include "Body.h"
#include "Camera.h"
#include "CargoBody.h"
#include "Frame.h"
#include "Game.h"
#include "GameConfig.h"
#include "Json.h"
#include "MathUtil.h"
#include "Pi.h"
#include "Player.h"
#include "Random.h"
#include "Sfx.h"
#include "Ship.h"
#include "Space.h"
#include "collider/CollisionContact.h"
#include "galaxy/StarSystem.h"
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
#include <cstdlib>

namespace {

inline uint64_t SplitMix64(uint64_t x)
{
	x += 0x9E3779B97F4A7C15ULL;
	x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ULL;
	x = (x ^ (x >> 27)) * 0x94D049BB133111EBULL;
	return x ^ (x >> 31);
}

inline uint64_t HashCell3D(int64_t gx, int64_t gy, int64_t gz, uint32_t seed, uint32_t salt)
{
	uint64_t h = SplitMix64(uint64_t(gx) ^ 0xA5A5A5A5A5A5A5A5ULL);
	h ^= SplitMix64(uint64_t(gy) ^ 0x3C3C3C3C3C3C3C3CULL);
	h ^= SplitMix64(uint64_t(gz) + 0x5555555555555555ULL);
	h ^= SplitMix64((uint64_t(seed) << 32) | uint64_t(salt));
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

inline double GetSimTimeNow()
{
	return Pi::game ? Pi::game->GetTime() : 0.0;
}

inline double PositiveFmod(double x, double m)
{
	const double r = std::fmod(x, m);
	return (r < 0.0) ? (r + m) : r;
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

double EvalBeltClusterBoost(const AsteroidBelt &belt, const vector3d &posBelt, const BeltCluster **outBestCluster = nullptr, RingReserveGrade *outGrade = nullptr)
{
	double bestBoost = 1.0;
	for (const BeltCluster &cl : belt.clusters) {
		const vector3d clPos = belt.GetClusterPosInBeltLocal(cl);
		const double dist = (posBelt - clPos).Length();
		const double clRadM = std::max(5000.0, cl.clusterRadiusKm * 1000.0);
		if (dist < clRadM * 1.45) {
			const double t = 1.0 - Smoothstep(clRadM * 0.40, clRadM * 1.45, dist);
			const double boost = 1.0 + (cl.densityBoost - 1.0) * t;
			if (boost > bestBoost) {
				bestBoost = boost;
				if (outBestCluster)
					*outBestCluster = &cl;
				if (outGrade)
					*outGrade = cl.reserveGrade;
			}
		}
	}
	return bestBoost;
}

} // namespace

size_t AsteroidBeltField::CellKeyHash::operator()(const CellKey &k) const noexcept
{
	uint64_t h = SplitMix64(uint64_t(k.gx));
	h ^= SplitMix64(uint64_t(k.gy) ^ 0x517CC1B727220A95ULL);
	h ^= SplitMix64(uint64_t(k.gz) + 0x9E3779B97F4A7C15ULL);
	h ^= SplitMix64((uint64_t(k.beltIdx) << 8) | uint64_t(k.tier));
	return size_t(SplitMix64(h));
}

AsteroidBeltField::AsteroidBeltField(Space *space) :
	m_space(space),
	m_ribbonVerts(Graphics::ATTRIB_POSITION | Graphics::ATTRIB_DIFFUSE),
	m_dustVerts(Graphics::ATTRIB_POSITION | Graphics::ATTRIB_DIFFUSE),
	m_moteVerts(Graphics::ATTRIB_POSITION | Graphics::ATTRIB_DIFFUSE),
	m_headlightVerts(Graphics::ATTRIB_POSITION | Graphics::ATTRIB_DIFFUSE)
{
	m_rockAxisScale.fill(vector3f(1.0f));
	m_iceAxisScale.fill(vector3f(1.0f));
	m_anchorAxisScale.fill(vector3f(1.0f));
	m_anchorIceAxisScale.fill(vector3f(1.0f));
}

AsteroidBeltField::~AsteroidBeltField() = default;

double AsteroidBeltField::GetRenderInterpTime() const
{
	if (!Pi::game)
		return 0.0;
	const double dt = (Pi::game->GetTimeStep() > 0.0f) ? double(Pi::game->GetTimeStep()) : m_lastSimTimeStep;
	return Pi::game->GetTime() - (1.0 - Pi::GetGameTickAlpha()) * dt;
}

void AsteroidBeltField::InitGraphics(Graphics::Renderer *r, int quality, bool enhanced, uint32_t sysSeed)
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
	const int anchorSubdivs = (quality >= 2) ? 5 : 4;
	for (int i = 0; i < NUM_VARIANTS; ++i) {
		m_rockMeshes[i] = BuildRockMesh(r, sysSeed ^ (uint32_t(i) * 7919U + 4099U), i, subdivs, useNormalMap, &m_rockAxisScale[i]);
		m_iceMeshes[i] = BuildIceMesh(r, sysSeed ^ (uint32_t(i) * 104729U + 7919U), i, subdivs, useNormalMap, &m_iceAxisScale[i]);
	}
	for (int i = 0; i < NUM_ANCHOR_VARIANTS; ++i) {
		m_anchorMeshes[i] = BuildAnchorPlanetoidMesh(r, sysSeed ^ (uint32_t(i) * 15485863U + 9187U), i, anchorSubdivs, useNormalMap, &m_anchorAxisScale[i]);
		m_anchorIceMeshes[i] = BuildAnchorIcePlanetoidMesh(r, sysSeed ^ (uint32_t(i) * 32452843U + 1299709U), i, anchorSubdivs, useNormalMap, &m_anchorIceAxisScale[i]);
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
	m_builtSysSeed = sysSeed;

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

std::unique_ptr<Graphics::MeshObject> AsteroidBeltField::BuildRockMesh(Graphics::Renderer *r, uint32_t seed, int variantIdx, int subdivs, bool withTangents, vector3f *outAxisScale) const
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

	// Eroded, rounded boulder silhouettes: ~45% ball-shaped cobbles, ~35% smooth ovoids, ~20% rounded oblongs
	vector3f axisScale;
	const int shapeRoll = variantIdx % 12;
	if (shapeRoll < 5) {
		axisScale = vector3f(float(rng.Double(0.90, 1.12)), float(rng.Double(0.86, 1.06)), float(rng.Double(0.88, 1.10)));
	} else if (shapeRoll < 9) {
		axisScale = vector3f(float(rng.Double(1.12, 1.34)), float(rng.Double(0.78, 0.96)), float(rng.Double(0.86, 1.06)));
	} else {
		axisScale = vector3f(float(rng.Double(1.32, 1.52)), float(rng.Double(0.72, 0.88)), float(rng.Double(0.80, 0.96)));
	}
	if (outAxisScale)
		*outAxisScale = axisScale;

	std::array<vector3d, 4> craterDirs;
	for (int c = 0; c < 4; ++c) {
		craterDirs[c] = vector3d(rng.Double(-1.0, 1.0), rng.Double(-1.0, 1.0), rng.Double(-1.0, 1.0)).NormalizedSafe();
	}

	std::vector<uint8_t> vertShade(verts.size());
	for (size_t i = 0; i < verts.size(); ++i) {
		const vector3d dir = vector3d(verts[i]);
		const vector3d p = dir * 1.1 + noiseOff;
		double disp = 1.0 + 0.14 * noise(p) + 0.045 * noise(p * 1.8);
		for (int c = 0; c < 4; ++c) {
			const double ang = std::acos(Clamp(dir.Dot(craterDirs[c]), -1.0, 1.0));
			const double u = ang / 0.38;
			if (u < 1.0) {
				disp -= 0.11 * std::pow(1.0 - u * u, 1.5);
			}
		}

		verts[i] = vector3f(
			verts[i].x * axisScale.x * float(disp),
			verts[i].y * axisScale.y * float(disp),
			verts[i].z * axisScale.z * float(disp));

		const int shade = Clamp(int(208.0 + 38.0 * noise(p * 1.4)), 145, 255);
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

std::unique_ptr<Graphics::MeshObject> AsteroidBeltField::BuildIceMesh(Graphics::Renderer *r, uint32_t seed, int variantIdx, int subdivs, bool withTangents, vector3f *outAxisScale) const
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
	if (outAxisScale)
		*outAxisScale = axisScale;

	struct CleavePlane {
		vector3d n;
		double d;
	};
	std::array<CleavePlane, 12> planes;
	for (size_t k = 0; k < planes.size(); ++k) {
		planes[k].n = vector3d(rng.Double(-1.0, 1.0), rng.Double(-1.0, 1.0), rng.Double(-1.0, 1.0)).NormalizedSafe();
		planes[k].d = rng.Double(0.74, 0.96);
	}

	std::vector<double> dustMasks(verts.size(), 0.0);
	std::vector<Color> vertCol(verts.size());
	for (size_t i = 0; i < verts.size(); ++i) {
		const vector3d dir = vector3d(verts[i]);
		double rFaceted = 1.25;
		for (const CleavePlane &pl : planes) {
			const double nd = dir.Dot(pl.n);
			if (nd > 0.12) {
				rFaceted = std::min(rFaceted, pl.d / nd);
			}
		}
		rFaceted = Clamp(rFaceted, 0.65, 1.18);

		const double rRoundedDusty = 0.92 + 0.10 * noise(dir * 1.15 + dustOff);
		const double dustMask = Smoothstep(-0.12, 0.35, noise(dir * 1.05 + dustOff));
		dustMasks[i] = dustMask;

		const double disp = rFaceted * (1.0 - dustMask) + rRoundedDusty * dustMask;
		verts[i] = vector3f(
			verts[i].x * axisScale.x * float(disp),
			verts[i].y * axisScale.y * float(disp),
			verts[i].z * axisScale.z * float(disp));

		// Crisp pale-blue facets vs slightly warmer/muted snow-dusted sides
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

double AsteroidBeltField::AnchorShapeDesc::EvalDisp(const vector3d &dir, double *outCraterShade, double *outDustMask) const
{
	double craterShade = 0.0;
	double dustMask = 0.0;
	double disp = 1.0;

	if (!isIcy) {
		const vector3d p = dir * 0.85 + noiseOff;
		disp = (1.0 + taperX * dir.x) + 0.14 * noise(p) + 0.045 * noise(p * 1.7);
		for (int c = 0; c < craterCount; ++c) {
			const AnchorCrater &cr = craters[c];
			const double dot = Clamp(dir.Dot(cr.dir), -1.0, 1.0);
			const double ang = std::acos(dot);
			const double u = ang / cr.angRad;
			if (u < 1.38) {
				if (u < 1.0) {
					const double bowl = std::pow(1.0 - u * u, 1.6);
					disp -= cr.depth * bowl;
					craterShade -= 28.0 * bowl;
				}
				if (u > 0.78) {
					const double rim = std::exp(-std::pow((u - 1.04) / 0.14, 2.0));
					disp += cr.depth * 0.22 * rim;
					craterShade += 14.0 * rim;
				}
			}
		}
	} else {
		double rFaceted = 1.25;
		for (int k = 0; k < planeCount; ++k) {
			const AnchorCleavePlane &pl = planes[k];
			const double nd = dir.Dot(pl.n);
			if (nd > 0.12)
				rFaceted = std::min(rFaceted, pl.d / nd);
		}
		rFaceted = Clamp(rFaceted, 0.68, 1.18);

		const vector3d p = dir * 0.95 + noiseOff;
		double rDusty = 0.94 + 0.12 * noise(p) + 0.04 * noise(p * 1.8);
		for (int c = 0; c < craterCount; ++c) {
			const AnchorCrater &cr = craters[c];
			const double dot = Clamp(dir.Dot(cr.dir), -1.0, 1.0);
			const double ang = std::acos(dot);
			const double u = ang / cr.angRad;
			if (u < 1.35) {
				if (u < 1.0) {
					const double bowl = std::pow(1.0 - u * u, 1.5);
					rDusty -= cr.depth * bowl;
					craterShade -= 18.0 * bowl;
				}
				if (u > 0.78) {
					const double rim = std::exp(-std::pow((u - 1.04) / 0.14, 2.0));
					rDusty += cr.depth * 0.18 * rim;
					craterShade += 9.0 * rim;
				}
			}
		}
		dustMask = Smoothstep(-0.14, 0.36, noise(dir * 1.05 + noiseOff * 0.5));
		disp = rFaceted * (1.0 - dustMask) + rDusty * dustMask;
	}

	if (outCraterShade)
		*outCraterShade = craterShade;
	if (outDustMask)
		*outDustMask = dustMask;
	return disp;
}

vector3d AsteroidBeltField::AnchorShapeDesc::EvalPoint(const vector3d &dir, double scaleM) const
{
	const double disp = EvalDisp(dir);
	return vector3d(
		dir.x * double(axisScale.x) * disp,
		dir.y * double(axisScale.y) * disp,
		dir.z * double(axisScale.z) * disp) * scaleM;
}

void AsteroidBeltField::AnchorShapeDesc::EvalSurfaceAndNormal(const vector3d &pLocal, double scaleM, vector3d &outSurfLocal, vector3d &outNormalLocal) const
{
	const vector3d u = vector3d(
		pLocal.x / std::max(0.1, double(axisScale.x)),
		pLocal.y / std::max(0.1, double(axisScale.y)),
		pLocal.z / std::max(0.1, double(axisScale.z))).NormalizedSafe();
	const vector3d dir = (u.LengthSqr() > 0.5) ? u : vector3d(0.0, 1.0, 0.0);

	outSurfLocal = EvalPoint(dir, scaleM);

	const vector3d ref = (std::abs(dir.y) < 0.9) ? vector3d(0.0, 1.0, 0.0) : vector3d(1.0, 0.0, 0.0);
	const vector3d t1 = dir.Cross(ref).NormalizedSafe();
	const vector3d t2 = dir.Cross(t1).NormalizedSafe();
	constexpr double eps = 0.004;
	const vector3d p1 = EvalPoint((dir + t1 * eps).Normalized(), scaleM);
	const vector3d p2 = EvalPoint((dir + t2 * eps).Normalized(), scaleM);
	vector3d n = (p1 - outSurfLocal).Cross(p2 - outSurfLocal).NormalizedSafe();
	if (n.LengthSqr() < 0.5)
		n = dir;
	if (n.Dot(dir) < 0.0)
		n = -n;
	outNormalLocal = n;
}

AsteroidBeltField::AnchorShapeDesc AsteroidBeltField::BuildAnchorShapeDesc(uint32_t seed, int variantIdx, bool isIcy)
{
	AnchorShapeDesc desc;
	desc.isIcy = isIcy;
	Random rng(seed);
	desc.noiseOff = vector3d(rng.Double(0.0, 256.0), rng.Double(0.0, 256.0), rng.Double(0.0, 256.0));

	if (!isIcy) {
		switch (variantIdx % 4) {
		case 0:
			desc.axisScale = vector3f(float(rng.Double(1.42, 1.62)), float(rng.Double(0.64, 0.76)), float(rng.Double(0.76, 0.90)));
			desc.taperX = rng.Double(0.14, 0.24);
			break;
		case 1:
			desc.axisScale = vector3f(float(rng.Double(1.48, 1.68)), float(rng.Double(0.60, 0.72)), float(rng.Double(0.72, 0.86)));
			desc.taperX = rng.Double(-0.20, -0.10);
			break;
		case 2:
			desc.axisScale = vector3f(float(rng.Double(1.14, 1.30)), float(rng.Double(0.78, 0.90)), float(rng.Double(0.96, 1.12)));
			desc.taperX = rng.Double(-0.06, 0.06);
			break;
		default:
			desc.axisScale = vector3f(float(rng.Double(1.28, 1.46)), float(rng.Double(0.70, 0.82)), float(rng.Double(0.84, 0.98)));
			desc.taperX = rng.Double(0.10, 0.20);
			break;
		}
		desc.craterCount = 48;
		for (int c = 0; c < desc.craterCount; ++c) {
			desc.craters[c].dir = vector3d(rng.Double(-1.0, 1.0), rng.Double(-1.0, 1.0), rng.Double(-1.0, 1.0)).NormalizedSafe();
			if (c < 4) {
				desc.craters[c].angRad = rng.Double(0.28, 0.44);
				desc.craters[c].depth = rng.Double(0.065, 0.11);
			} else if (c < 16) {
				desc.craters[c].angRad = rng.Double(0.11, 0.22);
				desc.craters[c].depth = rng.Double(0.035, 0.075);
			} else {
				desc.craters[c].angRad = rng.Double(0.045, 0.095);
				desc.craters[c].depth = rng.Double(0.018, 0.042);
			}
		}
	} else {
		desc.axisScale = vector3f(
			float(rng.Double(1.15, 1.48)),
			float(rng.Double(0.68, 0.88)),
			float(rng.Double(0.82, 1.05)));
		desc.planeCount = 14;
		for (int k = 0; k < desc.planeCount; ++k) {
			desc.planes[k].n = vector3d(rng.Double(-1.0, 1.0), rng.Double(-1.0, 1.0), rng.Double(-1.0, 1.0)).NormalizedSafe();
			desc.planes[k].d = rng.Double(0.76, 0.96);
		}
		desc.craterCount = 28;
		for (int c = 0; c < desc.craterCount; ++c) {
			desc.craters[c].dir = vector3d(rng.Double(-1.0, 1.0), rng.Double(-1.0, 1.0), rng.Double(-1.0, 1.0)).NormalizedSafe();
			desc.craters[c].angRad = (c < 4) ? rng.Double(0.22, 0.36) : rng.Double(0.06, 0.14);
			desc.craters[c].depth = (c < 4) ? rng.Double(0.05, 0.09) : rng.Double(0.02, 0.045);
		}
	}
	return desc;
}

const AsteroidBeltField::AnchorShapeDesc &AsteroidBeltField::GetAnchorShape(uint32_t sysSeed, int variantIdx, bool isIcy) const
{
	if (!m_shapesBuilt || m_shapeSysSeed != sysSeed) {
		for (int i = 0; i < NUM_ANCHOR_VARIANTS; ++i) {
			m_anchorShapes[i] = BuildAnchorShapeDesc(sysSeed ^ (uint32_t(i) * 15485863U + 9187U), i, false);
			m_anchorIceShapes[i] = BuildAnchorShapeDesc(sysSeed ^ (uint32_t(i) * 32452843U + 1299709U), i, true);
		}
		m_shapeSysSeed = sysSeed;
		m_shapesBuilt = true;
	}
	const int idx = Clamp(variantIdx, 0, NUM_ANCHOR_VARIANTS - 1);
	return isIcy ? m_anchorIceShapes[idx] : m_anchorShapes[idx];
}

std::unique_ptr<Graphics::MeshObject> AsteroidBeltField::BuildAnchorPlanetoidMesh(Graphics::Renderer *r, uint32_t seed, int variantIdx, int subdivs, bool withTangents, vector3f *outAxisScale) const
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

	const int clampedSubdivs = std::clamp(subdivs, 1, 5);
	for (int s = 0; s < clampedSubdivs; ++s) {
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

	const AnchorShapeDesc shape = BuildAnchorShapeDesc(seed, variantIdx, false);
	const vector3d &noiseOff = shape.noiseOff;
	const vector3f &axisScale = shape.axisScale;
	if (outAxisScale)
		*outAxisScale = axisScale;

	std::vector<Color> vertCol(verts.size());
	for (size_t i = 0; i < verts.size(); ++i) {
		const vector3d dir = vector3d(verts[i]);
		double craterShade = 0.0;
		const double disp = shape.EvalDisp(dir, &craterShade, nullptr);

		verts[i] = vector3f(
			verts[i].x * axisScale.x * float(disp),
			verts[i].y * axisScale.y * float(disp),
			verts[i].z * axisScale.z * float(disp));

		const double mottle = noise(dir * 2.2 + noiseOff * 0.5);
		const double mineral = noise(dir * 3.6 - noiseOff * 0.3);
		const double baseLuma = Clamp(206.0 + 18.0 * mottle + craterShade, 128.0, 248.0);
		const int crR = Clamp(int(baseLuma * (1.01 + 0.04 * mineral)), 110, 255);
		const int crG = Clamp(int(baseLuma * (0.99 + 0.01 * mineral)), 110, 255);
		const int crB = Clamp(int(baseLuma * (0.97 - 0.04 * mineral)), 110, 255);
		vertCol[i] = Color(uint8_t(crR), uint8_t(crG), uint8_t(crB), 255);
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
		constexpr float UV_SCALE = 2.6f;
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
					va.Add(verts[vIdx], vertCol[vIdx], smoothNorms[vIdx], projectTriUV(verts[vIdx], domAxis), tang);
				}
				indices.push_back(uint16_t(mapped));
			}
		}
	} else {
		for (size_t i = 0; i < verts.size(); ++i) {
			va.Add(verts[i], vertCol[i], smoothNorms[i]);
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

std::unique_ptr<Graphics::MeshObject> AsteroidBeltField::BuildAnchorIcePlanetoidMesh(Graphics::Renderer *r, uint32_t seed, int variantIdx, int subdivs, bool withTangents, vector3f *outAxisScale) const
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

	const int clampedSubdivs = std::clamp(subdivs, 1, 5);
	for (int s = 0; s < clampedSubdivs; ++s) {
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

	const AnchorShapeDesc shape = BuildAnchorShapeDesc(seed, variantIdx, true);
	const vector3f &axisScale = shape.axisScale;
	if (outAxisScale)
		*outAxisScale = axisScale;

	std::vector<double> dustMasks(verts.size(), 0.0);
	std::vector<Color> vertCol(verts.size());
	for (size_t i = 0; i < verts.size(); ++i) {
		const vector3d dir = vector3d(verts[i]);
		double craterShade = 0.0;
		double dustMask = 0.0;
		const double disp = shape.EvalDisp(dir, &craterShade, &dustMask);
		dustMasks[i] = dustMask;

		verts[i] = vector3f(
			verts[i].x * axisScale.x * float(disp),
			verts[i].y * axisScale.y * float(disp),
			verts[i].z * axisScale.z * float(disp));

		const double luma = Clamp(222.0 + craterShade * dustMask, 165.0, 250.0);
		const uint8_t cr = uint8_t(Clamp(int(luma * (0.94 + 0.05 * dustMask)), 160, 250));
		const uint8_t cg = uint8_t(Clamp(int(luma * (0.98 + 0.01 * dustMask)), 170, 252));
		const uint8_t cb = uint8_t(Clamp(int(luma * (1.04 - 0.06 * dustMask)), 180, 255));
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
		constexpr float UV_SCALE = 2.6f;
		if (domAxis == 0)
			return vector2f(v.z, v.y) * UV_SCALE;
		if (domAxis == 1)
			return vector2f(v.x, v.z) * UV_SCALE;
		return vector2f(v.x, v.y) * UV_SCALE;
	};

	std::vector<uint16_t> indices;
	indices.reserve(tris.size() * 3);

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
				const double dm = dustMasks[vIdx];
				const float faceWeight = (dm < 0.42) ? float(1.0 - dm * 1.5) : 0.0f;
				const vector3f nrm = (faceNormal * faceWeight + smoothNorms[vIdx] * (1.0f - faceWeight)).NormalizedSafe();
				mapped = int(va.GetNumVerts());
				if (withTangents) {
					vector3f tang = (tAxis - nrm * nrm.Dot(tAxis)).NormalizedSafe();
					if (tang.LengthSqr() < 0.01f)
						tang = vector3f(0.0f, 1.0f, 0.0f);
					va.Add(verts[vIdx], vertCol[vIdx], nrm, projectTriUV(verts[vIdx], domAxis), tang);
				} else {
					va.Add(verts[vIdx], vertCol[vIdx], nrm);
				}
			}
			indices.push_back(uint16_t(mapped));
		}
	}

	Graphics::IndexBuffer *idxBuf = r->CreateIndexBuffer(Uint32(indices.size()), Graphics::BUFFER_USAGE_STATIC, Graphics::INDEX_BUFFER_16BIT);
	Uint16 *idxPtr = idxBuf->Map16(Graphics::BUFFER_MAP_WRITE);
	std::copy(indices.begin(), indices.end(), idxPtr);
	idxBuf->Unmap();

	return std::unique_ptr<Graphics::MeshObject>(r->CreateMeshObjectFromArray(&va, idxBuf));
}

Color AsteroidBeltField::ComputeRockColor(const AsteroidBelt &belt, uint64_t seed) const
{
	uint64_t s = seed;
	const double tone = NextRand01(s);
	const double tint = NextRand01(s);
	const Color bc = belt.baseColor;
	double r = bc.r;
	double g = bc.g;
	double b = bc.b;

	switch (belt.composition) {
	case RingComposition::ICE_WATER:
		r = 0.68 * r + 0.32 * (190.0 + 55.0 * tone);
		g = 0.68 * g + 0.32 * (205.0 + 45.0 * tone);
		b = 0.68 * b + 0.32 * (222.0 + 32.0 * tone);
		break;
	case RingComposition::ICE_AMMONIA_METHANE:
		r = 0.72 * r + 0.28 * (128.0 + 62.0 * tone);
		g = 0.72 * g + 0.28 * (142.0 + 58.0 * tone);
		b = 0.72 * b + 0.28 * (170.0 + 60.0 * tone);
		break;
	case RingComposition::ROCKY_SILICATE:
		r = 0.25 * r + 0.75 * (112.0 + 48.0 * tone + 10.0 * tint);
		g = 0.25 * g + 0.75 * (108.0 + 46.0 * tone);
		b = 0.25 * b + 0.75 * (104.0 + 44.0 * tone - 8.0 * tint);
		break;
	case RingComposition::METAL_RICH:
		r = 0.28 * r + 0.72 * (118.0 + 54.0 * tone);
		g = 0.28 * g + 0.72 * (118.0 + 52.0 * tone);
		b = 0.28 * b + 0.72 * (124.0 + 54.0 * tone);
		break;
	case RingComposition::METALLIC_PRECIOUS:
		if (tint > 0.66) {
			r = 0.55 * r + 0.45 * (195.0 + 48.0 * tone);
			g = 0.55 * g + 0.45 * (174.0 + 48.0 * tone);
			b = 0.55 * b + 0.45 * (122.0 + 50.0 * tone);
		} else {
			r = 0.58 * r + 0.42 * (152.0 + 68.0 * tone);
			g = 0.58 * g + 0.42 * (158.0 + 68.0 * tone);
			b = 0.58 * b + 0.42 * (170.0 + 66.0 * tone);
		}
		break;
	}

	return Color(
		uint8_t(Clamp(int(r), 42, 255)),
		uint8_t(Clamp(int(g), 42, 255)),
		uint8_t(Clamp(int(b), 42, 255)),
		255);
}

const std::vector<AsteroidBeltField::RockInstance> &AsteroidBeltField::GetOrBuildClusterPocket(const AsteroidBelt &belt, uint32_t beltIdx, uint32_t clIdx) const
{
	const uint64_t key = (uint64_t(beltIdx) << 32) | uint64_t(clIdx);
	auto it = m_clusterPocketCache.find(key);
	if (it != m_clusterPocketCache.end())
		return it->second;

	std::vector<RockInstance> rocks;
	if (clIdx < belt.clusters.size()) {
		const BeltCluster &cl = belt.clusters[clIdx];
		const vector3d clPos = belt.GetClusterPosInBeltLocal(cl);
		const double rockHalfThickM = GetRockHalfThicknessM(belt);
		const double outerR = std::max(cl.anchorRadiusM * 1.45 + 1500.0, cl.clusterRadiusKm * 1000.0);
		const double innerR = cl.anchorRadiusM * 1.28;
		const double rSpan = std::max(500.0, outerR - innerR);

		const double sizeFactor = Clamp(outerR / 14000.0, 0.55, 1.45);
		const int count = Clamp(int(std::round(820.0 * sizeFactor * Clamp(belt.opticalDepth, 0.65, 1.35))), 450, 1350);
		rocks.reserve(size_t(count));

		uint64_t state = SplitMix64(uint64_t(cl.seed) ^ (uint64_t(belt.seed) << 17) ^ 0xA4C02E1ULL);
		for (int i = 0; i < count; ++i) {
			const double uR = NextRand01(state);
			const double rad = innerR + std::pow(uR, 1.12) * rSpan;
			const double ang = NextRand01(state) * (2.0 * M_PI);
			const double uY = NextRand01(state) * 2.0 - 1.0;
			const double dy = (uY * std::abs(uY)) * rockHalfThickM;
			const vector3d pos = clPos + vector3d(rad * std::cos(ang), dy, rad * std::sin(ang));

			const double tierRoll = NextRand01(state);
			RockTier tier = RockTier::SMALL;
			double scale = 8.0;
			if (tierRoll < 0.34) {
				tier = RockTier::PEBBLE;
				scale = 1.5 + NextRand01(state) * 3.5;
			} else if (tierRoll < 0.72) {
				tier = RockTier::SMALL;
				scale = 5.0 + std::pow(NextRand01(state), 1.5) * 13.0;
			} else if (tierRoll < 0.93) {
				tier = RockTier::MEDIUM;
				scale = 18.0 + std::pow(NextRand01(state), 1.6) * 32.0;
			} else {
				tier = RockTier::LARGE;
				scale = 50.0 + std::pow(NextRand01(state), 1.5) * 85.0;
			}

			const uint64_t rockId = SplitMix64(uint64_t(cl.id) ^ (uint64_t(i) * 0x9E3779B97F4A7C15ULL) ^ 0x51C0FFEEULL);
			vector3d axis(NextRand01(state) * 2.0 - 1.0, NextRand01(state) * 2.0 - 1.0, NextRand01(state) * 2.0 - 1.0);
			if (axis.LengthSqr() < 1e-4)
				axis = vector3d(0.0, 1.0, 0.0);
			else
				axis.Normalize();

			RockInstance inst;
			inst.id = rockId;
			inst.pos = pos;
			inst.posView = vector3d::Zero;
			inst.scale = scale;
			inst.collRadius = scale * 0.92;
			inst.spinAxis = axis;
			inst.spinRate = (NextRand01(state) - 0.5) * ((tier >= RockTier::LARGE) ? 0.08 : 0.24);
			inst.phase = NextRand01(state) * (2.0 * M_PI);
			inst.color = ComputeRockColor(belt, rockId);
			inst.variant = (tier >= RockTier::LARGE)
				? uint8_t(4 + (rockId % uint64_t(NUM_VARIANTS - 4)))
				: uint8_t(rockId % uint64_t(NUM_VARIANTS));
			inst.tier = tier;
			rocks.push_back(inst);
		}
	}

	return m_clusterPocketCache.emplace(key, std::move(rocks)).first->second;
}

const AsteroidBeltField::SparsePocket &AsteroidBeltField::GetOrBuildSparsePocket(const AsteroidBelt &belt, uint32_t beltIdx, int64_t gx, int64_t gy, int64_t gz, bool isMediumCluster) const
{
	const uint8_t tierTag = isMediumCluster ? 1 : 0;
	const CellKey key{ gx, gy, gz, beltIdx, tierTag };
	auto it = m_cellCache.find(key);
	if (it != m_cellCache.end()) {
		m_lruList.splice(m_lruList.begin(), m_lruList, it->second.lruIt);
		return it->second.pocket;
	}

	if (m_cellCache.size() >= MAX_CACHED_CELLS) {
		const CellKey &evictKey = m_lruList.back();
		m_cellCache.erase(evictKey);
		m_lruList.pop_back();
	}

	SparsePocket pocket;
	const double cellSize = isMediumCluster ? CELL_MEDIUM_CLUSTER : CELL_LONE_POCKET;
	const double dustHalfThickM = GetDustHalfThicknessM(belt);
	const double rockHalfThickM = GetRockHalfThicknessM(belt);
	const double cy = (double(gy) + 0.5) * cellSize;

	if (std::abs(cy) <= dustHalfThickM * (isMediumCluster ? 0.65 : 0.70) + cellSize * 0.5) {
		const uint32_t salt = isMediumCluster ? 0xC1057E2ULL : 0x10AE1ULL;
		uint64_t state = HashCell3D(gx, gy, gz, belt.seed, salt);
		const double occProb = isMediumCluster ? 0.22 : 0.14;
		if (NextRand01(state) < occProb) {
			const double px = (double(gx) + 0.18 + 0.64 * NextRand01(state)) * cellSize;
			const double pz = (double(gz) + 0.18 + 0.64 * NextRand01(state)) * cellSize;
			const double py = (NextRand01(state) * 2.0 - 1.0) * std::min(dustHalfThickM * 0.35, 25000.0);
			const vector3d center(px, py, pz);

			const double torusDens = EvaluateTorusDensity(belt, center);
			if (torusDens >= (isMediumCluster ? 0.12 : 0.08)) {
				pocket.occupied = true;
				pocket.center = center;
				pocket.radius = isMediumCluster
					? (2000.0 + NextRand01(state) * 3500.0)
					: (400.0 + NextRand01(state) * 1400.0);

				const int count = isMediumCluster
					? (40 + int(NextRand01(state) * 61.0))
					: (3 + int(NextRand01(state) * 8.0));
				pocket.rocks.reserve(size_t(count));

				const double pocketHalfY = isMediumCluster ? rockHalfThickM : std::min(180.0, rockHalfThickM);
				for (int i = 0; i < count; ++i) {
					const double uR = NextRand01(state);
					const double rad = std::pow(uR, 0.75) * pocket.radius;
					const double ang = NextRand01(state) * (2.0 * M_PI);
					const double uY = NextRand01(state) * 2.0 - 1.0;
					const double dy = (uY * std::abs(uY)) * pocketHalfY;
					const vector3d rPos = center + vector3d(rad * std::cos(ang), dy, rad * std::sin(ang));

					const double rScale = NextRand01(state);
					RockTier tier = RockTier::SMALL;
					double scale = 6.0;
					if (isMediumCluster) {
						if (rScale < 0.35) {
							tier = RockTier::PEBBLE;
							scale = 1.5 + NextRand01(state) * 3.5;
						} else if (rScale < 0.75) {
							tier = RockTier::SMALL;
							scale = 5.0 + std::pow(NextRand01(state), 1.5) * 14.0;
						} else if (rScale < 0.94) {
							tier = RockTier::MEDIUM;
							scale = 19.0 + std::pow(NextRand01(state), 1.6) * 36.0;
						} else {
							tier = RockTier::LARGE;
							scale = 55.0 + std::pow(NextRand01(state), 1.6) * 55.0;
						}
					} else {
						if (rScale < 0.55) {
							tier = RockTier::SMALL;
							scale = 2.0 + std::pow(NextRand01(state), 1.5) * 11.0;
						} else {
							tier = RockTier::MEDIUM;
							scale = 13.0 + std::pow(NextRand01(state), 1.7) * 32.0;
						}
					}

					const uint64_t rockId = SplitMix64(HashCell3D(gx, gy, gz, belt.seed ^ (beltIdx * 131U), (uint32_t(tierTag) << 16) + uint32_t(i)));
					vector3d axis(NextRand01(state) * 2.0 - 1.0, NextRand01(state) * 2.0 - 1.0, NextRand01(state) * 2.0 - 1.0);
					if (axis.LengthSqr() < 1e-4)
						axis = vector3d(0.0, 1.0, 0.0);
					else
						axis.Normalize();

					RockInstance inst;
					inst.id = rockId;
					inst.pos = rPos;
					inst.posView = vector3d::Zero;
					inst.scale = scale;
					inst.collRadius = scale * 0.92;
					inst.spinAxis = axis;
					inst.spinRate = (NextRand01(state) - 0.5) * ((tier >= RockTier::LARGE) ? 0.08 : 0.24);
					inst.phase = NextRand01(state) * (2.0 * M_PI);
					inst.color = ComputeRockColor(belt, rockId);
					inst.variant = (tier >= RockTier::LARGE)
						? uint8_t(4 + (rockId % uint64_t(NUM_VARIANTS - 4)))
						: uint8_t(rockId % uint64_t(NUM_VARIANTS));
					inst.tier = tier;
					pocket.rocks.push_back(inst);
				}
			}
		}
	}

	m_lruList.push_front(key);
	CachedCell entry{ std::move(pocket), m_lruList.begin() };
	return m_cellCache.emplace(key, std::move(entry)).first->second.pocket;
}

AsteroidBeltField::BeltProximityInfo AsteroidBeltField::EvaluateProximity(FrameId frameId, const vector3d &pos) const
{
	BeltProximityInfo info;
	if (!m_space || !m_space->GetStarSystem() || !frameId.valid())
		return info;

	const double tNow = GetSimTimeNow();
	const StarSystem *sys = m_space->GetStarSystem().Get();
	const auto &belts = sys->GetAsteroidBelts();
	for (const AsteroidBelt &belt : belts) {
		const FrameId hostFrameId = m_space->ResolveBeltHostFrame(belt);
		if (!hostFrameId.valid())
			continue;

		vector3d posHost = pos;
		if (frameId != hostFrameId) {
			Frame *f = Frame::GetFrame(frameId);
			if (!f)
				continue;
			posHost = f->GetOrientRelTo(hostFrameId) * pos + f->GetPositionRelTo(hostFrameId);
		}

		const double hostMassKg = AsteroidBelt::ResolveHostMassKg(sys, belt);
		const vector3d posBelt = belt.GetPlaneOrientationAtTime(tNow, hostMassKg).Transpose() * posHost;
		const double torusDens = EvaluateTorusDensity(belt, posBelt);

		const BeltCluster *cl = nullptr;
		RingReserveGrade clGrade = belt.reserveGrade;
		const double boost = EvalBeltClusterBoost(belt, posBelt, &cl, &clGrade);
		const double immersion = Clamp(torusDens * (cl ? 1.0 : 0.85) + (cl ? 0.35 * (boost - 1.0) : 0.0), 0.0, 1.0);
		if (immersion <= 0.0 && !cl)
			continue;

		if (immersion > info.immersion || cl) {
			info.inBelt = (torusDens > 0.05) || (cl != nullptr);
			info.inCluster = (cl != nullptr);
			info.isIcy = AsteroidBelt::IsIcyComposition(belt.composition);
			info.immersion = std::max(info.immersion, immersion);
			info.beltId = belt.id;
			info.beltName = belt.name;
			info.clusterName = cl ? cl->name : std::string();
			info.composition = belt.composition;
			info.reserveGrade = cl ? clGrade : belt.reserveGrade;
			info.beltType = belt.beltType;
		}
	}

	return info;
}

bool AsteroidBeltField::ComputeLocalBeltOrbitalVelocity(FrameId frameId, const vector3d &pos, vector3d &outVelInFrame) const
{
	if (!m_space || !m_space->GetStarSystem() || !frameId.valid())
		return false;

	const double tNow = GetSimTimeNow();
	const StarSystem *sys = m_space->GetStarSystem().Get();
	for (const AsteroidBelt &belt : sys->GetAsteroidBelts()) {
		if (m_space->ResolveBeltHostFrame(belt) != frameId)
			continue;

		const double hostMassKg = AsteroidBelt::ResolveHostMassKg(sys, belt);
		const vector3d posBelt = belt.GetPlaneOrientationAtTime(tNow, hostMassKg).Transpose() * pos;
		if (EvaluateTorusDensity(belt, posBelt) > 0.0) {
			outVelInFrame = belt.GetPointVelInHostFrame(posBelt, tNow, hostMassKg);
			return true;
		}
		for (const BeltCluster &cl : belt.clusters) {
			const double clRad = std::max(50000.0, cl.clusterRadiusKm * 1000.0 + 50000.0);
			if ((posBelt - belt.GetClusterPosInBeltLocal(cl)).LengthSqr() <= clRad * clRad) {
				outVelInFrame = belt.GetPointVelInHostFrame(posBelt, tNow, hostMassKg);
				return true;
			}
		}
	}
	return false;
}

vector3d AsteroidBeltField::FindSafeDropPosition(FrameId hostFrameId, const vector3d &desiredPosHost, double clearanceRadiusM) const
{
	if (!m_space || !m_space->GetStarSystem())
		return desiredPosHost;

	const double tNow = GetSimTimeNow();
	const StarSystem *sys = m_space->GetStarSystem().Get();
	const auto &belts = sys->GetAsteroidBelts();
	for (uint32_t beltIdx = 0; beltIdx < belts.size(); ++beltIdx) {
		const AsteroidBelt &belt = belts[beltIdx];
		if (m_space->ResolveBeltHostFrame(belt) != hostFrameId)
			continue;

		const double hostMassKg = AsteroidBelt::ResolveHostMassKg(sys, belt);
		const matrix3x3d plane = belt.GetPlaneOrientationAtTime(tNow, hostMassKg);
		vector3d posBelt = plane.Transpose() * desiredPosHost;

		// First push clear of any central anchor planetoid (accounting for triaxial elongation)
		const uint32_t sysSeed = uint32_t(sys->GetSeed());
		for (const BeltCluster &cl : belt.clusters) {
			const vector3d clPos = belt.GetClusterPosInBeltLocal(cl);
			const vector3d delta = posBelt - clPos;
			const bool clIsIcy = AsteroidBelt::IsIcyComposition(cl.composition);
			const int variant = int(cl.seed % uint32_t(NUM_ANCHOR_VARIANTS));
			const AnchorShapeDesc &shape = GetAnchorShape(sysSeed, variant, clIsIcy);
			const double maxAxis = std::max({ double(shape.axisScale.x), double(shape.axisScale.y), double(shape.axisScale.z) });
			const double effAnchorR = cl.anchorRadiusM * maxAxis * 1.42;
			const double minSafeR = effAnchorR + clearanceRadiusM + 350.0;
			if (delta.LengthSqr() < minSafeR * minSafeR) {
				const vector3d dir = (delta.LengthSqr() > 1.0) ? delta.Normalized() : vector3d(1.0, 0.0, 0.0);
				posBelt = clPos + dir * (effAnchorR + clearanceRadiusM + 500.0);
			}
		}

		std::vector<const RockInstance *> nearby;
		nearby.reserve(128);

		auto gatherNearby = [&]() {
			nearby.clear();
			for (uint32_t clIdx = 0; clIdx < belt.clusters.size(); ++clIdx) {
				const BeltCluster &cl = belt.clusters[clIdx];
				const vector3d clPos = belt.GetClusterPosInBeltLocal(cl);
				const double checkR = cl.clusterRadiusKm * 1000.0 + 2000.0;
				if ((posBelt - clPos).LengthSqr() > checkR * checkR)
					continue;
				for (const RockInstance &rock : GetOrBuildClusterPocket(belt, beltIdx, clIdx)) {
					nearby.push_back(&rock);
				}
			}
			auto collectSparse = [&](double cellSize, bool isMed) {
				const int64_t cx = FloorCell(posBelt.x, cellSize);
				const int64_t cy = FloorCell(posBelt.y, cellSize);
				const int64_t cz = FloorCell(posBelt.z, cellSize);
				for (int64_t dy = -1; dy <= 1; ++dy) {
					for (int64_t dz = -1; dz <= 1; ++dz) {
						for (int64_t dx = -1; dx <= 1; ++dx) {
							const SparsePocket &p = GetOrBuildSparsePocket(belt, beltIdx, cx + dx, cy + dy, cz + dz, isMed);
							if (!p.occupied)
								continue;
							const double checkR = p.radius + 2000.0;
							if ((posBelt - p.center).LengthSqr() > checkR * checkR)
								continue;
							for (const RockInstance &rock : p.rocks)
								nearby.push_back(&rock);
						}
					}
				}
			};
			collectSparse(CELL_LONE_POCKET, false);
			collectSparse(CELL_MEDIUM_CLUSTER, true);
		};

		for (int attempt = 0; attempt < 16; ++attempt) {
			gatherNearby();
			bool clear = true;
			for (const RockInstance *rock : nearby) {
				const vector3d delta = posBelt - rock->pos;
				const double minSep = rock->collRadius + clearanceRadiusM;
				const double distSq = delta.LengthSqr();
				if (distSq < minSep * minSep) {
					const double dist = std::sqrt(distSq);
					const vector3d dir = (dist > 0.1) ? (delta / dist) : vector3d(0.0, 1.0, 0.0);
					posBelt = rock->pos + dir * (minSep + 25.0);
					clear = false;
					break;
				}
			}
			if (clear)
				break;
		}
		return plane * posBelt;
	}

	return desiredPosHost;
}

void AsteroidBeltField::TimeStepUpdate(float timeStep)
{
	PROFILE_SCOPED()
	m_elapsedTime += timeStep;
	if (timeStep > 0.0f)
		m_lastSimTimeStep = double(timeStep);

	if (!m_space || !m_space->GetStarSystem())
		return;

	const double tNow = GetSimTimeNow();
	const StarSystem *sys = m_space->GetStarSystem().Get();
	const auto &belts = sys->GetAsteroidBelts();
	if (belts.empty())
		return;

	std::vector<RockInstance> nearby;
	nearby.reserve(96);

	for (Body *b : m_space->GetBodies()) {
		if (!b || b->IsDead() || !b->IsType(ObjectType::SHIP))
			continue;

		Ship *ship = static_cast<Ship *>(b);
		if (ship->GetFlightState() != Ship::FLYING)
			continue;

		const FrameId shipFrameId = ship->GetFrame();
		const Frame *sf = Frame::GetFrame(shipFrameId);
		if (!sf)
			continue;

		for (uint32_t beltIdx = 0; beltIdx < belts.size(); ++beltIdx) {
			const AsteroidBelt &belt = belts[beltIdx];
			const FrameId hostFrameId = m_space->ResolveBeltHostFrame(belt);
			if (!hostFrameId.valid())
				continue;

			vector3d shipPosHost = ship->GetPosition();
			vector3d shipVelHost = ship->GetVelocity();
			matrix3x3d shipToHost = matrix3x3d::Identity;
			if (shipFrameId != hostFrameId) {
				shipToHost = sf->GetOrientRelTo(hostFrameId);
				shipPosHost = shipToHost * shipPosHost + sf->GetPositionRelTo(hostFrameId);
				shipVelHost = shipToHost * shipVelHost;
			}

			const double hostMassKg = AsteroidBelt::ResolveHostMassKg(sys, belt);
			const matrix3x3d plane = belt.GetPlaneOrientationAtTime(tNow, hostMassKg);
			const vector3d shipBelt = plane.Transpose() * shipPosHost;
			const double shipRad = std::max(5.0, ship->GetPhysRadius());
			const uint32_t sysSeed = uint32_t(sys->GetSeed());
			const bool beltIsIcy = AsteroidBelt::IsIcyComposition(belt.composition);

			auto resolveContact = [&](const vector3d &surfPosBelt, const vector3d &normalBelt, const vector3d &objPosBelt, double penDepth, double dmgMult, const vector3d &surfVelOffsetBelt) -> bool {
				const vector3d rockVelHost = belt.GetPointVelInHostFrame(objPosBelt, tNow, hostMassKg) + plane * surfVelOffsetBelt;
				const vector3d relVelHost = shipVelHost - rockVelHost;
				const vector3d relVelBelt = plane.Transpose() * relVelHost;
				const double velInto = relVelBelt.Dot(normalBelt);

				const vector3d normalHost = plane * normalBelt;
				const vector3d pushHost = normalHost * (penDepth + 0.35);

				if (shipFrameId == hostFrameId) {
					ship->SetPosition(ship->GetPosition() + pushHost);
				} else {
					ship->SetPosition(ship->GetPosition() + shipToHost.Transpose() * pushHost);
				}

				if (velInto < -0.5) {
					const double impactSpeed = -velInto;
					const vector3d bounceVelHost = rockVelHost + (relVelHost - (1.42 * velInto) * normalHost);
					if (shipFrameId == hostFrameId) {
						ship->SetVelocity(bounceVelHost);
					} else {
						ship->SetVelocity(shipToHost.Transpose() * bounceVelHost);
					}

					const vector3d spinAxis = relVelHost.Cross(normalHost).NormalizedSafe();
					ship->SetAngVelocity(ship->GetAngVelocity() + spinAxis * Clamp(impactSpeed * 0.025, 0.05, 2.5));

					const float kgDamage = float(Clamp((impactSpeed * impactSpeed * 0.45 + 35.0) * dmgMult, 12.0, 45000.0));
					const vector3d contactHost = shipPosHost - normalHost * shipRad;
					CollisionContact contact;
					contact.pos = (shipFrameId == hostFrameId)
						? contactHost
						: shipToHost.Transpose() * (contactHost - sf->GetPositionRelTo(hostFrameId));
					contact.normal = (shipFrameId == hostFrameId) ? normalHost : (shipToHost.Transpose() * normalHost);
					contact.depth = penDepth;
					ship->OnDamage(nullptr, kgDamage, contact);
				}
				return true;
			};

			auto resolveBoulderEllipsoidCollision = [&](const RockInstance &rock) -> bool {
				const vector3f ax = beltIsIcy ? m_iceAxisScale[rock.variant] : m_rockAxisScale[rock.variant];
				const double maxR = std::max({ double(ax.x), double(ax.y), double(ax.z) }) * rock.scale * 1.15;
				const vector3d delta = shipBelt - rock.pos;
				const double broadR = shipRad + maxR;
				if (delta.LengthSqr() >= broadR * broadR)
					return false;

				const double angle = rock.phase + rock.spinRate * m_elapsedTime;
				const matrix3x3d rockRot = matrix3x3d::Rotate(angle, rock.spinAxis);
				const vector3d pLocal = rockRot.Transpose() * delta;
				const double sx = std::max(0.1, double(ax.x) * rock.scale);
				const double sy = std::max(0.1, double(ax.y) * rock.scale);
				const double sz = std::max(0.1, double(ax.z) * rock.scale);
				const vector3d q(pLocal.x / sx, pLocal.y / sy, pLocal.z / sz);
				const double qLen = q.Length();
				const vector3d qDir = (qLen > 1e-6) ? (q / qLen) : vector3d(0.0, 1.0, 0.0);
				const vector3d surfLocal(qDir.x * sx, qDir.y * sy, qDir.z * sz);
				vector3d nLocal(qDir.x / sx, qDir.y / sy, qDir.z / sz);
				nLocal = (nLocal.LengthSqr() > 1e-12) ? nLocal.Normalized() : qDir;

				double signedDist = (pLocal - surfLocal).Dot(nLocal);
				if (qLen < 1.0)
					signedDist = std::min(signedDist, -(surfLocal - pLocal).Length());
				if (signedDist >= shipRad)
					return false;

				const vector3d normalBelt = rockRot * nLocal;
				const vector3d surfBelt = rock.pos + rockRot * surfLocal;
				const double dmgMult = (rock.tier == RockTier::PEBBLE) ? 0.18 : 1.0;
				return resolveContact(surfBelt, normalBelt, rock.pos, shipRad - signedDist, dmgMult, vector3d::Zero);
			};

			bool collided = false;
			for (uint32_t clIdx = 0; clIdx < belt.clusters.size() && !collided; ++clIdx) {
				const BeltCluster &cl = belt.clusters[clIdx];
				const vector3d clPos = belt.GetClusterPosInBeltLocal(cl);
				const double maxR = std::max(cl.clusterRadiusKm * 1000.0, cl.anchorRadiusM * 2.5) + 500.0;
				if ((shipBelt - clPos).LengthSqr() > maxR * maxR)
					continue;

				const bool clIsIcy = AsteroidBelt::IsIcyComposition(cl.composition);
				const int variant = int(cl.seed % uint32_t(NUM_ANCHOR_VARIANTS));
				const AnchorShapeDesc &shape = GetAnchorShape(sysSeed, variant, clIsIcy);
				const double maxAxis = std::max({ double(shape.axisScale.x), double(shape.axisScale.y), double(shape.axisScale.z) });
				const double anchorBroadR = cl.anchorRadiusM * maxAxis * 1.48 + shipRad;
				const vector3d deltaAnchor = shipBelt - clPos;
				if (deltaAnchor.LengthSqr() < anchorBroadR * anchorBroadR) {
					const vector3d spinAxis = vector3d(0.18, 0.96, 0.21).Normalized();
					const double spinAngle = double(cl.seed & 0xFFFFU) * 0.0001 + 0.0035 * m_elapsedTime;
					const matrix3x3d anchorRot = matrix3x3d::Rotate(spinAngle, spinAxis);
					const vector3d pLocal = anchorRot.Transpose() * deltaAnchor;
					vector3d surfLocal, nLocal;
					shape.EvalSurfaceAndNormal(pLocal, cl.anchorRadiusM, surfLocal, nLocal);
					double signedDist = (pLocal - surfLocal).Dot(nLocal);
					if (pLocal.LengthSqr() < surfLocal.LengthSqr())
						signedDist = std::min(signedDist, -(surfLocal - pLocal).Length());
					if (signedDist < shipRad) {
						const vector3d normalBelt = anchorRot * nLocal;
						const vector3d surfRel = anchorRot * surfLocal;
						const vector3d omegaBelt = spinAxis * 0.0035;
						resolveContact(clPos + surfRel, normalBelt, clPos, shipRad - signedDist, 1.5, omegaBelt.Cross(surfRel));
						collided = true;
						break;
					}
				}

				for (const RockInstance &rock : GetOrBuildClusterPocket(belt, beltIdx, clIdx)) {
					auto depIt = m_depletedYield.find(rock.id);
					if (depIt != m_depletedYield.end() && depIt->second <= 0.0f)
						continue;
					if (resolveBoulderEllipsoidCollision(rock)) {
						collided = true;
						break;
					}
				}
			}

			if (!collided && EvaluateTorusDensity(belt, shipBelt) > 0.0) {
				auto checkSparse = [&](double cellSize, bool isMed) {
					const int64_t cx = FloorCell(shipBelt.x, cellSize);
					const int64_t cy = FloorCell(shipBelt.y, cellSize);
					const int64_t cz = FloorCell(shipBelt.z, cellSize);
					for (int64_t dy = -1; dy <= 1 && !collided; ++dy) {
						for (int64_t dz = -1; dz <= 1 && !collided; ++dz) {
							for (int64_t dx = -1; dx <= 1 && !collided; ++dx) {
								const SparsePocket &p = GetOrBuildSparsePocket(belt, beltIdx, cx + dx, cy + dy, cz + dz, isMed);
								if (!p.occupied)
									continue;
								const double checkR = p.radius + 500.0;
								if ((shipBelt - p.center).LengthSqr() > checkR * checkR)
									continue;
								for (const RockInstance &rock : p.rocks) {
									auto depIt = m_depletedYield.find(rock.id);
									if (depIt != m_depletedYield.end() && depIt->second <= 0.0f)
										continue;
									if (resolveBoulderEllipsoidCollision(rock)) {
										collided = true;
										break;
									}
								}
							}
						}
					}
				};
				checkSparse(CELL_LONE_POCKET, false);
				if (!collided)
					checkSparse(CELL_MEDIUM_CLUSTER, true);
			}
			if (collided)
				break;
		}
	}
}

void AsteroidBeltField::Render(Graphics::Renderer *r, const Camera *camera, FrameId camFrameId)
{
	PROFILE_SCOPED()
	if (!m_space || !m_space->GetStarSystem() || !camera)
		return;

	const int ringQuality = Pi::config ? Clamp(Pi::config->Int("VolumetricRings", 3), 0, 4) : 3;
	if (ringQuality <= 0)
		return;

	const StarSystem *sys = m_space->GetStarSystem().Get();
	const uint32_t sysSeed = uint32_t(sys->GetSeed());
	const bool enhanced = r->IsEnhancedGraphicsEnabled();
	if (!m_rockMaterial || m_builtQuality != ringQuality || m_builtEnhanced != enhanced || m_builtSysSeed != sysSeed)
		InitGraphics(r, ringQuality, enhanced, sysSeed);

	const auto &belts = sys->GetAsteroidBelts();
	if (belts.empty())
		return;

	// Determine primary sun direction in camera space for Mie scattering tint
	vector3d sunDirCam(0.0, 0.25, -1.0);
	if (!camera->GetLightSources().empty()) {
		const vector3f lp = camera->GetLightSources()[0].GetLight().GetPosition();
		const vector3d ld(lp.x, lp.y, lp.z);
		if (ld.LengthSqr() > 1e-6)
			sunDirCam = ld.Normalized();
	}

	int maxVisible = 3800;
	int dustRangeXZ = 4, dustRangeY = 1;
	int moteCount = 680;

	switch (ringQuality) {
	case 1:
		maxVisible = 900;
		dustRangeXZ = 3; dustRangeY = 1;
		moteCount = 260;
		break;
	case 2:
		maxVisible = 2000;
		dustRangeXZ = 4; dustRangeY = 1;
		moteCount = 450;
		break;
	case 4:
		maxVisible = 6200;
		dustRangeXZ = 4; dustRangeY = 1;
		moteCount = 980;
		break;
	case 3:
	default:
		break;
	}

	HeadlightBeam headlight;
	if (m_space && Pi::player && !Pi::player->IsDead() && Pi::player->GetFlightState() == Ship::FLYING &&
		(Pi::player->GetForwardLightsEnabled() || Pi::player->GetLandingLightsEnabled())) {
		if (const Frame *sf = Frame::GetFrame(Pi::player->GetFrame())) {
			matrix4x4d shipToCam = sf->GetInterpOrientRelTo(camFrameId);
			shipToCam.SetTranslate(sf->GetInterpPositionRelTo(camFrameId));
			shipToCam = shipToCam * Pi::player->GetInterpMatrix();

			std::vector<Graphics::SpotLight> spotLights;
			Pi::player->CollectSpotLights(shipToCam, spotLights);
			if (!spotLights.empty()) {
				vector3d avgPos = vector3d::Zero;
				vector3d avgDir = vector3d::Zero;
				for (const Graphics::SpotLight &sl : spotLights) {
					avgPos += vector3d(sl.position);
					avgDir += vector3d(sl.direction).NormalizedSafe();
				}
				headlight.originCam = avgPos / double(spotLights.size());
				headlight.dirCam = avgDir.NormalizedSafe();
			} else {
				headlight.originCam = shipToCam.GetTranslate();
				headlight.dirCam = (-shipToCam.GetOrient().VectorZ()).NormalizedSafe();
			}
			if (headlight.dirCam.LengthSqr() > 0.5) {
				headlight.active = true;
				headlight.nearCamera = (headlight.originCam.LengthSqr() < 22.0 * 22.0);
				headlight.strength = Pi::player->GetForwardLightsEnabled() ? 1.0f : 0.45f;
			}
		}
	}

	const double tRender = GetRenderInterpTime();
	for (uint32_t beltIdx = 0; beltIdx < belts.size(); ++beltIdx) {
		const AsteroidBelt &belt = belts[beltIdx];
		const FrameId hostFrameId = m_space->ResolveBeltHostFrame(belt);
		if (!hostFrameId.valid())
			continue;

		const Frame *hf = Frame::GetFrame(hostFrameId);
		if (!hf || !Frame::GetFrame(camFrameId))
			continue;

		const matrix4x4d hostToCam = hf->GetInterpTransformRelTo(camFrameId);
		const vector3d camInHost = hostToCam.Inverse() * vector3d::Zero;
		HeadlightBeam beltHeadlight = headlight;
		if (beltHeadlight.active && Pi::player && !Pi::player->IsDead()) {
			beltHeadlight.playerVelHost = Pi::player->GetVelocityRelTo(hostFrameId);
			beltHeadlight.hasPlayerVel = true;
		}
		RenderBelt(r, sys, beltIdx, belt, camInHost, hostToCam.GetOrient(), sunDirCam, beltHeadlight, tRender, ringQuality, maxVisible, dustRangeXZ, dustRangeY, moteCount);
	}
}

void AsteroidBeltField::RenderRemote(Graphics::Renderer *r, const StarSystem *sys, const vector3d &camWorldPos, const matrix3x3d &worldToCam, const vector3d &sunDirCam, double activeTime)
{
	PROFILE_SCOPED()
	if (!r || !sys)
		return;

	const auto &belts = sys->GetAsteroidBelts();
	if (belts.empty())
		return;

	const int ringQuality = Pi::config ? Clamp(Pi::config->Int("VolumetricRings", 3), 0, 4) : 3;
	if (ringQuality <= 0)
		return;

	const uint32_t sysSeed = uint32_t(sys->GetSeed());
	const bool enhanced = r->IsEnhancedGraphicsEnabled();
	if (!m_rockMaterial || m_builtQuality != ringQuality || m_builtEnhanced != enhanced || m_builtSysSeed != sysSeed)
		InitGraphics(r, ringQuality, enhanced, sysSeed);

	m_elapsedTime = std::fmod(std::max(0.0, activeTime), 100000.0);

	int maxVisible = 3800;
	int dustRangeXZ = 4, dustRangeY = 1;
	int moteCount = 680;
	switch (ringQuality) {
	case 1:
		maxVisible = 900;
		dustRangeXZ = 3; dustRangeY = 1;
		moteCount = 260;
		break;
	case 2:
		maxVisible = 2000;
		dustRangeXZ = 4; dustRangeY = 1;
		moteCount = 450;
		break;
	case 4:
		maxVisible = 6200;
		dustRangeXZ = 4; dustRangeY = 1;
		moteCount = 980;
		break;
	case 3:
	default:
		break;
	}

	auto getHostWorldPos = [&](const SystemBody *sb) -> vector3d {
		vector3d pos(0.0);
		for (const SystemBody *cur = sb; cur != nullptr; cur = cur->GetParent()) {
			if (!cur->GetParent())
				continue;
			const Orbit &orb = cur->GetOrbit();
			if (orb.GetSemiMajorAxis() > 0.0 && orb.GetEccentricity() >= 0.0 && orb.GetEccentricity() < 1.0) {
				pos += orb.OrbitalPosAtTime(activeTime);
			}
		}
		return pos;
	};

	HeadlightBeam noHeadlight;
	for (uint32_t beltIdx = 0; beltIdx < belts.size(); ++beltIdx) {
		const AsteroidBelt &belt = belts[beltIdx];
		const SystemBody *hostSb = belt.parentStarPath.IsBodyPath() ? sys->GetBodyByPath(belt.parentStarPath) : sys->GetRootBody().Get();
		const vector3d hostWorldPos = getHostWorldPos(hostSb);
		const vector3d camInHost = camWorldPos - hostWorldPos;
		RenderBelt(r, sys, beltIdx, belt, camInHost, worldToCam, sunDirCam, noHeadlight, activeTime, ringQuality, maxVisible, dustRangeXZ, dustRangeY, moteCount);
	}
}

void AsteroidBeltField::RenderBelt(Graphics::Renderer *r, const StarSystem *sys, uint32_t beltIdx, const AsteroidBelt &belt,
	const vector3d &camInHost, const matrix3x3d &hostToCamRot, const vector3d &sunDirCam,
	const HeadlightBeam &headlight, double tRender, int ringQuality, int maxVisible, int dustRangeXZ, int dustRangeY, int moteCount)
{
	{
		const double hostMassKg = AsteroidBelt::ResolveHostMassKg(sys, belt);
		const matrix3x3d plane = belt.GetPlaneOrientationAtTime(tRender, hostMassKg);
		const vector3d camInBelt = plane.Transpose() * camInHost;
		const matrix3x3d beltToCamRot = hostToCamRot * plane;

		const double innerM = belt.innerRadiusAU * AU;
		const double outerM = belt.outerRadiusAU * AU;
		const double dustHalfThickM = GetDustHalfThicknessM(belt);
		const double camR = std::hypot(camInBelt.x, camInBelt.z);
		const double torusDens = EvaluateTorusDensity(belt, camInBelt);
		const bool beltIsIcy = AsteroidBelt::IsIcyComposition(belt.composition);

		const double radialDistOut = (camR < innerM) ? (innerM - camR) : ((camR > outerM) ? (camR - outerM) : 0.0);
		const double vertDistOut = std::max(0.0, std::abs(camInBelt.y) - dustHalfThickM);
		const double distToBeltM = std::hypot(radialDistOut, vertDistOut);

		// Pass 0: Distant Belt Dust Ribbon LOD handoff (visible when outside torus within 0.35 AU)
		if (torusDens < 0.25 && distToBeltM > 12000.0 && distToBeltM < 0.35 * AU) {
			const double nearFade = Smoothstep(12000.0, 75000.0, distToBeltM);
			const double farFade = 1.0 - Smoothstep(0.18 * AU, 0.35 * AU, distToBeltM);
			const uint8_t midAlpha = uint8_t(Clamp(int(16.0 * nearFade * farFade * (1.0 - torusDens * 4.0) * belt.opticalDepth), 0, 18));
			if (midAlpha >= 2) {
				m_ribbonVerts.Clear();
				const Color colEdge(belt.baseColor.r, belt.baseColor.g, belt.baseColor.b, 0);
				const Color colMid(belt.baseColor.r, belt.baseColor.g, belt.baseColor.b, midAlpha);
				const double midM = 0.5 * (innerM + outerM);
				constexpr int SEGMENTS = 160;

				auto addQuad = [&](const vector3f &a, const Color &ca, const vector3f &b, const Color &cb,
								   const vector3f &c, const Color &cc, const vector3f &d, const Color &cd) {
					m_ribbonVerts.Add(a, ca); m_ribbonVerts.Add(b, cb); m_ribbonVerts.Add(c, cc);
					m_ribbonVerts.Add(a, ca); m_ribbonVerts.Add(c, cc); m_ribbonVerts.Add(d, cd);
				};

				for (int s = 0; s < SEGMENTS; ++s) {
					const double a0 = (2.0 * M_PI * double(s)) / double(SEGMENTS);
					const double a1 = (2.0 * M_PI * double(s + 1)) / double(SEGMENTS);
					const double c0 = std::cos(a0), s0 = std::sin(a0);
					const double c1 = std::cos(a1), s1 = std::sin(a1);

					// Rebase in double precision relative to camera before float cast!
					const vector3f i0 = vector3f(beltToCamRot * (vector3d(innerM * c0, 0.0, innerM * s0) - camInBelt));
					const vector3f m0 = vector3f(beltToCamRot * (vector3d(midM * c0, 0.0, midM * s0) - camInBelt));
					const vector3f o0 = vector3f(beltToCamRot * (vector3d(outerM * c0, 0.0, outerM * s0) - camInBelt));
					const vector3f i1 = vector3f(beltToCamRot * (vector3d(innerM * c1, 0.0, innerM * s1) - camInBelt));
					const vector3f m1 = vector3f(beltToCamRot * (vector3d(midM * c1, 0.0, midM * s1) - camInBelt));
					const vector3f o1 = vector3f(beltToCamRot * (vector3d(outerM * c1, 0.0, outerM * s1) - camInBelt));

					addQuad(i0, colEdge, m0, colMid, m1, colMid, i1, colEdge);
					addQuad(m0, colMid, o0, colEdge, o1, colEdge, m1, colMid);
				}

				if (!m_ribbonVerts.IsEmpty()) {
					r->SetTransform(matrix4x4f::Identity);
					r->DrawBuffer(&m_ribbonVerts, m_dustMaterial.get());
				}
			}
		}

		bool nearAnyCluster = false;
		for (const BeltCluster &cl : belt.clusters) {
			const double clVisR = std::max(2500000.0, cl.clusterRadiusKm * 1000.0 + 100000.0);
			if ((camInBelt - belt.GetClusterPosInBeltLocal(cl)).LengthSqr() <= clVisR * clVisR) {
				nearAnyCluster = true;
				break;
			}
		}

		// Volumetric interior threshold (inside torus or near an anchor planetoid)
		if (torusDens <= 0.0 && !nearAnyCluster)
			return;

		// Pass 1A: Central Anchor Planetoids (1-8 km sculpted monoliths visible up to 2,500 km away)
		for (uint32_t clIdx = 0; clIdx < belt.clusters.size(); ++clIdx) {
			const BeltCluster &cl = belt.clusters[clIdx];
			const vector3d clPos = belt.GetClusterPosInBeltLocal(cl);
			const vector3d relAnchor = clPos - camInBelt;
			const double dSq = relAnchor.LengthSqr();
			constexpr double ANCHOR_VIS_MAX = 2500000.0;
			if (dSq > ANCHOR_VIS_MAX * ANCHOR_VIS_MAX)
				continue;

			const vector3d posView = beltToCamRot * relAnchor;
			if (posView.z > cl.anchorRadiusM * 2.5)
				continue;
			const double forwardDist = std::max(1.0, -posView.z);
			const double frustumThresh = forwardDist * 1.65 + cl.anchorRadiusM * 2.5;
			if (posView.x * posView.x + posView.y * posView.y > frustumThresh * frustumThresh)
				continue;

			const int variant = int(cl.seed % uint32_t(NUM_ANCHOR_VARIANTS));
			const double spinAngle = double(cl.seed & 0xFFFFU) * 0.0001 + 0.0035 * m_elapsedTime;
			const matrix3x3d anchorRot = matrix3x3d::Rotate(spinAngle, vector3d(0.18, 0.96, 0.21).Normalized());
			const matrix3x3d m3 = beltToCamRot * anchorRot * matrix3x3d::Scale(cl.anchorRadiusM);

			RockInstanceGPU gpu;
			gpu.modelView = matrix4x4f::Identity;
			gpu.modelView[0] = float(m3[0]); gpu.modelView[1] = float(m3[3]); gpu.modelView[2] = float(m3[6]);
			gpu.modelView[4] = float(m3[1]); gpu.modelView[5] = float(m3[4]); gpu.modelView[6] = float(m3[7]);
			gpu.modelView[8] = float(m3[2]); gpu.modelView[9] = float(m3[5]); gpu.modelView[10] = float(m3[8]);
			gpu.modelView[12] = float(posView.x);
			gpu.modelView[13] = float(posView.y);
			gpu.modelView[14] = float(posView.z);
			gpu.diffuse = ComputeRockColor(belt, uint64_t(cl.seed) ^ 0xA4C02EULL).ToColor4f();
			gpu.emissive = Color4f(0.0f, 0.0f, 0.0f, 1.0f);

			const bool clIsIcy = AsteroidBelt::IsIcyComposition(cl.composition);
			Graphics::MeshObject *anchorMesh = clIsIcy ? m_anchorIceMeshes[variant].get() : m_anchorMeshes[variant].get();
			Graphics::Material *anchorMat = clIsIcy ? m_iceMaterial.get() : m_rockMaterial.get();

			Graphics::BufferBinding<Graphics::VertexBuffer> ib = r->CreateTempVertexBuffer(1, sizeof(RockInstanceGPU));
			if (RockInstanceGPU *dst = ib.buffer->MapRange<RockInstanceGPU>(ib, Graphics::BUFFER_MAP_WRITE)) {
				*dst = gpu;
				ib.buffer->UnmapRange(false);
				r->SetTransform(matrix4x4f::Identity);
				anchorMat->SetPushConstant("rockLightScale"_hash, Color4f(1.0f, 1.0f, 1.0f, 1.0f));
				const Graphics::BufferBinding<Graphics::VertexBuffer> vtxBindings[2] = {
					{ anchorMesh->GetVertexBuffer() },
					ib
				};
				Graphics::IndexBuffer *idxBuf = anchorMesh->GetIndexBuffer();
				r->Draw({ vtxBindings, 2 }, idxBuf, anchorMat, idxBuf->GetIndexCount(), 1);
			}
		}

		std::vector<RockInstance> visibleRocks;
		visibleRocks.reserve(maxVisible);

		auto appendVisibleRocks = [&](const std::vector<RockInstance> &srcRocks, double outerFullEnd, double outerMax) {
			const double outerFullEndSq = outerFullEnd * outerFullEnd;
			const double outerMaxSq = outerMax * outerMax;
			for (const RockInstance &baseInst : srcRocks) {
				if (int(visibleRocks.size()) >= maxVisible)
					return;
				auto depIt = m_depletedYield.find(baseInst.id);
				if (depIt != m_depletedYield.end() && depIt->second <= 0.0f)
					continue;

				const vector3d relRock = baseInst.pos - camInBelt;
				const double dSq = relRock.LengthSqr();
				if (dSq > outerMaxSq)
					continue;

				double fade = 1.0;
				if (dSq > outerFullEndSq) {
					fade = 1.0 - Smoothstep(outerFullEnd, outerMax, std::sqrt(dSq));
				}
				const double keepProb = fade * fade;
				const double uKeep = double((baseInst.id >> 16) & 0xFFFFU) * (1.0 / 65536.0);
				if (uKeep >= keepProb)
					continue;

				const double scaledSize = baseInst.scale * fade;
				if (scaledSize <= 0.08)
					continue;

				const vector3d posView = beltToCamRot * relRock;
				if (posView.z > scaledSize * 2.5)
					continue;
				const double forwardDist = std::max(1.0, -posView.z);
				const double frustumThresh = forwardDist * 1.65 + scaledSize * 3.0;
				if (posView.x * posView.x + posView.y * posView.y > frustumThresh * frustumThresh)
					continue;

				RockInstance inst = baseInst;
				inst.scale = scaledSize;
				inst.posView = posView;
				visibleRocks.push_back(inst);
			}
		};

		// Pass 1B: Tight Debris Pockets around Anchor Planetoids
		double minAnchorSurfAlt = 1e30;
		for (uint32_t clIdx = 0; clIdx < belt.clusters.size(); ++clIdx) {
			const BeltCluster &cl = belt.clusters[clIdx];
			const vector3d clPos = belt.GetClusterPosInBeltLocal(cl);
			const double dCam = (camInBelt - clPos).Length();
			minAnchorSurfAlt = std::min(minAnchorSurfAlt, std::max(0.0, dCam - cl.anchorRadiusM));
			const double pocketVisR = cl.clusterRadiusKm * 1000.0 + 48000.0;
			if (dCam * dCam > pocketVisR * pocketVisR)
				continue;
			appendVisibleRocks(GetOrBuildClusterPocket(belt, beltIdx, clIdx), 24000.0, 48000.0);
		}

		// Pass 1C: Sparse Open-Belt Pockets (3-10 lone boulders & rare 40-100 uncharted clusters)
		double sparseProx = 0.0;
		if (torusDens > 0.0) {
			auto gatherSparse = [&](double cellSize, bool isMed, double outerFull, double outerMax) {
				const int64_t cx = FloorCell(camInBelt.x, cellSize);
				const int64_t cy = FloorCell(camInBelt.y, cellSize);
				const int64_t cz = FloorCell(camInBelt.z, cellSize);
				for (int64_t dy = -1; dy <= 1; ++dy) {
					for (int64_t dz = -1; dz <= 1; ++dz) {
						for (int64_t dx = -1; dx <= 1; ++dx) {
							const SparsePocket &p = GetOrBuildSparsePocket(belt, beltIdx, cx + dx, cy + dy, cz + dz, isMed);
							if (!p.occupied)
								continue;
							const double pocketDist = (camInBelt - p.center).Length();
							const double pProx = (1.0 - Smoothstep(p.radius * 0.5, p.radius + 4500.0, pocketDist)) * (isMed ? 0.55 : 0.30);
							sparseProx = std::max(sparseProx, pProx);
							const double checkR = p.radius + outerMax;
							if (pocketDist * pocketDist > checkR * checkR)
								continue;
							appendVisibleRocks(p.rocks, outerFull, outerMax);
						}
					}
				}
			};
			gatherSparse(CELL_LONE_POCKET, false, 18000.0, 38000.0);
			gatherSparse(CELL_MEDIUM_CLUSTER, true, 24000.0, 48000.0);
		}

		// Pass 1: Instanced 3D Asteroids
		if (!visibleRocks.empty()) {
			for (auto &b : m_variantBuckets)
				b.clear();

			for (const RockInstance &inst : visibleRocks) {
				const double angle = inst.phase + inst.spinRate * m_elapsedTime;
				const matrix3x3d rockRot = matrix3x3d::Rotate(angle, inst.spinAxis);
				const matrix3x3d m3 = beltToCamRot * rockRot * matrix3x3d::Scale(inst.scale);

				RockInstanceGPU gpu;
				gpu.modelView = matrix4x4f::Identity;
				gpu.modelView[0] = float(m3[0]); gpu.modelView[1] = float(m3[3]); gpu.modelView[2] = float(m3[6]);
				gpu.modelView[4] = float(m3[1]); gpu.modelView[5] = float(m3[4]); gpu.modelView[6] = float(m3[7]);
				gpu.modelView[8] = float(m3[2]); gpu.modelView[9] = float(m3[5]); gpu.modelView[10] = float(m3[8]);
				gpu.modelView[12] = float(inst.posView.x);
				gpu.modelView[13] = float(inst.posView.y);
				gpu.modelView[14] = float(inst.posView.z);
				gpu.diffuse = inst.color.ToColor4f();
				gpu.emissive = Color4f(0.0f, 0.0f, 0.0f, 1.0f);

				m_variantBuckets[inst.variant].push_back(gpu);
			}

			const uint32_t totalInstances = uint32_t(visibleRocks.size());
			Graphics::BufferBinding<Graphics::VertexBuffer> ib = r->CreateTempVertexBuffer(totalInstances, sizeof(RockInstanceGPU));
			RockInstanceGPU *dst = ib.buffer->MapRange<RockInstanceGPU>(ib, Graphics::BUFFER_MAP_WRITE);
			uint32_t offsets[NUM_VARIANTS] = {};
			uint32_t counts[NUM_VARIANTS] = {};
			uint32_t cursor = 0;

			if (dst) {
				for (int v = 0; v < NUM_VARIANTS; ++v) {
					const auto &bucket = m_variantBuckets[v];
					if (bucket.empty())
						continue;
					offsets[v] = cursor;
					counts[v] = uint32_t(bucket.size());
					std::copy(bucket.begin(), bucket.end(), dst + cursor);
					cursor += counts[v];
				}
				ib.buffer->UnmapRange(false);
			}

			if (cursor > 0) {
				r->SetTransform(matrix4x4f::Identity);
				Graphics::Material *fieldMat = beltIsIcy ? m_iceMaterial.get() : m_rockMaterial.get();
				fieldMat->SetPushConstant("rockLightScale"_hash, Color4f(1.0f, 1.0f, 1.0f, 1.0f));
				for (int v = 0; v < NUM_VARIANTS; ++v) {
					if (counts[v] == 0)
						continue;
					Graphics::MeshObject *rockMesh = beltIsIcy ? m_iceMeshes[v].get() : m_rockMeshes[v].get();
					Graphics::BufferBinding<Graphics::VertexBuffer> slice{ ib.buffer, ib.offset + offsets[v], counts[v] };
					const Graphics::BufferBinding<Graphics::VertexBuffer> vtxBindings[2] = {
						{ rockMesh->GetVertexBuffer() },
						slice
					};
					Graphics::IndexBuffer *idxBuf = rockMesh->GetIndexBuffer();
					r->Draw({ vtxBindings, 2 }, idxBuf, fieldMat, idxBuf->GetIndexCount(), counts[v]);
				}
			}
		}

		const bool isIcy = AsteroidBelt::IsIcyComposition(belt.composition);
		const double clusterBoost = EvalBeltClusterBoost(belt, camInBelt);
		const double anchorDustProx = std::pow(1.0 - Smoothstep(1200.0, 15000.0, minAnchorSurfAlt), 1.45);
		const double localRockProx = Clamp(std::max(anchorDustProx, sparseProx), 0.0, 1.0);
		const double dustZoneFactor = Clamp(localRockProx + 0.18 * torusDens * (1.0 - localRockProx), 0.0, 1.0);

		// Pass 2: Gossamer Sunlit Zodiacal Dust Haze (keeps deep space crisp black)
		if (dustZoneFactor > 0.02) {
			m_dustVerts.Clear();
			const double dustCell = 1100.0;
			const int64_t cx = FloorCell(camInBelt.x, dustCell);
			const int64_t cy = FloorCell(camInBelt.y, dustCell);
			const int64_t cz = FloorCell(camInBelt.z, dustCell);

			for (int64_t dy = -dustRangeY; dy <= dustRangeY; ++dy) {
				for (int64_t dz = -dustRangeXZ; dz <= dustRangeXZ; ++dz) {
					for (int64_t dx = -dustRangeXZ; dx <= dustRangeXZ; ++dx) {
						uint64_t st = HashCell3D(cx + dx, cy + dy, cz + dz, belt.seed, 0xD0571ULL);
						if (NextRand01(st) > (isIcy ? 0.24 : 0.22))
							continue;

						const double px = (double(cx + dx) + 0.12 + 0.76 * NextRand01(st)) * dustCell;
						const double py = (double(cy + dy) + 0.12 + 0.76 * NextRand01(st)) * dustCell;
						const double pz = (double(cz + dz) + 0.12 + 0.76 * NextRand01(st)) * dustCell;
						const double pTorus = EvaluateTorusDensity(belt, vector3d(px, py, pz));
						if (pTorus <= 0.01 && clusterBoost <= 1.05)
							continue;

						const vector3d relDust = vector3d(px, py, pz) - camInBelt;
						const double camDist = relDust.Length();
						if (camDist < 260.0 || camDist > 4200.0)
							continue;

						const vector3d pViewD = beltToCamRot * relDust;
						if (pViewD.z > -80.0)
							continue;

						const vector3d dirCam = pViewD / std::max(1.0, pViewD.Length());
						const double mie = 0.55 + 0.65 * std::pow(std::max(0.0, dirCam.Dot(sunDirCam)), 2.5);
						const double distFade = Clamp((camDist - 260.0) / 480.0, 0.0, 1.0) * Clamp((4200.0 - camDist) / 1400.0, 0.0, 1.0);
						const double localZone = Clamp(localRockProx + 0.18 * pTorus * (1.0 - localRockProx), 0.0, 1.0);
						const double baseAlpha = isIcy ? 16.0 : 14.0;
						const int alpha = Clamp(int(baseAlpha * belt.opticalDepth * Clamp(clusterBoost * 0.70, 0.8, 1.30) * distFade * mie * localZone), 0, 20);
						if (alpha <= 1)
							continue;

						const double tone = NextRand01(st);
						Color puffCol;
						if (isIcy) {
							puffCol = Color(
								uint8_t(Clamp(int(180 + 40 * tone), 150, 235)),
								uint8_t(Clamp(int(198 + 38 * tone), 165, 245)),
								uint8_t(Clamp(int(218 + 30 * tone), 185, 255)),
								uint8_t(alpha));
						} else {
							const uint8_t gVal = uint8_t(Clamp(int(128 + 38 * tone), 95, 185));
							puffCol = Color(
								uint8_t(Clamp(int(gVal + 8), 95, 195)),
								gVal,
								uint8_t(Clamp(int(gVal - 8), 85, 175)),
								uint8_t(alpha));
						}

						const float radius = float(280.0 + 420.0 * NextRand01(st));
						const vector3f center(float(pViewD.x), float(pViewD.y), float(pViewD.z));
						const Color colEdge(puffCol.r, puffCol.g, puffCol.b, 0);

						constexpr int DUST_SEGS = 8;
						for (int s = 0; s < DUST_SEGS; ++s) {
							const float a0 = float(s) * (2.0f * float(M_PI) / float(DUST_SEGS));
							const float a1 = float(s + 1) * (2.0f * float(M_PI) / float(DUST_SEGS));
							const vector3f p0 = center + vector3f(std::cos(a0) * radius, std::sin(a0) * radius, 0.0f);
							const vector3f p1 = center + vector3f(std::cos(a1) * radius, std::sin(a1) * radius, 0.0f);
							m_dustVerts.Add(center, puffCol); m_dustVerts.Add(p0, colEdge); m_dustVerts.Add(p1, colEdge);
						}
					}
				}
			}

			if (!m_dustVerts.IsEmpty()) {
				r->SetTransform(matrix4x4f::Identity);
				r->DrawBuffer(&m_dustVerts, m_dustMaterial.get());
			}
		}

		// Pass 3: Near-Field Toroidal Dirty Grit Motes / Raining Snow-Dust & Shattered Ice Shards
		const double moteProximity = Clamp(localRockProx + 0.06 * torusDens * (1.0 - localRockProx), 0.0, 1.0);
		const double headlightZone = Clamp(localRockProx + 0.04 * torusDens * (1.0 - localRockProx), 0.0, 1.0);
		if (moteProximity > 0.02 || (headlight.active && headlightZone > 0.02)) {
			const double moteVertFade = moteProximity;
			const int activeMoteCount = int(std::round(double(moteCount) * moteProximity));
			m_moteVerts.Clear();
			m_headlightVerts.Clear();
			constexpr double BOX_SIZE = 260.0;
			constexpr double HALF_BOX = BOX_SIZE * 0.5;
			const vector3d driftVel = isIcy ? vector3d(1.4, -3.8, 0.9) : vector3d(0.55, -0.35, 0.45);
			const vector3d driftOffset = driftVel * m_elapsedTime;

			for (int i = 0; i < activeMoteCount; ++i) {
				uint64_t st = SplitMix64(uint64_t(belt.seed) ^ (uint64_t(i) * 0x9E3779B97F4A7C15ULL) ^ 0x5A17D057ULL);
				const double bx = NextRand01(st) * BOX_SIZE;
				const double by = NextRand01(st) * BOX_SIZE;
				const double bz = NextRand01(st) * BOX_SIZE;
				const double ph = NextRand01(st) * (2.0 * M_PI);
				const double freq = 1.1 + 2.6 * NextRand01(st);
				const double kindRoll = NextRand01(st);
				const double tone = NextRand01(st);

				const vector3d jitter(
					std::sin(m_elapsedTime * 0.85 + ph) * (isIcy ? 0.65 : 0.45),
					std::cos(m_elapsedTime * 0.65 + ph * 1.3) * 0.35,
					std::sin(m_elapsedTime * 0.75 + ph * 0.7) * (isIcy ? 0.65 : 0.45));

				const vector3d relBelt(
					PositiveFmod(bx + driftOffset.x + jitter.x - camInBelt.x, BOX_SIZE) - HALF_BOX,
					PositiveFmod(by + driftOffset.y + jitter.y - camInBelt.y, BOX_SIZE) - HALF_BOX,
					PositiveFmod(bz + driftOffset.z + jitter.z - camInBelt.z, BOX_SIZE) - HALF_BOX);

				const double camDist = relBelt.Length();
				if (camDist < 4.0 || camDist > HALF_BOX)
					continue;

				const vector3d pView = beltToCamRot * relBelt;
				if (pView.z > -3.0)
					continue;

				const double fade = Clamp((camDist - 4.0) / 8.0, 0.0, 1.0) * Clamp((HALF_BOX - camDist) / 28.0, 0.0, 1.0) * moteVertFade;
				const vector3f center(float(pView.x), float(pView.y), float(pView.z));
				const float spinAngle = float(ph + m_elapsedTime * (0.4 + 1.4 * NextRand01(st)));
				const float skew = float(NextRand01(st) * 0.36 - 0.18);

				double beamLit = 0.0;
				if (headlight.active) {
					const vector3d relSpot = pView - headlight.originCam;
					const double dSpot = relSpot.Length();
					if (dSpot > 1.5 && dSpot < 130.0) {
						const double cosAng = (relSpot / dSpot).Dot(headlight.dirCam);
						const double cone = Smoothstep(0.76, 0.95, cosAng);
						const double atten = 1.0 / (1.0 + (dSpot / 55.0) * (dSpot / 55.0));
						beamLit = cone * atten * double(headlight.strength);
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
						const float len = std::max(float(0.28 + 1.15 * NextRand01(st)), float(camDist * 0.0048));
						const float width = len * float(0.24 + 0.22 * NextRand01(st));
						const double glint = std::pow(std::abs(std::sin(m_elapsedTime * freq * 1.9 + ph)), 5.0);
						const int aBright = Clamp(int((120.0 + 115.0 * glint) * fade), 0, 240);
						const int aBody = Clamp(int((68.0 + 80.0 * tone) * fade), 0, 165);
						const int aTail = Clamp(int(aBody * 0.45), 0, 88);
						if (aBright <= 3 && aBody <= 3)
							continue;
						const Color colBright = applyBeam(Color(uint8_t(225 + 30 * glint), uint8_t(242 + 13 * glint), 255, uint8_t(aBright)));
						const Color colBody = applyBeam(Color(uint8_t(175 + 45 * tone), uint8_t(212 + 32 * tone), 255, uint8_t(aBody)));
						const Color colTail = applyBeam(Color(155, 200, 245, uint8_t(aTail)));
						emitShard(len, width, colBright, colBody, colTail);
					} else if (kindRoll < 0.90) {
						// Fine circular ice-dust fleck
						const float r = std::max(float(0.05 + 0.14 * NextRand01(st)), float(camDist * 0.0018));
						const int a = Clamp(int((85.0 + 95.0 * tone) * fade), 0, 185);
						if (a <= 3)
							continue;
						const Color colC = applyBeam(Color(uint8_t(212 + 40 * tone), uint8_t(232 + 23 * tone), 255, uint8_t(a)));
						emitCircle(r, colC, Color(colC.r, colC.g, colC.b, 0), 8);
					} else {
						// Subtle out-of-focus circular lens bokeh disc
						const float r = std::max(float(0.18 + 0.36 * NextRand01(st)), float(camDist * 0.0038));
						const int aRing = Clamp(int((30.0 + 30.0 * tone) * fade), 0, 62);
						const int aIn = Clamp(int(aRing * 0.55), 0, 36);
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
						const float len = std::max(float(0.18 + 0.65 * NextRand01(st)), float(camDist * 0.0034));
						const float width = len * float(0.28 + 0.24 * NextRand01(st));
						const double glint = std::pow(std::abs(std::sin(m_elapsedTime * freq * 1.6 + ph)), 5.0);
						const int aBody = Clamp(int((75.0 + 85.0 * tone) * fade), 0, 170);
						const int aBright = Clamp(int(aBody + 70.0 * glint * fade), 0, 220);
						if (aBright <= 3 && aBody <= 3)
							continue;
						const uint8_t gVal = uint8_t(Clamp(int(130 + 55 * tone), 95, 205));
						const uint8_t rCol = uint8_t(Clamp(int(gVal + 6), 95, 210));
						const uint8_t bCol = uint8_t(Clamp(int(gVal - 6), 85, 195));
						const Color colBright = applyBeam(Color(uint8_t(std::min(255, int(rCol) + 38)), uint8_t(std::min(255, int(gVal) + 34)), uint8_t(std::min(255, int(bCol) + 25)), uint8_t(aBright)));
						const Color colBody = applyBeam(Color(rCol, gVal, bCol, uint8_t(aBody)));
						const Color colTail = applyBeam(Color(rCol, gVal, bCol, uint8_t(aBody / 2)));
						emitShard(len, width, colBright, colBody, colTail);
					} else {
						// Soft circular regolith dust mote
						const float r = std::max(float(0.10 + 0.28 * NextRand01(st)), float(camDist * 0.0022));
						const int a = Clamp(int((40.0 + 48.0 * tone) * fade), 0, 92);
						if (a <= 3)
							continue;
						const uint8_t gVal = uint8_t(Clamp(int(135 + 45 * tone), 95, 195));
						const Color colC = applyBeam(Color(uint8_t(std::min(255, int(gVal) + 6)), gVal, uint8_t(std::max(0, int(gVal) - 6)), uint8_t(a)));
						emitCircle(r, colC, Color(colC.r, colC.g, colC.b, 0), 8);
					}
				}
			}

			// Dedicated Rosetta-style Two-Shell Additive Headlight Micro-Dust Snow Flood
			if (headlight.active && headlightZone > 0.02) {
				const double baseCompScale = isIcy ? 1.0 : ((clusterBoost > 1.05) ? 0.80 : 0.60);
				const double compScale = baseCompScale * (0.05 + 0.95 * localRockProx);
				const vector3d floodDriftVel = isIcy ? vector3d(1.8, -4.4, 1.1) : vector3d(0.75, -0.55, 0.55);
				const vector3d floodDrift = floodDriftVel * m_elapsedTime;
				const vector3d beltOrbVelHost = belt.GetPointVelInHostFrame(camInBelt, tRender, hostMassKg);
				const vector3d playerVelBelt = headlight.hasPlayerVel
					? (plane.Transpose() * (headlight.playerVelHost - beltOrbVelHost))
					: vector3d::Zero;
				const vector3d dustRelVelCam = beltToCamRot * (floodDriftVel - playerVelBelt);
				const double relSpeed = dustRelVelCam.Length();
				const vector3f streakDir3D = (relSpeed > 1e-4)
					? vector3f(dustRelVelCam / relSpeed)
					: vector3f(0.0f, -1.0f, 0.0f);
				const double speedFrac = Smoothstep(5.0, 45.0, relSpeed);
				const double speckCutoff = 0.72 - 0.37 * speedFrac;
				const vector3d coneOrigin = headlight.nearCamera
					? (headlight.originCam - headlight.dirCam * 6.5)
					: headlight.originCam;

				auto emitFloodShell = [&](double boxSize, double minDist, double maxDist, int baseCount, uint64_t salt, float sizeBoost) {
					const int shellCount = int(std::round(double(baseCount) * compScale));
					const double halfBox = boxSize * 0.5;
					for (int i = 0; i < shellCount; ++i) {
						uint64_t st = SplitMix64(uint64_t(belt.seed) ^ (uint64_t(i) * 0xBF58476D1CE4E5B9ULL) ^ salt);
						const double bx = NextRand01(st) * boxSize;
						const double by = NextRand01(st) * boxSize;
						const double bz = NextRand01(st) * boxSize;
						const double ph = NextRand01(st) * (2.0 * M_PI);
						const double kindRoll = NextRand01(st);
						const double tone = NextRand01(st);
						const double glintFreq = 1.6 + 2.8 * NextRand01(st);

						const vector3d relBelt(
							PositiveFmod(bx + floodDrift.x + std::sin(m_elapsedTime * 1.3 + ph) * 0.32 - camInBelt.x, boxSize) - halfBox,
							PositiveFmod(by + floodDrift.y + std::cos(m_elapsedTime * 0.9 + ph) * 0.24 - camInBelt.y, boxSize) - halfBox,
							PositiveFmod(bz + floodDrift.z + std::sin(m_elapsedTime * 1.1 + ph) * 0.32 - camInBelt.z, boxSize) - halfBox);

						const double camDist = relBelt.Length();
						if (camDist < minDist || camDist > maxDist)
							continue;

						const vector3d pView = beltToCamRot * relBelt;
						if (pView.z > -1.6)
							continue;

						if (!headlight.nearCamera && (pView - headlight.originCam).Dot(headlight.dirCam) <= 0.5)
							continue;

						const vector3d relSpot = pView - coneOrigin;
						const double dSpot = relSpot.Length();
						if (dSpot < 1.0 || dSpot > maxDist + 18.0)
							continue;

						const double cosAng = (relSpot / dSpot).Dot(headlight.dirCam);
						const double cone = Smoothstep(0.68, 0.92, cosAng);
						if (cone <= 0.02)
							continue;

						const double atten = 1.0 / (1.0 + (dSpot / 36.0) * (dSpot / 36.0));
						const double shellFade = Smoothstep(minDist, minDist + 2.2, camDist) * Smoothstep(maxDist, maxDist - 4.5, camDist);
						const double beamLit = cone * atten * shellFade * headlightZone * double(headlight.strength);
						if (beamLit <= 0.02)
							continue;

						const double twinkle = 0.70 + 0.30 * std::sin(m_elapsedTime * glintFreq + ph);
						const vector3f center(float(pView.x), float(pView.y), float(pView.z));
						if (kindRoll < speckCutoff) {
							const float r = std::max(float((0.022 + 0.044 * NextRand01(st)) * sizeBoost), float(camDist * 0.0026));
							const int a = Clamp(int((165.0 + 90.0 * tone) * beamLit * twinkle), 0, 255);
							if (a <= 4)
								continue;
							const Color colC = isIcy
								? Color(235, 248, 255, uint8_t(a))
								: Color(255, 248, 232, uint8_t(a));
							const Color colE(colC.r, colC.g, colC.b, 0);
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

							vector3f head = center + streakDir3D * (0.5f * len);
							vector3f tail = center - streakDir3D * (0.5f * len);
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
							const vector3f viewDir = center.NormalizedSafe();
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
							const vector3f p1 = mid + side * halfW;
							const vector3f p3 = mid - side * halfW;
							m_headlightVerts.Add(head, colT); m_headlightVerts.Add(p1, colH); m_headlightVerts.Add(p3, colH);
							m_headlightVerts.Add(p1, colH); m_headlightVerts.Add(tail, colT); m_headlightVerts.Add(p3, colH);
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

void AsteroidBeltField::SpawnMiningFragment(FrameId hostFrameId, const vector3d &hitPosHost, const vector3d &normalHost, const vector3d &rockVelHost, const AsteroidBelt &belt, RingReserveGrade grade)
{
	if (!m_space || !Pi::player)
		return;

	lua_State *l = Lua::manager->GetLuaState();
	LUA_DEBUG_START(l);
	LuaObject<Player>::PushToLua(Pi::player);
	lua_getfield(l, -1, "SpawnBeltMiningContainer");
	if (lua_isfunction(l, -1)) {
		lua_pushvalue(l, -2); // self (Player)
		lua_remove(l, -3);
		lua_pushstring(l, RingStyle::GetCompositionName(belt.composition));
		lua_pushstring(l, RingStyle::GetReserveGradeName(grade));
		lua_pushstring(l, AsteroidBelt::GetBeltTypeName(belt.beltType));
		pi_lua_protected_call(l, 4, 1);
	} else {
		lua_pop(l, 1);
		lua_getfield(l, -1, "SpawnRingMiningContainer");
		if (lua_isfunction(l, -1)) {
			lua_pushvalue(l, -2);
			lua_remove(l, -3);
			lua_pushnil(l);
			lua_pushstring(l, RingStyle::GetCompositionName(belt.composition));
			lua_pushstring(l, RingStyle::GetReserveGradeName(grade));
			pi_lua_protected_call(l, 4, 1);
		} else {
			lua_pop(l, 2);
			LUA_DEBUG_END(l, 0);
			return;
		}
	}

	if (lua_isnil(l, -1)) {
		lua_pop(l, 1);
		LUA_DEBUG_END(l, 0);
		return;
	}

	CargoBody *cargo = new CargoBody(LuaRef(l, -1), 480.0f);
	lua_pop(l, 1);
	LUA_DEBUG_END(l, 0);

	cargo->SetSourceTag(std::string("belt:") + RingStyle::GetCompositionName(belt.composition) + ":" + RingStyle::GetReserveGradeName(grade));
	cargo->SetFrame(hostFrameId);
	cargo->SetPosition(hitPosHost + normalHost * 3.5);

	vector3d ejectDir = normalHost.NormalizedSafe();
	const double rx = Pi::rng.Double();
	ejectDir.ArbRotate(vector3d(rx, 1.0 - rx, 0.0), Pi::rng.Double(-0.35, 0.35));
	cargo->SetVelocity(rockVelHost + ejectDir * Pi::rng.Double(12.0, 28.0));

	m_space->AddBody(cargo);
	SfxManager::Add(cargo, TYPE_DAMAGE);
}

bool AsteroidBeltField::IsRayOccluded(FrameId camFrameId, const vector3d &dirCam, double maxDist) const
{
	if (!m_space || !m_space->GetStarSystem() || !camFrameId.valid() || maxDist <= 1.0)
		return false;

	const vector3d normDir = dirCam.NormalizedSafe();
	if (normDir.LengthSqr() < 0.5)
		return false;

	const Frame *camFrame = Frame::GetFrame(camFrameId);
	if (!camFrame)
		return false;

	const double tRender = GetRenderInterpTime();
	const StarSystem *sys = m_space->GetStarSystem().Get();
	const uint32_t sysSeed = uint32_t(sys->GetSeed());
	const auto &belts = sys->GetAsteroidBelts();
	if (belts.empty())
		return false;

	auto rayEllipsoidHit = [](const vector3d &oLocal, const vector3d &dLocal, const vector3d &invS, double maxT) -> bool {
		const vector3d o(oLocal.x * invS.x, oLocal.y * invS.y, oLocal.z * invS.z);
		const vector3d d(dLocal.x * invS.x, dLocal.y * invS.y, dLocal.z * invS.z);
		const double a = d.LengthSqr();
		if (a <= 1e-18)
			return false;
		const double b = o.Dot(d);
		const double c = o.LengthSqr() - 1.0;
		if (c <= 0.0)
			return true; // camera inside ellipsoid
		const double disc = b * b - a * c;
		if (disc < 0.0)
			return false;
		const double t = (-b - std::sqrt(disc)) / a;
		return (t > 0.0 && t < maxT);
	};

	for (uint32_t beltIdx = 0; beltIdx < belts.size(); ++beltIdx) {
		const AsteroidBelt &belt = belts[beltIdx];
		const FrameId hostFrameId = m_space->ResolveBeltHostFrame(belt);
		if (!hostFrameId.valid())
			continue;

		const Frame *hf = Frame::GetFrame(hostFrameId);
		if (!hf)
			continue;

		const matrix4x4d hostToCam = hf->GetInterpTransformRelTo(camFrameId);
		const double hostMassKg = AsteroidBelt::ResolveHostMassKg(sys, belt);
		const matrix3x3d plane = belt.GetPlaneOrientationAtTime(tRender, hostMassKg);
		const vector3d camInHost = hostToCam.Inverse() * vector3d::Zero;
		const vector3d camInBelt = plane.Transpose() * camInHost;
		const matrix3x3d beltToCamRot = hostToCam.GetOrient() * plane;
		const vector3d dirBelt = (beltToCamRot.Transpose() * normDir).NormalizedSafe();
		const bool beltIsIcy = AsteroidBelt::IsIcyComposition(belt.composition);

		auto testBoulderEllipsoid = [&](const RockInstance &rock, double outerFullEnd, double outerMax) -> bool {
			auto depIt = m_depletedYield.find(rock.id);
			if (depIt != m_depletedYield.end() && depIt->second <= 0.0f)
				return false;
			const vector3d relRock = rock.pos - camInBelt;
			const double dSq = relRock.LengthSqr();
			if (dSq > outerMax * outerMax)
				return false;
			double fade = 1.0;
			if (dSq > outerFullEnd * outerFullEnd) {
				fade = 1.0 - Smoothstep(outerFullEnd, outerMax, std::sqrt(dSq));
			}
			const double uKeep = double((rock.id >> 16) & 0xFFFFU) * (1.0 / 65536.0);
			if (uKeep >= fade * fade)
				return false;
			const double scaledSize = rock.scale * fade;
			if (scaledSize <= 0.08)
				return false;

			const vector3f ax = beltIsIcy ? m_iceAxisScale[rock.variant] : m_rockAxisScale[rock.variant];
			const double maxR = std::max({ double(ax.x), double(ax.y), double(ax.z) }) * scaledSize * 1.12;
			const double proj = relRock.Dot(dirBelt);
			if (proj <= -maxR || (dSq - proj * proj) > maxR * maxR)
				return false;

			const double angle = rock.phase + rock.spinRate * m_elapsedTime;
			const matrix3x3d rockRot = matrix3x3d::Rotate(angle, rock.spinAxis);
			const vector3d oLocal = rockRot.Transpose() * (camInBelt - rock.pos);
			const vector3d dLocal = rockRot.Transpose() * dirBelt;
			const vector3d invS(
				1.0 / std::max(0.05, double(ax.x) * scaledSize * 1.03),
				1.0 / std::max(0.05, double(ax.y) * scaledSize * 1.03),
				1.0 / std::max(0.05, double(ax.z) * scaledSize * 1.03));
			return rayEllipsoidHit(oLocal, dLocal, invS, std::min(maxDist, outerMax));
		};

		for (uint32_t clIdx = 0; clIdx < belt.clusters.size(); ++clIdx) {
			const BeltCluster &cl = belt.clusters[clIdx];
			const vector3d clPos = belt.GetClusterPosInBeltLocal(cl);
			const vector3d rel = clPos - camInBelt;
			const double distSq = rel.LengthSqr();
			const bool clIsIcy = AsteroidBelt::IsIcyComposition(cl.composition);
			const int variant = int(cl.seed % uint32_t(NUM_ANCHOR_VARIANTS));
			const AnchorShapeDesc &shape = GetAnchorShape(sysSeed, variant, clIsIcy);
			const double maxAxis = std::max({ double(shape.axisScale.x), double(shape.axisScale.y), double(shape.axisScale.z) });
			const double maxAnchorR = cl.anchorRadiusM * maxAxis * 1.48;
			const double maxReach = std::min(maxDist, 2500000.0) + maxAnchorR;
			if (distSq <= maxReach * maxReach) {
				const vector3d oc = camInBelt - clPos;
				const double b = oc.Dot(dirBelt);
				const double c = oc.LengthSqr() - maxAnchorR * maxAnchorR;
				const double disc = b * b - c;
				if (disc >= 0.0) {
					const double sq = std::sqrt(disc);
					const double t0 = std::max(0.0, -b - sq);
					const double t1 = std::min(maxDist, -b + sq);
					if (t1 > t0) {
						const double spinAngle = double(cl.seed & 0xFFFFU) * 0.0001 + 0.0035 * m_elapsedTime;
						const matrix3x3d anchorRot = matrix3x3d::Rotate(spinAngle, vector3d(0.18, 0.96, 0.21).Normalized());
						const vector3d oLocal = anchorRot.Transpose() * oc;
						const vector3d dLocal = anchorRot.Transpose() * dirBelt;

						auto signedRadialAtT = [&](double t) -> double {
							const vector3d p = oLocal + dLocal * t;
							const vector3d u = vector3d(
								p.x / std::max(0.1, double(shape.axisScale.x)),
								p.y / std::max(0.1, double(shape.axisScale.y)),
								p.z / std::max(0.1, double(shape.axisScale.z))).NormalizedSafe();
							const vector3d surf = shape.EvalPoint((u.LengthSqr() > 0.5) ? u : vector3d(0.0, 1.0, 0.0), cl.anchorRadiusM);
							return p.Length() - surf.Length();
						};

						constexpr int STEPS = 64;
						if (signedRadialAtT(t0) <= 0.0)
							return true;
						for (int s = 1; s <= STEPS; ++s) {
							const double curT = t0 + (t1 - t0) * (double(s) / double(STEPS));
							if (signedRadialAtT(curT) <= 0.0)
								return true;
						}
					}
				}
			}

			const double clPocketR = cl.clusterRadiusKm * 1000.0 + 48000.0;
			if (distSq <= clPocketR * clPocketR) {
				for (const RockInstance &rock : GetOrBuildClusterPocket(belt, beltIdx, clIdx)) {
					if (testBoulderEllipsoid(rock, 24000.0, 48000.0))
						return true;
				}
			}
		}

		if (EvaluateTorusDensity(belt, camInBelt) > 0.0) {
			auto checkCachedSparse = [&](double cellSize, uint8_t tierId, double outerFull, double outerMax) -> bool {
				const int64_t cx = FloorCell(camInBelt.x, cellSize);
				const int64_t cy = FloorCell(camInBelt.y, cellSize);
				const int64_t cz = FloorCell(camInBelt.z, cellSize);
				for (int64_t dy = -1; dy <= 1; ++dy) {
					for (int64_t dz = -1; dz <= 1; ++dz) {
						for (int64_t dx = -1; dx <= 1; ++dx) {
							const CellKey key{ cx + dx, cy + dy, cz + dz, beltIdx, tierId };
							auto it = m_cellCache.find(key);
							if (it == m_cellCache.end() || !it->second.pocket.occupied)
								continue;
							for (const RockInstance &rock : it->second.pocket.rocks) {
								if (testBoulderEllipsoid(rock, outerFull, outerMax))
									return true;
							}
						}
					}
				}
				return false;
			};
			if (checkCachedSparse(CELL_LONE_POCKET, 0, 18000.0, 38000.0) ||
				checkCachedSparse(CELL_MEDIUM_CLUSTER, 1, 24000.0, 48000.0))
				return true;
		}
	}

	return false;
}

bool AsteroidBeltField::TraceRay(FrameId rayFrameId, const vector3d &startPos, const vector3d &dir, double maxLen, bool isMining, double &outHitDist)
{
	if (!m_space || !m_space->GetStarSystem() || maxLen <= 0.0)
		return false;

	const vector3d normDir = dir.NormalizedSafe();
	if (normDir.LengthSqr() < 0.5)
		return false;

	const double tNow = GetSimTimeNow();
	const StarSystem *sys = m_space->GetStarSystem().Get();
	const auto &belts = sys->GetAsteroidBelts();
	if (belts.empty())
		return false;

	Frame *rf = Frame::GetFrame(rayFrameId);

	for (uint32_t beltIdx = 0; beltIdx < belts.size(); ++beltIdx) {
		const AsteroidBelt &belt = belts[beltIdx];
		const FrameId hostFrameId = m_space->ResolveBeltHostFrame(belt);
		if (!hostFrameId.valid())
			continue;

		vector3d startHost = startPos;
		vector3d dirHost = normDir;
		if (rayFrameId != hostFrameId) {
			if (!rf)
				continue;
			const matrix3x3d rToHost = rf->GetOrientRelTo(hostFrameId);
			startHost = rToHost * startPos + rf->GetPositionRelTo(hostFrameId);
			dirHost = (rToHost * normDir).NormalizedSafe();
		}

		const double hostMassKg = AsteroidBelt::ResolveHostMassKg(sys, belt);
		const matrix3x3d plane = belt.GetPlaneOrientationAtTime(tNow, hostMassKg);
		const vector3d startBelt = plane.Transpose() * startHost;
		const vector3d dirBelt = plane.Transpose() * dirHost;

		bool hit = false;
		double bestT = maxLen;
		RockInstance bestRock{};
		bool hitAnchor = false;
		RingReserveGrade anchorGrade = belt.reserveGrade;

		const uint32_t sysSeed = uint32_t(sys->GetSeed());
		for (uint32_t clIdx = 0; clIdx < belt.clusters.size(); ++clIdx) {
			const BeltCluster &cl = belt.clusters[clIdx];
			const vector3d clPos = belt.GetClusterPosInBeltLocal(cl);
			const bool clIsIcy = AsteroidBelt::IsIcyComposition(cl.composition);
			const int variant = int(cl.seed % uint32_t(NUM_ANCHOR_VARIANTS));
			const AnchorShapeDesc &shape = GetAnchorShape(sysSeed, variant, clIsIcy);
			const double maxAxis = std::max({ double(shape.axisScale.x), double(shape.axisScale.y), double(shape.axisScale.z) });
			const double maxAnchorR = cl.anchorRadiusM * maxAxis * 1.48;
			const double maxR = std::max(cl.clusterRadiusKm * 1000.0, maxAnchorR) + maxLen + 500.0;
			if ((startBelt - clPos).LengthSqr() > maxR * maxR)
				continue;

			// Exact ray-surface intersection against sculpted anchor planetoid
			const vector3d oc = startBelt - clPos;
			const double b = oc.Dot(dirBelt);
			const double c = oc.LengthSqr() - maxAnchorR * maxAnchorR;
			const double disc = b * b - c;
			if (disc >= 0.0) {
				const double sq = std::sqrt(disc);
				const double t0 = std::max(0.0, -b - sq);
				const double t1 = std::min(bestT, -b + sq);
				if (t1 > t0) {
					const double spinAngle = double(cl.seed & 0xFFFFU) * 0.0001 + 0.0035 * m_elapsedTime;
					const matrix3x3d anchorRot = matrix3x3d::Rotate(spinAngle, vector3d(0.18, 0.96, 0.21).Normalized());
					const vector3d oLocal = anchorRot.Transpose() * oc;
					const vector3d dLocal = anchorRot.Transpose() * dirBelt;

					auto signedRadialAtT = [&](double t) -> double {
						const vector3d p = oLocal + dLocal * t;
						const vector3d u = vector3d(
							p.x / std::max(0.1, double(shape.axisScale.x)),
							p.y / std::max(0.1, double(shape.axisScale.y)),
							p.z / std::max(0.1, double(shape.axisScale.z))).NormalizedSafe();
						const vector3d surf = shape.EvalPoint((u.LengthSqr() > 0.5) ? u : vector3d(0.0, 1.0, 0.0), cl.anchorRadiusM);
						return p.Length() - surf.Length();
					};

					constexpr int STEPS = 48;
					double prevT = t0;
					double prevF = signedRadialAtT(prevT);
					for (int s = 1; s <= STEPS; ++s) {
						const double curT = t0 + (t1 - t0) * (double(s) / double(STEPS));
						const double curF = signedRadialAtT(curT);
						if (curF <= 0.0) {
							double lo = prevT, hi = curT;
							if (prevF > 0.0) {
								for (int it = 0; it < 8; ++it) {
									const double mid = 0.5 * (lo + hi);
									if (signedRadialAtT(mid) <= 0.0)
										hi = mid;
									else
										lo = mid;
								}
							}
							const double tAnchor = (prevF <= 0.0) ? prevT : hi;
							if (tAnchor < bestT) {
								bestT = tAnchor;
								bestRock.id = uint64_t(cl.id);
								bestRock.pos = clPos;
								bestRock.tier = RockTier::MEGA;
								hit = true;
								hitAnchor = true;
								anchorGrade = cl.reserveGrade;
							}
							break;
						}
						prevT = curT;
						prevF = curF;
					}
				}
			}

			for (const RockInstance &rock : GetOrBuildClusterPocket(belt, beltIdx, clIdx)) {
				auto depIt = m_depletedYield.find(rock.id);
				if (depIt != m_depletedYield.end() && depIt->second <= 0.0f)
					continue;
				double t = 0.0;
				if (RaySphereIntersect(startBelt, dirBelt, rock.pos, rock.collRadius, bestT, t)) {
					bestT = t;
					bestRock = rock;
					hit = true;
					hitAnchor = false;
				}
			}
		}

		auto traceSparse = [&](double cellSize, bool isMed) {
			const int64_t cx = FloorCell(startBelt.x, cellSize);
			const int64_t cy = FloorCell(startBelt.y, cellSize);
			const int64_t cz = FloorCell(startBelt.z, cellSize);
			for (int64_t dy = -1; dy <= 1; ++dy) {
				for (int64_t dz = -1; dz <= 1; ++dz) {
					for (int64_t dx = -1; dx <= 1; ++dx) {
						const SparsePocket &p = GetOrBuildSparsePocket(belt, beltIdx, cx + dx, cy + dy, cz + dz, isMed);
						if (!p.occupied)
							continue;
						const double maxR = p.radius + maxLen + 500.0;
						if ((startBelt - p.center).LengthSqr() > maxR * maxR)
							continue;
						for (const RockInstance &rock : p.rocks) {
							auto depIt = m_depletedYield.find(rock.id);
							if (depIt != m_depletedYield.end() && depIt->second <= 0.0f)
								continue;
							double t = 0.0;
							if (RaySphereIntersect(startBelt, dirBelt, rock.pos, rock.collRadius, bestT, t)) {
								bestT = t;
								bestRock = rock;
								hit = true;
								hitAnchor = false;
							}
						}
					}
				}
			}
		};
		traceSparse(CELL_LONE_POCKET, false);
		traceSparse(CELL_MEDIUM_CLUSTER, true);

		if (!hit)
			continue;

		outHitDist = bestT;

		if (isMining) {
			RingReserveGrade grade = hitAnchor ? anchorGrade : belt.reserveGrade;
			if (!hitAnchor)
				EvalBeltClusterBoost(belt, bestRock.pos, nullptr, &grade);

			if (hitAnchor) {
				const vector3d hitBelt = startBelt + dirBelt * bestT;
				const vector3d normalBelt = (hitBelt - bestRock.pos).NormalizedSafe();
				const vector3d hitHost = plane * hitBelt;
				const vector3d normalHost = (plane * normalBelt).NormalizedSafe();
				const vector3d rockVelHost = belt.GetPointVelInHostFrame(bestRock.pos, tNow, hostMassKg);
				SpawnMiningFragment(hostFrameId, hitHost, normalHost, rockVelHost, belt, grade);
			} else {
				float &yield = m_depletedYield.emplace(bestRock.id, 1.0f).first->second;
				if (yield > 0.0f) {
					double baseDrain = 0.14;
					switch (bestRock.tier) {
					case RockTier::PEBBLE: baseDrain = 0.34; break;
					case RockTier::SMALL:  baseDrain = 0.22; break;
					case RockTier::MEDIUM: baseDrain = 0.125; break;
					case RockTier::LARGE:  baseDrain = 0.07; break;
					case RockTier::MEGA:   baseDrain = 0.04; break;
					}
					const float drain = float(baseDrain / RingStyle::GetReserveMultiplier(grade));
					yield = std::max(0.0f, yield - drain);

					const vector3d hitBelt = startBelt + dirBelt * bestT;
					const vector3d normalBelt = (hitBelt - bestRock.pos).NormalizedSafe();
					const vector3d hitHost = plane * hitBelt;
					const vector3d normalHost = (plane * normalBelt).NormalizedSafe();
					const vector3d rockVelHost = belt.GetPointVelInHostFrame(bestRock.pos, tNow, hostMassKg);
					SpawnMiningFragment(hostFrameId, hitHost, normalHost, rockVelHost, belt, grade);

					if (m_depletedYield.size() > 4096) {
						m_depletedYield.clear();
					}
				}
			}
		}
		return true;
	}

	return false;
}

void AsteroidBeltField::ToJson(Json &out) const
{
	if (m_depletedYield.empty())
		return;

	out = Json::array();
	for (const auto &kv : m_depletedYield) {
		Json entry = Json::array();
		entry.push_back(std::to_string(kv.first));
		entry.push_back(kv.second);
		out.push_back(std::move(entry));
	}
}

void AsteroidBeltField::FromJson(const Json &in)
{
	m_depletedYield.clear();
	if (!in.is_array())
		return;

	for (const Json &entry : in) {
		if (!entry.is_array() || entry.size() < 2)
			continue;
		if (!entry[0].is_string() || !entry[1].is_number())
			continue;
		const std::string idStr = entry[0].get<std::string>();
		const uint64_t rockId = std::strtoull(idStr.c_str(), nullptr, 10);
		const float yield = Clamp(entry[1].get<float>(), 0.0f, 1.0f);
		m_depletedYield[rockId] = yield;
	}
}
