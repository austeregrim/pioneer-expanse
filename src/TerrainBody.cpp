// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "TerrainBody.h"

#include "Frame.h"
#include "GameSaveError.h"
#include "GasGiant.h"
#include "GeoSphere.h"
#include "Json.h"
#include "Pi.h"
#include "Player.h"
#include "Space.h"
#include "galaxy/SystemBody.h"
#include "graphics/Renderer.h"

namespace {
	static bool s_preserveShrunkDepth = false;
	static double s_lastRenderScale = 1.0;
} // namespace

void TerrainBody::SetPreserveShrunkDepth(bool preserve)
{
	s_preserveShrunkDepth = preserve;
}

double TerrainBody::GetLastRenderScale()
{
	return s_lastRenderScale;
}

TerrainBody::TerrainBody(SystemBody *sbody) :
	Body(),
	m_sbody(sbody),
	m_mass(0)
{
	InitTerrainBody();
}

TerrainBody::~TerrainBody()
{
	m_baseSphere.reset();
}

void TerrainBody::InitTerrainBody()
{
	PROFILE_SCOPED()
	assert(m_sbody);
	m_mass = m_sbody->GetMass();
	if (!m_baseSphere) {
		if (SystemBody::SUPERTYPE_GAS_GIANT == m_sbody->GetSuperType()) {
			m_baseSphere.reset(new GasGiant(m_sbody));
		} else {
			m_baseSphere.reset(new GeoSphere(m_sbody));
		}
	}
	m_maxFeatureHeight = (m_baseSphere->GetMaxFeatureHeight() + 1.0) * m_sbody->GetRadius();
}

bool TerrainBody::IsBaseSphereReady() const
{
	return m_baseSphere ? m_baseSphere->IsReadyToRender() : false;
}

bool TerrainBody::HasBaseSphereFallback() const
{
	return m_baseSphere ? m_baseSphere->HasFallbackVisual() : false;
}

void TerrainBody::SaveToJson(Json &jsonObj, Space *space)
{
	Body::SaveToJson(jsonObj, space);

	Json terrainBodyObj({}); // Create JSON object to contain terrain body data.

	terrainBodyObj["index_for_system_body"] = space->GetIndexForSystemBody(m_sbody);

	jsonObj["terrain_body"] = terrainBodyObj; // Add terrain body object to supplied object.
}

TerrainBody::TerrainBody(const Json &jsonObj, Space *space) :
	Body(jsonObj, space)
{

	try {
		Json terrainBodyObj = jsonObj["terrain_body"];

		m_sbody = space->GetTerrainSystemBodyByIndex(terrainBodyObj["index_for_system_body"], GetLabel());
		if (m_sbody && m_sbody->GetName() != GetLabel())
			SetLabel(m_sbody->GetName().c_str());
	} catch (Json::type_error &) {
		throw SavedGameCorruptException();
	}

	InitTerrainBody();
}

void TerrainBody::Render(Graphics::Renderer *renderer, const Camera *camera, const vector3d &viewCoords, const matrix4x4d &viewTransform)
{
	matrix4x4d ftran = viewTransform;
	vector3d fpos = viewCoords;
	double rad = m_sbody->GetRadius();

	float znear, zfar;
	renderer->GetNearFarRange(znear, zfar);

	// Bodies (stars, gas giants, ringed planets, and zoomed-out worlds) exceeding
	// the far clipping plane are proportionally downscaled while preserving
	// view-space angular size and relative camera position.
	int shrink = 0;
	double shrinkScale = 1.0;
	double len = fpos.Length();
	double clipRad = std::max(rad, GetClipRadius());
	if (m_sbody->GetSuperType() == SystemBody::SUPERTYPE_STAR) {
		double dist_to_horizon;
		for (;;) {
			if (len < rad) // player inside radius case
				break;

			dist_to_horizon = sqrt(len * len - rad * rad);

			if (dist_to_horizon < zfar * 0.5)
				break;

			rad *= 0.25;
			clipRad *= 0.25;
			fpos = 0.25 * fpos;
			len *= 0.25;
			shrinkScale *= 0.25;
			++shrink;
		}
	} else {
		const bool inOwnRingField = (camera != nullptr && m_sbody->HasRings() && len <= clipRad * 1.02 && Pi::player && Pi::player->GetFrame() == GetFrame());
		if (!inOwnRingField) {
			while (len > rad * 1.08 && (len + clipRad) > double(zfar) * 0.45) {
				rad *= 0.25;
				clipRad *= 0.25;
				fpos = 0.25 * fpos;
				len *= 0.25;
				shrinkScale *= 0.25;
				++shrink;
			}
		}
	}
	s_lastRenderScale = shrinkScale;

	vector3d campos = fpos;
	ftran.ClearToRotOnly();
	campos = campos * ftran;

	campos = campos * (1.0 / rad); // position of camera relative to planet "model"

	std::vector<Camera::Shadow> shadows;
	if (camera) {
		camera->PrincipalShadows(this, 3, shadows);
		for (std::vector<Camera::Shadow>::iterator it = shadows.begin(), itEnd = shadows.end(); it != itEnd; ++it) {
			it->centre = ftran * it->centre;
		}
	}

	ftran.Scale(rad, rad, rad);

	const bool deferCloudsAfterRings = m_sbody->HasRings() &&
		(campos.Length() < m_sbody->GetRings().minRadius.ToDouble() * 0.98);
	m_baseSphere->SetDeferClouds(deferCloudsAfterRings);

	// translation not applied until patch render to fix jitter
	m_baseSphere->Render(renderer, ftran, -campos, rad, shadows);

	ftran.Translate(campos.x, campos.y, campos.z);
	SubRender(renderer, ftran, campos);

	if (deferCloudsAfterRings) {
		m_baseSphere->RenderDeferredClouds(renderer);
		m_baseSphere->SetDeferClouds(false);
	}

	//clear depth buffer, shrunken objects should not interact with foreground
	if (shrink && !s_preserveShrunkDepth)
		renderer->ClearDepthBuffer();
}

void TerrainBody::SetFrame(FrameId fId)
{
	Frame *f = Frame::GetFrame(GetFrame());

	if (f) {
		f->SetPlanetGeom(0, nullptr);
	}
	Body::SetFrame(fId);

	f = Frame::GetFrame(fId);
	if (f) {
		f->SetPlanetGeom(0, nullptr);
	}
}

double TerrainBody::GetTerrainHeight(const vector3d &pos_) const
{
	double radius = m_sbody->GetRadius();
	if (m_baseSphere) {
		return radius * (1.0 + m_baseSphere->GetTerrainHeight(pos_));
	} else {
		assert(0);
		return radius;
	}
}

vector3d TerrainBody::GetTerrainColor(const vector3d &pos, double heightNorm, const vector3d &norm) const
{
	if (m_baseSphere) {
		if (const Terrain *terrain = m_baseSphere->GetTerrain()) {
			return terrain->GetColor(pos, heightNorm, norm);
		}
	}
	return vector3d(0.55, 0.52, 0.48);
}

//static
void TerrainBody::OnChangeDetailLevel(Graphics::Renderer *r)
{
	BaseSphere::OnChangeDetailLevel(r);
}

const char *TerrainBody::GetHeightFractalName() const
{
	if (Terrain* terrain = m_baseSphere->GetTerrain()) {
		return terrain->GetHeightFractalName();
	}
	return nullptr;
}

const char* TerrainBody::GetColorFractalName() const
{
	if (Terrain *terrain = m_baseSphere->GetTerrain()) {
		return terrain->GetColorFractalName();
	}
	return nullptr;
}
