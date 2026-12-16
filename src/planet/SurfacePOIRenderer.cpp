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
#include "graphics/Renderer.h"
#include "graphics/RenderState.h"
#include "graphics/VertexArray.h"
#include "graphics/VertexBuffer.h"
#include "lua/LuaEvent.h"
#include "terrain/PlanetaryGeology.h"
#include "terrain/Terrain.h"

#include <algorithm>
#include <cmath>

namespace {

matrix3x3d BuildTangentOrientation(const vector3d &unitDir, double yawRad)
{
	vector3d east, north;
	PlanetaryGeology::GetTangentBasis(unitDir, east, north);
	const double c = std::cos(yawRad);
	const double s = std::sin(yawRad);
	vector3d right = (east * c + north * s).Normalized();
	vector3d forward = (unitDir.Cross(right)).Normalized();
	right = forward.Cross(unitDir).Normalized();
	return matrix3x3d::FromVectors(right, unitDir.Normalized(), forward);
}

std::unique_ptr<Graphics::MeshObject> BuildCrystalOrOreMesh(Graphics::Renderer *r, const Color &baseColor, bool facetedCrystal)
{
	Graphics::VertexArray va(Graphics::ATTRIB_POSITION | Graphics::ATTRIB_NORMAL | Graphics::ATTRIB_DIFFUSE);
	std::vector<uint16_t> indices;

	const int sides = facetedCrystal ? 6 : 8;
	const float height = facetedCrystal ? 4.2f : 2.6f;
	const float radius = facetedCrystal ? 1.8f : 2.3f;

	auto addTri = [&](const vector3f &a, const vector3f &b, const vector3f &c, const Color &col) {
		vector3f n = (b - a).Cross(c - a);
		if (n.LengthSqr() > 1e-8f)
			n = n.Normalized();
		else
			n = vector3f(0.f, 1.f, 0.f);
		uint16_t base = static_cast<uint16_t>(va.GetNumVerts());
		va.Add(a, col, n);
		va.Add(b, col, n);
		va.Add(c, col, n);
		indices.push_back(base);
		indices.push_back(base + 1);
		indices.push_back(base + 2);
	};

	vector3f apex(0.f, height, 0.f);
	vector3f baseCenter(0.f, -0.4f, 0.f);
	for (int i = 0; i < sides; ++i) {
		float a0 = float(i) * float(2.0 * M_PI) / float(sides);
		float a1 = float((i + 1) % sides) * float(2.0 * M_PI) / float(sides);
		float r0 = radius * (facetedCrystal ? 1.0f : (0.85f + 0.25f * std::sin(a0 * 3.f)));
		float r1 = radius * (facetedCrystal ? 1.0f : (0.85f + 0.25f * std::sin(a1 * 3.f)));
		vector3f p0(r0 * std::cos(a0), 0.2f, r0 * std::sin(a0));
		vector3f p1(r1 * std::cos(a1), 0.2f, r1 * std::sin(a1));
		Color shade(
			uint8_t(std::min(255, int(baseColor.r * (0.85f + 0.15f * std::cos(a0))))),
			uint8_t(std::min(255, int(baseColor.g * (0.85f + 0.15f * std::cos(a0))))),
			uint8_t(std::min(255, int(baseColor.b * (0.85f + 0.15f * std::cos(a0))))),
			255);
		addTri(p0, p1, apex, shade);
		addTri(p1, p0, baseCenter, shade);
	}

	auto idxBuf = r->CreateIndexBuffer(static_cast<Uint32>(indices.size()), Graphics::BUFFER_USAGE_STATIC, Graphics::INDEX_BUFFER_16BIT);
	Uint16 *ptr = idxBuf->Map16(Graphics::BUFFER_MAP_WRITE);
	std::copy(indices.begin(), indices.end(), ptr);
	idxBuf->Unmap();
	return std::unique_ptr<Graphics::MeshObject>(r->CreateMeshObjectFromArray(&va, idxBuf));
}

std::unique_ptr<Graphics::MeshObject> BuildPlumeConeMesh(Graphics::Renderer *r)
{
	Graphics::VertexArray va(Graphics::ATTRIB_POSITION | Graphics::ATTRIB_DIFFUSE);
	std::vector<uint16_t> indices;
	const int segs = 14;
	const int rings = 4;
	for (int ring = 0; ring <= rings; ++ring) {
		float t = float(ring) / float(rings);
		float rad = 0.12f + t * 0.88f;
		float y = t;
		uint8_t alpha = static_cast<uint8_t>(std::clamp((1.0f - t) * 165.0f, 12.0f, 165.0f));
		Color c(225, 240, 255, alpha);
		for (int s = 0; s < segs; ++s) {
			float ang = float(s) * float(2.0 * M_PI) / float(segs);
			va.Add(vector3f(rad * std::cos(ang), y, rad * std::sin(ang)), c);
		}
	}
	for (int ring = 0; ring < rings; ++ring) {
		for (int s = 0; s < segs; ++s) {
			int next = (s + 1) % segs;
			uint16_t i0 = static_cast<uint16_t>(ring * segs + s);
			uint16_t i1 = static_cast<uint16_t>(ring * segs + next);
			uint16_t i2 = static_cast<uint16_t>((ring + 1) * segs + s);
			uint16_t i3 = static_cast<uint16_t>((ring + 1) * segs + next);
			indices.push_back(i0);
			indices.push_back(i2);
			indices.push_back(i1);
			indices.push_back(i1);
			indices.push_back(i2);
			indices.push_back(i3);
		}
	}
	auto idxBuf = r->CreateIndexBuffer(static_cast<Uint32>(indices.size()), Graphics::BUFFER_USAGE_STATIC, Graphics::INDEX_BUFFER_16BIT);
	Uint16 *ptr = idxBuf->Map16(Graphics::BUFFER_MAP_WRITE);
	std::copy(indices.begin(), indices.end(), ptr);
	idxBuf->Unmap();
	return std::unique_ptr<Graphics::MeshObject>(r->CreateMeshObjectFromArray(&va, idxBuf));
}

std::unique_ptr<Graphics::MeshObject> BuildWreckHullMesh(Graphics::Renderer *r,
	std::vector<vector3f> &outColVerts, std::vector<uint32_t> &outColIndices)
{
	Graphics::VertexArray va(Graphics::ATTRIB_POSITION | Graphics::ATTRIB_NORMAL | Graphics::ATTRIB_DIFFUSE);
	std::vector<uint16_t> indices;

	auto addBox = [&](const vector3f &c, const vector3f &h, const Color &col) {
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
			const vector3f &a = v[faces[f][0]];
			const vector3f &b = v[faces[f][1]];
			const vector3f &d = v[faces[f][2]];
			const vector3f &e = v[faces[f][3]];
			vector3f n = (b - a).Cross(d - a).Normalized();
			uint16_t base = static_cast<uint16_t>(va.GetNumVerts());
			va.Add(a, col, n);
			va.Add(b, col, n);
			va.Add(d, col, n);
			va.Add(e, col, n);
			indices.push_back(base); indices.push_back(base + 1); indices.push_back(base + 2);
			indices.push_back(base); indices.push_back(base + 2); indices.push_back(base + 3);

			uint32_t cbase = static_cast<uint32_t>(outColVerts.size());
			outColVerts.push_back(a); outColVerts.push_back(b); outColVerts.push_back(d); outColVerts.push_back(e);
			outColIndices.push_back(cbase); outColIndices.push_back(cbase + 1); outColIndices.push_back(cbase + 2);
			outColIndices.push_back(cbase); outColIndices.push_back(cbase + 2); outColIndices.push_back(cbase + 3);
		}
	};

	// Main fuselage (partially buried, pitched)
	addBox(vector3f(0.f, 2.2f, 0.f), vector3f(4.8f, 2.4f, 11.5f), Color(115, 122, 128, 255));
	// Port & starboard broken delta wings
	addBox(vector3f(-8.5f, 1.5f, -2.0f), vector3f(5.5f, 0.7f, 6.0f), Color(92, 98, 105, 255));
	addBox(vector3f(7.8f, 2.1f, -3.5f), vector3f(4.2f, 0.7f, 5.2f), Color(138, 110, 82, 255));
	// Rear thruster block
	addBox(vector3f(0.f, 2.6f, -12.5f), vector3f(3.6f, 2.0f, 3.0f), Color(62, 65, 70, 255));

	auto idxBuf = r->CreateIndexBuffer(static_cast<Uint32>(indices.size()), Graphics::BUFFER_USAGE_STATIC, Graphics::INDEX_BUFFER_16BIT);
	Uint16 *ptr = idxBuf->Map16(Graphics::BUFFER_MAP_WRITE);
	std::copy(indices.begin(), indices.end(), ptr);
	idxBuf->Unmap();
	return std::unique_ptr<Graphics::MeshObject>(r->CreateMeshObjectFromArray(&va, idxBuf));
}

std::unique_ptr<Graphics::MeshObject> BuildTrenchMesh(Graphics::Renderer *r)
{
	Graphics::VertexArray va(Graphics::ATTRIB_POSITION | Graphics::ATTRIB_NORMAL | Graphics::ATTRIB_DIFFUSE);
	std::vector<uint16_t> indices;
	const vector3f n(0.f, 1.f, 0.f);
	const Color scorch(28, 25, 24, 255);
	va.Add(vector3f(-6.5f, 0.15f, -36.0f), scorch, n);
	va.Add(vector3f(6.5f, 0.15f, -36.0f), scorch, n);
	va.Add(vector3f(4.8f, 0.15f, 12.0f), scorch, n);
	va.Add(vector3f(-4.8f, 0.15f, 12.0f), scorch, n);
	indices = { 0, 1, 2, 0, 2, 3 };
	auto idxBuf = r->CreateIndexBuffer(static_cast<Uint32>(indices.size()), Graphics::BUFFER_USAGE_STATIC, Graphics::INDEX_BUFFER_16BIT);
	Uint16 *ptr = idxBuf->Map16(Graphics::BUFFER_MAP_WRITE);
	std::copy(indices.begin(), indices.end(), ptr);
	idxBuf->Unmap();
	return std::unique_ptr<Graphics::MeshObject>(r->CreateMeshObjectFromArray(&va, idxBuf));
}

std::unique_ptr<Graphics::MeshObject> BuildLifePodMesh(Graphics::Renderer *r)
{
	Graphics::VertexArray va(Graphics::ATTRIB_POSITION | Graphics::ATTRIB_NORMAL | Graphics::ATTRIB_DIFFUSE);
	std::vector<uint16_t> indices;

	auto addBox = [&](const vector3f &c, const vector3f &h, const Color &col) {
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
			const vector3f &a = v[faces[f][0]];
			const vector3f &b = v[faces[f][1]];
			const vector3f &d = v[faces[f][2]];
			const vector3f &e = v[faces[f][3]];
			vector3f n = (b - a).Cross(d - a).Normalized();
			uint16_t base = static_cast<uint16_t>(va.GetNumVerts());
			va.Add(a, col, n);
			va.Add(b, col, n);
			va.Add(d, col, n);
			va.Add(e, col, n);
			indices.push_back(base); indices.push_back(base + 1); indices.push_back(base + 2);
			indices.push_back(base); indices.push_back(base + 2); indices.push_back(base + 3);
		}
	};

	const Color whiteHull(225, 220, 210, 255);
	const Color orangeTrim(235, 130, 40, 255);
	addBox(vector3f(6.5f, 0.55f, 6.0f), vector3f(1.1f, 0.55f, 0.6f), whiteHull);
	addBox(vector3f(6.5f, 0.95f, 6.0f), vector3f(0.45f, 0.18f, 0.62f), orangeTrim);
	addBox(vector3f(-5.5f, 0.55f, 8.5f), vector3f(0.6f, 0.55f, 1.1f), whiteHull);
	addBox(vector3f(-5.5f, 0.95f, 8.5f), vector3f(0.62f, 0.18f, 0.45f), orangeTrim);

	auto idxBuf = r->CreateIndexBuffer(static_cast<Uint32>(indices.size()), Graphics::BUFFER_USAGE_STATIC, Graphics::INDEX_BUFFER_16BIT);
	Uint16 *ptr = idxBuf->Map16(Graphics::BUFFER_MAP_WRITE);
	std::copy(indices.begin(), indices.end(), ptr);
	idxBuf->Unmap();
	return std::unique_ptr<Graphics::MeshObject>(r->CreateMeshObjectFromArray(&va, idxBuf));
}

std::unique_ptr<Graphics::MeshObject> BuildBeaconMesh(Graphics::Renderer *r)
{
	Graphics::VertexArray va(Graphics::ATTRIB_POSITION | Graphics::ATTRIB_DIFFUSE);
	std::vector<uint16_t> indices;
	const Color glow(255, 125, 45, 220);
	const float s = 1.2f;
	va.Add(vector3f(0.f, s, 0.f), glow);
	va.Add(vector3f(-s, 0.f, -s), glow);
	va.Add(vector3f(s, 0.f, -s), glow);
	va.Add(vector3f(s, 0.f, s), glow);
	va.Add(vector3f(-s, 0.f, s), glow);
	va.Add(vector3f(0.f, -s, 0.f), glow);
	indices = {
		0, 1, 2, 0, 2, 3, 0, 3, 4, 0, 4, 1,
		5, 2, 1, 5, 3, 2, 5, 4, 3, 5, 1, 4
	};
	auto idxBuf = r->CreateIndexBuffer(static_cast<Uint32>(indices.size()), Graphics::BUFFER_USAGE_STATIC, Graphics::INDEX_BUFFER_16BIT);
	Uint16 *ptr = idxBuf->Map16(Graphics::BUFFER_MAP_WRITE);
	std::copy(indices.begin(), indices.end(), ptr);
	idxBuf->Unmap();
	return std::unique_ptr<Graphics::MeshObject>(r->CreateMeshObjectFromArray(&va, idxBuf));
}

} // namespace

SurfacePOIRenderer::SurfacePOIRenderer(Planet *planet) :
	m_planet(planet)
{
}

SurfacePOIRenderer::~SurfacePOIRenderer()
{
	ClearWreckCollision();
}

void SurfacePOIRenderer::EnsureInitialized()
{
	if (m_poisInitialized || !m_planet || !m_planet->GetSystemBody())
		return;
	m_poisInitialized = true;

	const SystemBody *sb = m_planet->GetSystemBody();
	const Terrain *terrain = m_planet->GetBaseSphere() ? m_planet->GetBaseSphere()->GetTerrain() : nullptr;
	std::vector<SurfacePOI> pois = SurfaceFeatureGenerator::GetOrGeneratePOIs(sb, terrain);

	m_entries.clear();
	m_entries.reserve(pois.size());
	for (const auto &poi : pois) {
		POIRenderEntry entry;
		entry.poi = poi;
		entry.posRotM = poi.unitDir * m_planet->GetTerrainHeight(poi.unitDir);
		Random rng(poi.id ^ 0x9E3779B9u);
		entry.tangentOrient = BuildTangentOrientation(poi.unitDir, rng.Double(0.0, 2.0 * M_PI));

		if (poi.kind == SurfacePOIKind::DIAMOND_CRATER || poi.kind == SurfacePOIKind::PRECIOUS_METAL_CRATER) {
			constexpr int count = 7;
			for (int i = 0; i < count; ++i) {
				MineralNode node;
				double ang = rng.Double(0.0, 2.0 * M_PI);
				double dist = rng.Double(6.0, 42.0);
				node.localOffset = vector3d(dist * std::cos(ang), 0.0, dist * std::sin(ang));
				node.scale = rng.Double(0.85, 1.55);
				node.orient = BuildTangentOrientation(poi.unitDir, rng.Double(0.0, 2.0 * M_PI));
				entry.nodes.push_back(node);
			}
		}
		m_entries.push_back(std::move(entry));
	}
}

void SurfacePOIRenderer::EnsureGraphicsResources(Graphics::Renderer *r)
{
	if (m_gpuInitialized || !r)
		return;
	m_gpuInitialized = true;

	m_diamondMesh = BuildCrystalOrOreMesh(r, Color(155, 230, 255, 255), true);
	m_metalMesh = BuildCrystalOrOreMesh(r, Color(235, 195, 105, 255), false);
	m_plumeMesh = BuildPlumeConeMesh(r);
	std::vector<vector3f> colVerts;
	std::vector<uint32_t> colIndices;
	m_wreckMesh = BuildWreckHullMesh(r, colVerts, colIndices);
	m_trenchMesh = BuildTrenchMesh(r);
	m_lifePodMesh = BuildLifePodMesh(r);
	m_beaconMesh = BuildBeaconMesh(r);

	if (!colVerts.empty() && !colIndices.empty()) {
		const std::vector<Uint32> triFlags(colIndices.size() / 3, 0u);
		m_wreckGeomTree = std::make_unique<GeomTree>(
			int(colVerts.size()), int(colIndices.size() / 3),
			colVerts, colIndices, triFlags);
	}

	Graphics::MaterialDescriptor solidDesc;
	solidDesc.lighting = true;
	solidDesc.vertexColors = true;
	Graphics::RenderStateDesc solidRsd;
	m_solidMat.reset(r->CreateMaterial("vtxColor", solidDesc, solidRsd, m_diamondMesh->GetFormat()));

	Graphics::MaterialDescriptor plumeDesc;
	plumeDesc.lighting = false;
	plumeDesc.vertexColors = true;
	Graphics::RenderStateDesc plumeRsd;
	plumeRsd.blendMode = Graphics::BLEND_ALPHA;
	plumeRsd.depthWrite = false;
	plumeRsd.cullMode = Graphics::CULL_NONE;
	m_plumeMat.reset(r->CreateMaterial("vtxColor", plumeDesc, plumeRsd, m_plumeMesh->GetFormat()));

	m_beaconMat.reset(r->CreateMaterial("vtxColor", plumeDesc, plumeRsd, m_beaconMesh->GetFormat()));
}

void SurfacePOIRenderer::ClearWreckCollision()
{
	if (!m_wreckGeoms.empty()) {
		Frame *rf = Frame::GetFrame(m_wreckGeomFrame);
		for (auto &kv : m_wreckGeoms) {
			if (rf && kv.second)
				rf->RemoveStaticGeom(kv.second);
			delete kv.second;
		}
		m_wreckGeoms.clear();
	}
	m_wreckGeomFrame = FrameId{};
}

void SurfacePOIRenderer::UpdateWreckCollision(const vector3d &playerPosRotM)
{
	if (!m_planet || !m_wreckGeomTree)
		return;
	Frame *pf = Frame::GetFrame(m_planet->GetFrame());
	if (!pf)
		return;
	FrameId rotFrameId = pf->GetRotFrame();
	Frame *rf = Frame::GetFrame(rotFrameId);
	if (!rf)
		return;

	if (m_wreckGeomFrame != rotFrameId) {
		ClearWreckCollision();
		m_wreckGeomFrame = rotFrameId;
	}

	for (const auto &entry : m_entries) {
		if (entry.poi.kind != SurfacePOIKind::CRASHED_WRECK)
			continue;
		const double dist = (playerPosRotM - entry.posRotM).Length();
		auto it = m_wreckGeoms.find(entry.poi.id);
		if (dist < 3000.0) {
			if (it == m_wreckGeoms.end()) {
				Geom *g = new Geom(m_wreckGeomTree.get(), matrix4x4d(entry.tangentOrient), entry.posRotM, m_planet);
				rf->AddStaticGeom(g);
				m_wreckGeoms[entry.poi.id] = g;
			}
		} else if (it != m_wreckGeoms.end()) {
			rf->RemoveStaticGeom(it->second);
			delete it->second;
			m_wreckGeoms.erase(it);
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
	UpdateWreckCollision(playerPosRotM);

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
	EnsureInitialized();
	if (m_entries.empty())
		return;
	EnsureGraphicsResources(r);
	if (!m_solidMat || !m_plumeMat)
		return;

	for (const auto &entry : m_entries) {
		const SurfacePOI &poi = entry.poi;
		const double distCam = (entry.posRotM - camPos).Length();

		if (poi.plumeHeightM > 0.0 && distCam < 45000.0) {
			const double phase = m_animTime * 1.6 + double(poi.id & 0xFF);
			const double pulse = 0.85 + 0.15 * std::sin(phase);
			const double h = poi.plumeHeightM * pulse;
			const double w = (poi.kind == SurfacePOIKind::VOLCANIC_CALDERA) ? 42.0 : 18.0;
			matrix4x4d model = matrix4x4d::Translation(entry.posRotM) * matrix4x4d(entry.tangentOrient) *
				matrix4x4d::ScaleMatrix(w, h, w);
			r->SetTransform(matrix4x4f(viewTran * model));
			r->DrawMesh(m_plumeMesh.get(), m_plumeMat.get());
		}

		if ((poi.kind == SurfacePOIKind::DIAMOND_CRATER || poi.kind == SurfacePOIKind::PRECIOUS_METAL_CRATER) && distCam < 18000.0) {
			Graphics::MeshObject *mesh = (poi.kind == SurfacePOIKind::DIAMOND_CRATER) ? m_diamondMesh.get() : m_metalMesh.get();
			for (const auto &node : entry.nodes) {
				vector3d worldOff = entry.tangentOrient * node.localOffset;
				vector3d dir = (entry.posRotM + worldOff).Normalized();
				vector3d nodePos = dir * m_planet->GetTerrainHeight(dir);
				matrix4x4d model = matrix4x4d::Translation(nodePos) * matrix4x4d(node.orient) *
					matrix4x4d::ScaleMatrix(node.scale, node.scale, node.scale);
				r->SetTransform(matrix4x4f(viewTran * model));
				r->DrawMesh(mesh, m_solidMat.get());
			}
		}

		if (poi.kind == SurfacePOIKind::CRASHED_WRECK && distCam < 35000.0) {
			matrix4x4d base = matrix4x4d::Translation(entry.posRotM) * matrix4x4d(entry.tangentOrient);
			r->SetTransform(matrix4x4f(viewTran * base));
			r->DrawMesh(m_trenchMesh.get(), m_solidMat.get());
			r->DrawMesh(m_wreckMesh.get(), m_solidMat.get());
			if (m_lifePodMesh)
				r->DrawMesh(m_lifePodMesh.get(), m_solidMat.get());

			const double blink = 0.5 + 0.5 * std::sin(m_animTime * 4.2 + double(poi.id & 0x3F));
			if (blink > 0.35 && m_beaconMat && m_beaconMesh) {
				matrix4x4d beaconTf = base * matrix4x4d::Translation(vector3d(0.0, 5.5, 2.0)) *
					matrix4x4d::ScaleMatrix(1.0 + blink * 0.8);
				r->SetTransform(matrix4x4f(viewTran * beaconTf));
				r->DrawMesh(m_beaconMesh.get(), m_beaconMat.get());
			}
		}
	}
}
