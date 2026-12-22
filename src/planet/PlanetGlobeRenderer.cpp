// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "PlanetGlobeRenderer.h"

#include "Body.h"
#include "GeoSphere.h"
#include "MathUtil.h"
#include "Pi.h"
#include "Random.h"
#include "SpaceStationType.h"
#include "galaxy/StarSystem.h"
#include "galaxy/SystemBody.h"
#include "graphics/Graphics.h"
#include "graphics/Light.h"
#include "graphics/RenderTarget.h"
#include "graphics/Renderer.h"
#include "matrix4x4.h"
#include "scenegraph/Model.h"
#include "vector3.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace {

static vector3d GetSystemBodyPosAtTime(const SystemBody *sb, double time)
{
	vector3d pos(0.0);
	for (const SystemBody *cur = sb; cur != nullptr; cur = cur->GetParent()) {
		if (!cur->GetParent())
			continue;
		const Orbit &orb = cur->GetOrbit();
		if (orb.GetSemiMajorAxis() > 0.0 && orb.GetEccentricity() >= 0.0 && orb.GetEccentricity() < 1.0) {
			pos += orb.OrbitalPosAtTime(time);
		}
	}
	return pos;
}

static double GetApproxStarLuminosity(const SystemBody *starSb)
{
	if (!starSb)
		return 1.0;
	const int idx = int(starSb->GetType());
	if (idx >= int(SystemBody::TYPE_STAR_M) && idx <= int(SystemBody::TYPE_STAR_MAX)) {
		return std::max(1e-4, StarSystem::starLuminosities[idx]);
	}
	const double m = std::max(0.08, starSb->GetMassInSols().ToDouble());
	return m * m * m;
}

static const SystemBody *FindPrimaryIlluminatorStar(const StarSystem *system, const SystemBody *sbody, const vector3d &bodyPos, double time)
{
	if (!sbody)
		return nullptr;
	if (sbody->GetSuperType() == SystemBody::SUPERTYPE_STAR)
		return sbody;

	for (const SystemBody *p = sbody->GetParent(); p != nullptr; p = p->GetParent()) {
		if (p->GetSuperType() == SystemBody::SUPERTYPE_STAR)
			return p;
	}

	if (!system)
		return nullptr;

	const SystemBody *bestStar = nullptr;
	double bestFlux = -1.0;
	for (const SystemBody *starSb : system->GetStars()) {
		if (!starSb)
			continue;
		const vector3d starPos = GetSystemBodyPosAtTime(starSb, time);
		const double dSq = std::max(1.0e12, (starPos - bodyPos).LengthSqr());
		const double flux = GetApproxStarLuminosity(starSb) / dSq;
		if (flux > bestFlux) {
			bestFlux = flux;
			bestStar = starSb;
		}
	}
	return bestStar;
}

static void SetupIsolatedFrontLitMultiStarLights(
	Graphics::Renderer *renderer,
	const StarSystem *system,
	const SystemBody *sbody,
	double time)
{
	const vector3f keyDir = vector3f(0.32f, 0.24f, 0.916f).Normalized();
	constexpr double kAU = 1.49598e11;
	const bool isGasGiant = (sbody && sbody->GetSuperType() == SystemBody::SUPERTYPE_GAS_GIANT);
	const float fallbackAU = isGasGiant ? 6.0f : 1.15f;

	if (!system || !sbody) {
		const Graphics::Light light(Graphics::Light::LIGHT_DIRECTIONAL, keyDir * float(fallbackAU * kAU), Color::WHITE, Color::WHITE);
		const float intensity = 1.0f;
		renderer->SetLights(1, &light);
		renderer->SetLightIntensity(1, &intensity);
		renderer->SetSpotLights(0, nullptr);
		return;
	}

	const vector3d bodyPos = GetSystemBodyPosAtTime(sbody, time);
	const SystemBody *primaryStar = FindPrimaryIlluminatorStar(system, sbody, bodyPos, time);
	if (!primaryStar) {
		const Graphics::Light light(Graphics::Light::LIGHT_DIRECTIONAL, keyDir * float(fallbackAU * kAU), Color::WHITE, Color::WHITE);
		const float intensity = 1.0f;
		renderer->SetLights(1, &light);
		renderer->SetLightIntensity(1, &intensity);
		renderer->SetSpotLights(0, nullptr);
		return;
	}

	const Color pCol = primaryStar->GetStarColor();
	// Blend slightly toward white so dim red dwarfs still show readable terrain contrast
	const Color pLightCol(
		uint8_t(Clamp(0.25 * 255.0 + 0.75 * double(pCol.r), 0.0, 255.0)),
		uint8_t(Clamp(0.25 * 255.0 + 0.75 * double(pCol.g), 0.0, 255.0)),
		uint8_t(Clamp(0.25 * 255.0 + 0.75 * double(pCol.b), 0.0, 255.0)),
		0);

	const vector3d primaryPos = GetSystemBodyPosAtTime(primaryStar, time);
	const vector3d relPrimary = primaryPos - bodyPos;
	const double primaryDistM = std::max(1.0e7, relPrimary.Length());
	const double primaryDistSq = std::max(1.0e14, relPrimary.LengthSqr());
	const double primaryLum = std::max(1e-4, GetApproxStarLuminosity(primaryStar));
	const double primaryFlux = primaryLum / primaryDistSq;
	const double primaryAz = std::atan2(relPrimary.z, relPrimary.x);

	const double effFluxAU = (primaryDistM / kAU) / std::sqrt(primaryLum);
	const double primaryLightAU = isGasGiant
		? Clamp(effFluxAU, 2.2, 35.0)
		: Clamp(std::pow(std::max(effFluxAU, 0.25), 0.35), 0.98, 2.35);
	const double primaryLightDistM = primaryLightAU * kAU;

	std::vector<Graphics::Light> lights;
	std::vector<float> intensities;
	lights.reserve(4);
	intensities.reserve(4);

	lights.emplace_back(Graphics::Light::LIGHT_DIRECTIONAL, keyDir * float(primaryLightDistM), pLightCol, pLightCol);
	intensities.push_back(1.0f);

	for (const SystemBody *starSb : system->GetStars()) {
		if (lights.size() >= 4)
			break;
		if (!starSb || starSb == primaryStar)
			continue;

		const vector3d relOther = GetSystemBodyPosAtTime(starSb, time) - bodyPos;
		const double otherDistSq = std::max(1.0e14, relOther.LengthSqr());
		const double otherFlux = GetApproxStarLuminosity(starSb) / otherDistSq;
		const double relFlux = (primaryFlux > 0.0) ? (otherFlux / primaryFlux) : 0.0;
		if (relFlux < 0.01)
			continue;

		const double dYaw = std::atan2(relOther.z, relOther.x) - primaryAz;
		const float cy = float(std::cos(dYaw));
		const float sy = float(std::sin(dYaw));
		const vector3f dir(
			keyDir.x * cy + keyDir.z * sy,
			keyDir.y,
			-keyDir.x * sy + keyDir.z * cy);

		const Color sCol = starSb->GetStarColor();
		const Color sLightCol(sCol.r, sCol.g, sCol.b, 0);
		const double secDistM = primaryLightDistM / std::sqrt(Clamp(relFlux, 0.01, 1.0));
		lights.emplace_back(Graphics::Light::LIGHT_DIRECTIONAL, dir.Normalized() * float(secDistM), sLightCol, sLightCol);
		intensities.push_back(Clamp(float(relFlux), 0.10f, 1.0f));
	}

	renderer->SetLights(uint32_t(lights.size()), lights.data());
	renderer->SetLightIntensity(uint32_t(intensities.size()), intensities.data());
	renderer->SetSpotLights(0, nullptr);
}

} // namespace

PlanetThumbnailRenderResult PlanetGlobeRenderer::RenderBodyThumbnail(
	Graphics::Renderer *renderer,
	Graphics::RenderTarget *target,
	Body *body,
	const SystemBody *sbody,
	const Color &starTint)
{
	PlanetThumbnailRenderResult result;
	if (!renderer || !target || !body || !sbody)
		return result;

	const Graphics::RenderTargetDesc &desc = target->GetDesc();
	const int rtW = std::max(1, int(desc.width));
	const int rtH = std::max(1, int(desc.height));

	Graphics::RenderTarget *prevRT = renderer->GetRenderTarget();
	const Graphics::ViewportExtents prevVP = renderer->GetViewport();
	const matrix4x4f prevProj = renderer->GetProjection();
	const matrix4x4f prevTrans = renderer->GetTransform();
	const Color prevAmbient = renderer->GetAmbientColor();
	const float prevFov = Graphics::GetFov();
	const float prevExposure = renderer->GetSceneExposure();
	renderer->SetSceneExposure(1.0f);

	const uint32_t prevNumLights = renderer->GetNumLights();
	Graphics::Light prevLights[4];
	const float prevIntensities[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
	for (uint32_t i = 0; i < std::min<uint32_t>(prevNumLights, 4); ++i) {
		prevLights[i] = renderer->GetLight(i);
	}

	renderer->SetRenderTarget(target);
	renderer->SetViewport({ 0, 0, rtW, rtH });

	constexpr float kFovY = 30.0f;
	float znear = 0.0f;
	float zfar = 0.0f;
	renderer->GetNearFarRange(znear, zfar);

	Graphics::SetFov(kFovY);
	renderer->SetProjection(matrix4x4f::InfinitePerspectiveMatrix(DEG2RAD(kFovY), float(rtW) / float(rtH), znear));
	renderer->SetTransform(matrix4x4f::Identity);
	renderer->ClearScreen(Color::BLANK, true);

	const bool isBlackHole = sbody->IsBlackHole();
	const bool isStar = (sbody->GetSuperType() == SystemBody::SUPERTYPE_STAR);
	const bool hasRings = sbody->HasRings();
	const double baseRadius = std::max(sbody->GetRadius(), 100.0);

	double frameRadius = baseRadius * 1.15;
	if (isBlackHole) {
		frameRadius = baseRadius * 3.8;
	} else if (isStar) {
		frameRadius = baseRadius * 1.85;
	} else if (hasRings) {
		frameRadius = std::max(baseRadius * 1.18, sbody->GetRings().maxRadius.ToDouble() * baseRadius * 1.08);
	}

	const double halfFovRad = DEG2RAD(double(kFovY) * 0.5);
	const double dist = frameRadius / std::sin(halfFovRad);

	const Color studioLightCol(
		uint8_t(Clamp(0.75 * 255.0 + 0.25 * double(starTint.r), 0.0, 255.0)),
		uint8_t(Clamp(0.75 * 255.0 + 0.25 * double(starTint.g), 0.0, 255.0)),
		uint8_t(Clamp(0.75 * 255.0 + 0.25 * double(starTint.b), 0.0, 255.0)),
		0);
	const vector3f lightDir = vector3f(0.58f, 0.34f, 0.74f).Normalized();
	const float thumbAU = (sbody->GetSuperType() == SystemBody::SUPERTYPE_GAS_GIANT) ? 6.0f : 1.15f;
	const Graphics::Light light(Graphics::Light::LIGHT_DIRECTIONAL, lightDir * (thumbAU * 1.49598e11f), studioLightCol, studioLightCol);
	const float intensity = 1.0f;
	renderer->SetLights(1, &light);
	renderer->SetLightIntensity(1, &intensity);
	renderer->SetSpotLights(0, nullptr);
	renderer->SetAmbientColor(Color(18, 20, 26, 255));

	const double yaw = double(sbody->GetSeed() & 0xFFu) * (2.0 * M_PI / 256.0);
	const double pitchDeg = hasRings ? 22.0 : 12.0;
	const double rollDeg = hasRings ? 14.0 : -8.0;

	const matrix4x4d viewTransform =
		matrix4x4d::RotateZMatrix(DEG2RAD(rollDeg)) *
		matrix4x4d::RotateXMatrix(DEG2RAD(pitchDeg)) *
		matrix4x4d::RotateYMatrix(yaw);

	GeoSphere::SetSuppressLODCapture(true);
	GeoSphere::SetForceMaxDepth(0);
	body->Render(renderer, nullptr, vector3d(0.0, 0.0, -dist), viewTransform);
	renderer->FlushCommandBuffers();
	GeoSphere::SetForceMaxDepth(-1);
	GeoSphere::SetSuppressLODCapture(false);

	result.isBlackHole = isBlackHole;
	result.isStar = isStar;
	if (!isBlackHole && dist > baseRadius * 1.01) {
		const double angularSin = Clamp(baseRadius / dist, 0.0, 0.99);
		const double angularTan = std::tan(std::asin(angularSin));
		result.sphereRadiusUV = 0.5f * float(angularTan / std::tan(halfFovRad)) * 0.985f;
	}
	result.rendered = true;

	renderer->SetRenderTarget(prevRT);
	renderer->SetViewport(prevVP);
	Graphics::SetFov(prevFov);
	renderer->SetProjection(prevProj);
	renderer->SetTransform(prevTrans);
	renderer->SetAmbientColor(prevAmbient);
	renderer->SetSceneExposure(prevExposure);
	if (prevNumLights > 0) {
		renderer->SetLights(std::min<uint32_t>(prevNumLights, 4), prevLights);
		renderer->SetLightIntensity(std::min<uint32_t>(prevNumLights, 4), prevIntensities);
	}
	return result;
}

PlanetThumbnailRenderResult PlanetGlobeRenderer::RenderStationThumbnail(
	Graphics::Renderer *renderer,
	Graphics::RenderTarget *target,
	const StarSystem *system,
	const SystemBody *sbody)
{
	PlanetThumbnailRenderResult result;
	if (!renderer || !target || !sbody)
		return result;

	const SpaceStationType *stType = nullptr;
	const std::string &stationTypeName = sbody->GetSpaceStationType();
	if (!stationTypeName.empty()) {
		stType = SpaceStationType::FindByName(stationTypeName);
	}
	if (!stType) {
		Random rand(sbody->GetSeed());
		stType = SpaceStationType::RandomStationType(rand, false);
	}
	if (!stType)
		return result;

	SceneGraph::Model *model = Pi::FindModel(stType->ModelName(), false);
	if (!model)
		return result;

	const Graphics::RenderTargetDesc &desc = target->GetDesc();
	const int rtW = std::max(1, int(desc.width));
	const int rtH = std::max(1, int(desc.height));

	Graphics::RenderTarget *prevRT = renderer->GetRenderTarget();
	const Graphics::ViewportExtents prevVP = renderer->GetViewport();
	const matrix4x4f prevProj = renderer->GetProjection();
	const matrix4x4f prevTrans = renderer->GetTransform();
	const Color prevAmbient = renderer->GetAmbientColor();
	const float prevFov = Graphics::GetFov();
	const float prevExposure = renderer->GetSceneExposure();
	renderer->SetSceneExposure(1.0f);

	const uint32_t prevNumLights = renderer->GetNumLights();
	Graphics::Light prevLights[4];
	const float prevIntensities[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
	for (uint32_t i = 0; i < std::min<uint32_t>(prevNumLights, 4); ++i) {
		prevLights[i] = renderer->GetLight(i);
	}

	renderer->SetRenderTarget(target);
	renderer->SetViewport({ 0, 0, rtW, rtH });

	constexpr float kFovY = 30.0f;
	float znear = 0.0f;
	float zfar = 0.0f;
	renderer->GetNearFarRange(znear, zfar);

	Graphics::SetFov(kFovY);
	renderer->SetProjection(matrix4x4f::InfinitePerspectiveMatrix(DEG2RAD(kFovY), float(rtW) / float(rtH), znear));
	renderer->SetTransform(matrix4x4f::Identity);
	renderer->ClearScreen(Color::BLANK, true);

	const double modelRadius = std::max(1.0, double(model->GetDrawClipRadius()));
	const double halfFovRad = DEG2RAD(double(kFovY) * 0.5);
	const double dist = (modelRadius * 1.45) / std::sin(halfFovRad);

	SetupIsolatedFrontLitMultiStarLights(renderer, nullptr, nullptr, 0.0);
	renderer->SetAmbientColor(Color(44, 50, 58, 255));

	const matrix4x4f mv =
		matrix4x4f::Translation(vector3f(0.0f, 0.0f, float(-dist))) *
		matrix4x4f::RotateZMatrix(float(DEG2RAD(-14.0))) *
		matrix4x4f::RotateXMatrix(float(DEG2RAD(24.0))) *
		matrix4x4f::RotateYMatrix(float(DEG2RAD(35.0)));

	model->Render(mv);
	renderer->FlushCommandBuffers();

	result.sphereRadiusUV = 0.37f;
	result.rendered = true;

	renderer->SetRenderTarget(prevRT);
	renderer->SetViewport(prevVP);
	Graphics::SetFov(prevFov);
	renderer->SetProjection(prevProj);
	renderer->SetTransform(prevTrans);
	renderer->SetAmbientColor(prevAmbient);
	renderer->SetSceneExposure(prevExposure);
	if (prevNumLights > 0) {
		renderer->SetLights(std::min<uint32_t>(prevNumLights, 4), prevLights);
		renderer->SetLightIntensity(std::min<uint32_t>(prevNumLights, 4), prevIntensities);
	}
	return result;
}

bool PlanetGlobeRenderer::RenderAtlasBodyLive3D(
	Graphics::Renderer *renderer,
	const StarSystem *system,
	Body *body,
	const SystemBody *sbody,
	const AtlasBody3DParams &params)
{
	if (!renderer || !body || !sbody || params.pixelRadius < 2.0f)
		return false;

	const Graphics::ViewportExtents vp = renderer->GetViewport();
	if (vp.w <= 0 || vp.h <= 0)
		return false;

	const matrix4x4f prevProj = renderer->GetProjection();
	const matrix4x4f prevTrans = renderer->GetTransform();
	const Color prevAmbient = renderer->GetAmbientColor();
	const float prevFov = Graphics::GetFov();
	const float prevExposure = renderer->GetSceneExposure();
	renderer->SetSceneExposure(1.0f);

	const uint32_t prevNumLights = renderer->GetNumLights();
	Graphics::Light prevLights[4];
	const float prevIntensities[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
	for (uint32_t i = 0; i < std::min<uint32_t>(prevNumLights, 4); ++i) {
		prevLights[i] = renderer->GetLight(i);
	}

	constexpr float kFovY = 26.0f;
	float znear = 0.0f;
	float zfar = 0.0f;
	renderer->GetNearFarRange(znear, zfar);
	const float aspect = float(vp.w) / float(vp.h);

	matrix4x4f proj = matrix4x4f::InfinitePerspectiveMatrix(DEG2RAD(kFovY), aspect, znear);
	proj[8] = -params.ndcCenter.x;
	proj[9] = -params.ndcCenter.y;

	Graphics::SetFov(kFovY);
	renderer->SetProjection(proj);
	renderer->SetTransform(matrix4x4f::Identity);
	renderer->ClearDepthBuffer();

	const bool isBlackHole = sbody->IsBlackHole();
	const bool hasRings = sbody->HasRings();
	const double baseRadius = std::max(sbody->GetRadius(), 100.0);
	const double halfFovRad = DEG2RAD(double(kFovY) * 0.5);

	double dist = (baseRadius * double(vp.h) * 0.5) / (std::max(1.0, double(params.pixelRadius)) * std::tan(halfFovRad));
	if (isBlackHole) {
		dist = std::max(baseRadius * 3.5, dist * 1.9);
	} else {
		dist = std::max(baseRadius * 2.2, dist);
	}

	SetupIsolatedFrontLitMultiStarLights(renderer, system, sbody, params.staticOrientation ? 0.0 : params.simTime);
	renderer->SetAmbientColor(Color(10, 12, 16, 255));

	const double phase0 = sbody->HasRotationPhase() ? sbody->GetRotationPhaseAtStart() : 0.0;
	const double rotPeriod = sbody->GetRotationPeriod();
	const double orbPeriod = sbody->GetOrbit().Period();
	double spinYaw = phase0;
	if (params.staticOrientation) {
		spinYaw = sbody->HasRotationPhase()
			? sbody->GetRotationPhaseAtStart()
			: (double(sbody->GetSeed() & 0xFFu) * (2.0 * M_PI / 256.0));
	} else if (sbody->IsRotating() && rotPeriod > 1e-3) {
		const bool isTidallyLocked = (orbPeriod > 1e-3) && (std::abs(rotPeriod - orbPeriod) / orbPeriod < 0.02);
		if (!isTidallyLocked) {
			const double omegaSynodic = (2.0 * M_PI / rotPeriod) - ((orbPeriod > 1e-3) ? (2.0 * M_PI / orbPeriod) : 0.0);
			spinYaw = std::fmod(phase0 - omegaSynodic * params.simTime, 2.0 * M_PI);
		}
	}
	const double pitchDeg = hasRings ? 22.0 : 12.0;
	const double rollDeg = hasRings ? 14.0 : Clamp(RAD2DEG(sbody->GetAxialTilt()) * 0.35, -18.0, 18.0);
	const matrix4x4d viewTransform =
		matrix4x4d::RotateZMatrix(DEG2RAD(rollDeg)) *
		matrix4x4d::RotateXMatrix(DEG2RAD(pitchDeg)) *
		matrix4x4d::RotateYMatrix(spinYaw);

	GeoSphere::SetSuppressLODCapture(true);
	GeoSphere::SetForceMaxDepth(0);
	body->Render(renderer, nullptr, vector3d(0.0, 0.0, -dist), viewTransform);
	renderer->FlushCommandBuffers();
	GeoSphere::SetForceMaxDepth(-1);
	GeoSphere::SetSuppressLODCapture(false);

	Graphics::SetFov(prevFov);
	renderer->SetProjection(prevProj);
	renderer->SetTransform(prevTrans);
	renderer->SetAmbientColor(prevAmbient);
	renderer->SetSceneExposure(prevExposure);
	if (prevNumLights > 0) {
		renderer->SetLights(std::min<uint32_t>(prevNumLights, 4), prevLights);
		renderer->SetLightIntensity(std::min<uint32_t>(prevNumLights, 4), prevIntensities);
	}
	return true;
}

bool PlanetGlobeRenderer::RenderAtlasStationLive3D(
	Graphics::Renderer *renderer,
	const StarSystem *system,
	const SystemBody *sbody,
	const AtlasBody3DParams &params)
{
	if (!renderer || !sbody || params.pixelRadius < 2.0f)
		return false;

	const SpaceStationType *stType = nullptr;
	const std::string &stationTypeName = sbody->GetSpaceStationType();
	if (!stationTypeName.empty()) {
		stType = SpaceStationType::FindByName(stationTypeName);
	}
	if (!stType) {
		Random rand(sbody->GetSeed());
		stType = SpaceStationType::RandomStationType(rand, false);
	}
	if (!stType)
		return false;

	SceneGraph::Model *model = Pi::FindModel(stType->ModelName(), false);
	if (!model)
		return false;

	const Graphics::ViewportExtents vp = renderer->GetViewport();
	if (vp.w <= 0 || vp.h <= 0)
		return false;

	const matrix4x4f prevProj = renderer->GetProjection();
	const matrix4x4f prevTrans = renderer->GetTransform();
	const Color prevAmbient = renderer->GetAmbientColor();
	const float prevFov = Graphics::GetFov();
	const float prevExposure = renderer->GetSceneExposure();
	renderer->SetSceneExposure(1.0f);

	const uint32_t prevNumLights = renderer->GetNumLights();
	Graphics::Light prevLights[4];
	const float prevIntensities[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
	for (uint32_t i = 0; i < std::min<uint32_t>(prevNumLights, 4); ++i) {
		prevLights[i] = renderer->GetLight(i);
	}

	constexpr float kFovY = 26.0f;
	float znear = 0.0f;
	float zfar = 0.0f;
	renderer->GetNearFarRange(znear, zfar);
	const float aspect = float(vp.w) / float(vp.h);

	matrix4x4f proj = matrix4x4f::InfinitePerspectiveMatrix(DEG2RAD(kFovY), aspect, znear);
	proj[8] = -params.ndcCenter.x;
	proj[9] = -params.ndcCenter.y;

	Graphics::SetFov(kFovY);
	renderer->SetProjection(proj);
	renderer->SetTransform(matrix4x4f::Identity);
	renderer->ClearDepthBuffer();

	const double modelRadius = std::max(1.0, double(model->GetDrawClipRadius()));
	const double halfFovRad = DEG2RAD(double(kFovY) * 0.5);
	const double dist = std::max(modelRadius * 2.4,
		(modelRadius * double(vp.h) * 0.5) / (std::max(1.0, double(params.pixelRadius)) * std::tan(halfFovRad)));

	SetupIsolatedFrontLitMultiStarLights(renderer, system, sbody, params.simTime);
	renderer->SetAmbientColor(Color(44, 50, 58, 255));

	const double staticYaw = DEG2RAD(35.0);
	const matrix4x4f mv =
		matrix4x4f::Translation(vector3f(0.0f, 0.0f, float(-dist))) *
		matrix4x4f::RotateZMatrix(float(DEG2RAD(-14.0))) *
		matrix4x4f::RotateXMatrix(float(DEG2RAD(24.0))) *
		matrix4x4f::RotateYMatrix(float(staticYaw));

	model->Render(mv);
	renderer->FlushCommandBuffers();

	Graphics::SetFov(prevFov);
	renderer->SetProjection(prevProj);
	renderer->SetTransform(prevTrans);
	renderer->SetAmbientColor(prevAmbient);
	renderer->SetSceneExposure(prevExposure);
	if (prevNumLights > 0) {
		renderer->SetLights(std::min<uint32_t>(prevNumLights, 4), prevLights);
		renderer->SetLightIntensity(std::min<uint32_t>(prevNumLights, 4), prevIntensities);
	}
	return true;
}
