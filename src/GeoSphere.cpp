// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "GeoSphere.h"

#include "Body.h"
#include "Frame.h"
#include "Game.h"
#include "GameConfig.h"
#include "GeoPatch.h"
#include "GeoPatchContext.h"
#include "GeoPatchJobs.h"
#include "ObjectViewerView.h"
#include "Pi.h"
#include "Player.h"
#include "RefCounted.h"
#include "Ship.h"
#include "galaxy/AtmosphereParameters.h"
#include "galaxy/StarSystem.h"
#include "galaxy/SystemBody.h"
#include "planet/WeatherSystem.h"
#include "graphics/Drawables.h"
#include "graphics/Frustum.h"
#include "graphics/Graphics.h"
#include "graphics/Material.h"
#include "graphics/RenderState.h"
#include "graphics/Renderer.h"
#include "graphics/Texture.h"
#include "graphics/TextureBuilder.h"
#include "graphics/Types.h"
#include "graphics/VertexArray.h"
#include "perlin.h"
#include "utils.h"
#include "vcacheopt/vcacheopt.h"
#include <algorithm>
#include <cstring>
#include <deque>

RefCountedPtr<GeoPatchContext> GeoSphere::s_patchContext;

// must be odd numbers
static const int detail_edgeLen[5] = {
	//7, 15, 25, 35, 55 -- old non power-of-2+1 values
	// some detail settings duplicated intentionally
	// in real terms provides only 3 settings
	// however this value is still used for gas giants
	// with 5 distinct settings elsewhere
	9, 17, 17, 33, 33
};

static const double detail_targetTriLength[5] = { 80.0, 50.0, 32.0, 22.0, 14.0 };
static std::vector<GeoSphere *> s_allGeospheres;
static Uint32 s_debugFlags = GeoSphere::DebugFlags::DEBUG_NONE;

void GeoSphere::InitGeoSphere()
{
	s_patchContext.Reset(new GeoPatchContext(detail_edgeLen[Pi::detail.planets > 4 ? 4 : Pi::detail.planets]));
}

void GeoSphere::UninitGeoSphere()
{
	assert(s_patchContext.Unique());
	s_patchContext.Reset();
}

static void print_info(const SystemBody *sbody, const Terrain *terrain)
{
	Log::Verbose(
		"Geosphere Init for {}:\n" \
		"\theight fractal: {}\n" \
		"\tcolour fractal: {}\n" \
		"\tseed: {}\n",
		sbody->GetName(), terrain->GetHeightFractalName(), terrain->GetColorFractalName(), sbody->GetSeed());
}

// static
void GeoSphere::UpdateAllGeoSpheres()
{
	PROFILE_SCOPED()
	for (std::vector<GeoSphere *>::iterator i = s_allGeospheres.begin(); i != s_allGeospheres.end(); ++i) {
		(*i)->Update();
	}
}

// static
void GeoSphere::OnChangeGeoSphereDetailLevel()
{
	s_patchContext.Reset(new GeoPatchContext(detail_edgeLen[Pi::detail.planets > 4 ? 4 : Pi::detail.planets]));

	// reinit the geosphere terrain data
	for (std::vector<GeoSphere *>::iterator i = s_allGeospheres.begin(); i != s_allGeospheres.end(); ++i) {
		// clearout anything we don't need
		(*i)->Reset();

		// reinit the terrain with the new settings
		(*i)->m_terrain.Reset(Terrain::InstanceTerrain((*i)->GetSystemBody()));
		print_info((*i)->GetSystemBody(), (*i)->m_terrain.Get());

		// Reload the surface and atmosphere material (scattering option)
		if ((*i)->m_surfaceMaterial.Valid()) {
			(*i)->SetUpMaterials();
		}
	}
}

//static
bool GeoSphere::OnAddQuadSplitResult(const SystemPath &path, SQuadSplitResult *res)
{
	// Find the correct GeoSphere via it's system path, and give it the split result
	for (std::vector<GeoSphere *>::iterator i = s_allGeospheres.begin(), iEnd = s_allGeospheres.end(); i != iEnd; ++i) {
		if (path == (*i)->GetSystemBody()->GetPath()) {
			(*i)->AddQuadSplitResult(res);
			return true;
		}
	}
	// GeoSphere not found to return the data to, cancel and delete it instead
	if (res) {
		res->OnCancel();
		delete res;
	}
	return false;
}

//static
bool GeoSphere::OnAddSingleSplitResult(const SystemPath &path, SSingleSplitResult *res)
{
	// Find the correct GeoSphere via it's system path, and give it the split result
	for (std::vector<GeoSphere *>::iterator i = s_allGeospheres.begin(), iEnd = s_allGeospheres.end(); i != iEnd; ++i) {
		if (path == (*i)->GetSystemBody()->GetPath()) {
			(*i)->AddSingleSplitResult(res);
			return true;
		}
	}
	// GeoSphere not found to return the data to, cancel and delete it instead
	if (res) {
		res->OnCancel();
		delete res;
	}
	return false;
}

//static
void GeoSphere::SetDebugFlags(Uint32 flags)
{
	s_debugFlags = flags;
}

//static
Uint32 GeoSphere::GetDebugFlags()
{
	return s_debugFlags;
}

void GeoSphere::Reset()
{
	{
		std::deque<SSingleSplitResult *>::iterator iter = mSingleSplitResults.begin();
		while (iter != mSingleSplitResults.end()) {
			// finally pass SplitResults
			SSingleSplitResult *psr = (*iter);
			assert(psr);

			psr->OnCancel();

			// tidyup
			delete psr;

			// Next!
			++iter;
		}
		mSingleSplitResults.clear();
	}

	{
		std::deque<SQuadSplitResult *>::iterator iter = mQuadSplitResults.begin();
		while (iter != mQuadSplitResults.end()) {
			// finally pass SplitResults
			SQuadSplitResult *psr = (*iter);
			assert(psr);

			psr->OnCancel();

			// tidyup
			delete psr;

			// Next!
			++iter;
		}
		mQuadSplitResults.clear();
	}

	for (int p = 0; p < NUM_PATCHES; p++) {
		// delete patches
		if (m_patches[p]) {
			m_patches[p].reset();
		}
	}

	CalculateMaxPatchDepth();

	m_visiblePatches.reserve(1024);

	m_preloadActive = false;
	m_initStage = eBuildFirstPatches;
}

GeoSphere::GeoSphere(const SystemBody *body) :
	BaseSphere(body),
	m_hasTempCampos(false),
	m_tempCampos(0.0),
	m_tempFrustum(800, 600, 0.5, 1.0, 1000.0),
	m_preloadActive(false),
	m_preloadCampos(0.0),
	m_preloadDir(0.0),
	m_initStage(eBuildFirstPatches),
	m_maxDepth(0)
{
	print_info(body, m_terrain.Get());

	s_allGeospheres.emplace_back(this);

	CalculateMaxPatchDepth();

	m_visiblePatches.reserve(1024);

	if (Pi::config->Int("SortGeoPatches") == 0) {
		SetDebugFlags(GetDebugFlags() & ~DebugFlags::DEBUG_SORTGEOPATCHES);
	} else {
		SetDebugFlags(GetDebugFlags() | DebugFlags::DEBUG_SORTGEOPATCHES);
	}

	//SetUpMaterials is not called until first Render since light count is zero :)
}

GeoSphere::~GeoSphere()
{
	// update thread should not be able to access us now, so we can safely continue to delete
	assert(std::count(s_allGeospheres.begin(), s_allGeospheres.end(), this) == 1);
	s_allGeospheres.erase(std::find(s_allGeospheres.begin(), s_allGeospheres.end(), this));
}

bool GeoSphere::AddQuadSplitResult(SQuadSplitResult *res)
{
	bool result = false;
	assert(res);
	assert(mQuadSplitResults.size() < MAX_SPLIT_OPERATIONS);
	if (mQuadSplitResults.size() < MAX_SPLIT_OPERATIONS) {
		mQuadSplitResults.emplace_back(res);
		result = true;
	}
	return result;
}

bool GeoSphere::AddSingleSplitResult(SSingleSplitResult *res)
{
	bool result = false;
	assert(res);
	assert(mSingleSplitResults.size() < MAX_SPLIT_OPERATIONS);
	if (mSingleSplitResults.size() < MAX_SPLIT_OPERATIONS) {
		mSingleSplitResults.emplace_back(res);
		result = true;
	}
	return result;
}

void GeoSphere::ProcessSplitResults()
{
	PROFILE_SCOPED()
	// now handle the single split results that define the base level of the quad tree
	{
		std::deque<SSingleSplitResult *>::iterator iter = mSingleSplitResults.begin();
		while (iter != mSingleSplitResults.end()) {
			// finally pass SplitResults
			SSingleSplitResult *psr = (*iter);
			assert(psr);

			const int32_t faceIdx = psr->face();
			if (m_patches[faceIdx]) {
				m_patches[faceIdx]->ReceiveHeightmap(psr);
			} else {
				psr->OnCancel();
			}

			// tidyup
			delete psr;

			// Next!
			++iter;
		}
		mSingleSplitResults.clear();
	}

	// now handle the quad split results
	{
		std::deque<SQuadSplitResult *>::iterator iter = mQuadSplitResults.begin();
		while (iter != mQuadSplitResults.end()) {
			// finally pass SplitResults
			SQuadSplitResult *psr = (*iter);
			assert(psr);

			const int32_t faceIdx = psr->face();
			if (m_patches[faceIdx]) {
				m_patches[faceIdx]->ReceiveHeightmaps(psr);
			} else {
				psr->OnCancel();
			}

			// tidyup
			delete psr;

			// Next!
			++iter;
		}
		mQuadSplitResults.clear();
	}
}

void GeoSphere::BuildFirstPatches()
{
	PROFILE_SCOPED()
	assert(!m_patches[0]);
	if (m_patches[0])
		return;

	CalculateMaxPatchDepth();

	// generate root face patches of the cube/sphere
	static const vector3d p1 = (vector3d(1, 1, 1)).Normalized();
	static const vector3d p2 = (vector3d(-1, 1, 1)).Normalized();
	static const vector3d p3 = (vector3d(-1, -1, 1)).Normalized();
	static const vector3d p4 = (vector3d(1, -1, 1)).Normalized();
	static const vector3d p5 = (vector3d(1, 1, -1)).Normalized();
	static const vector3d p6 = (vector3d(-1, 1, -1)).Normalized();
	static const vector3d p7 = (vector3d(-1, -1, -1)).Normalized();
	static const vector3d p8 = (vector3d(1, -1, -1)).Normalized();

	const uint64_t maxShiftDepth = GeoPatchID::MAX_SHIFT_DEPTH;

	m_patches[0].reset(new GeoPatch(s_patchContext, this, p1, p2, p3, p4, 0, (0ULL << maxShiftDepth)));
	m_patches[1].reset(new GeoPatch(s_patchContext, this, p4, p3, p7, p8, 0, (1ULL << maxShiftDepth)));
	m_patches[2].reset(new GeoPatch(s_patchContext, this, p1, p4, p8, p5, 0, (2ULL << maxShiftDepth)));
	m_patches[3].reset(new GeoPatch(s_patchContext, this, p2, p1, p5, p6, 0, (3ULL << maxShiftDepth)));
	m_patches[4].reset(new GeoPatch(s_patchContext, this, p3, p2, p6, p7, 0, (4ULL << maxShiftDepth)));
	m_patches[5].reset(new GeoPatch(s_patchContext, this, p8, p7, p6, p5, 0, (5ULL << maxShiftDepth)));

	for (int i = 0; i < NUM_PATCHES; i++) {
		m_patches[i]->RequestSinglePatch();
	}

	m_initStage = eRequestedFirstPatches;
}

void GeoSphere::CalculateMaxPatchDepth()
{
	m_maxDepth = 0;
	const double targetTriLength = detail_targetTriLength[Clamp<int>(Pi::detail.planets, 0, 4)];
	const double circumference = 2.0 * M_PI * m_sbody->GetRadius();
	// calculate length of each edge segment (quad) times 4 due to that being the number around the sphere (1 per side, 4 sides for Root).
	double edgeMetres = circumference / double(s_patchContext->GetEdgeLen() * 8);
	// find out what depth we reach the desired resolution
	while (edgeMetres > targetTriLength && m_maxDepth < GEOPATCH_MAX_DEPTH) {
		edgeMetres *= 0.5;
		++m_maxDepth;
	}
}

void GeoSphere::Update()
{
	switch (m_initStage) {
	case eBuildFirstPatches:
		BuildFirstPatches();
		break;
	case eRequestedFirstPatches: {
		ProcessSplitResults();
		uint8_t numValidPatches = 0;
		for (int i = 0; i < NUM_PATCHES; i++) {
			if (m_patches[i]->HasHeightData()) {
				++numValidPatches;
			}
		}
		m_initStage = (NUM_PATCHES == numValidPatches) ? eReceivedFirstPatches : eRequestedFirstPatches;
	} break;
	case eReceivedFirstPatches: {
		for (int i = 0; i < NUM_PATCHES; i++) {
			m_patches[i]->SetNeedToUpdateVBOs();
		}
		m_initStage = eDefaultUpdateState;
	} break;
	case eDefaultUpdateState:
		UpdatePreloadState();
		if (m_hasTempCampos || m_preloadActive) {
			ProcessSplitResults();
			if (m_hasTempCampos) {
				for (int i = 0; i < NUM_PATCHES; i++) {
					m_patches[i]->LODUpdate(m_tempCampos, m_tempFrustum);
				}
			}
			if (m_preloadActive) {
				int preloadBudget = 8;
				for (int i = 0; i < NUM_PATCHES && preloadBudget > 0; i++) {
					m_patches[i]->PreloadLODUpdate(m_preloadCampos, m_preloadDir, preloadBudget);
				}
			}
			ProcessQuadSplitRequests();
		}
		break;
	}
}

void GeoSphere::UpdatePreloadState()
{
	m_preloadActive = false;

	// Only preload during active 1x real-time flight (never while paused, docked, or time-accelerated)
	if (!Pi::game || Pi::game->IsPaused() || Pi::game->GetTimeAccel() != Game::TIMEACCEL_1X)
		return;
	if (!Pi::player || Pi::player->IsDead() || Pi::player->GetFlightState() != Ship::FLYING)
		return;
	if (!m_sbody || m_sbody->GetRadius() <= 1.0)
		return;

	Body *targetBody = nullptr;
	if (Body *nav = Pi::player->GetNavTarget()) {
		if (nav->GetSystemBody() == m_sbody)
			targetBody = nav;
	}
	if (!targetBody) {
		Frame *pf = Frame::GetFrame(Pi::player->GetFrame());
		if (pf && pf->GetBody() && pf->GetBody()->GetSystemBody() == m_sbody)
			targetBody = pf->GetBody();
	}
	if (!targetBody)
		return;

	const Frame *tf = Frame::GetFrame(targetBody->GetFrame());
	const FrameId rotFrame = tf ? tf->GetRotFrame() : targetBody->GetFrame();
	const double planetRad = m_sbody->GetRadius();

	const vector3d shipPosRot = Pi::player->GetPositionRelTo(rotFrame);
	const vector3d shipVelRot = Pi::player->GetVelocityRelTo(rotFrame);
	const double shipDistM = shipPosRot.Length();
	const double distUnit = shipDistM / planetRad;
	if (distUnit <= 1.001 || distUnit >= 25.0)
		return;

	const vector3d subShipDir = shipPosRot / shipDistM;
	const double radialSpeed = shipVelRot.Dot(subShipDir);
	if (distUnit >= 15.0 && radialSpeed > -50.0)
		return;

	constexpr double kLookaheadSec = 6.0;
	const vector3d lookaheadPosRot = shipPosRot + shipVelRot * kLookaheadSec;
	const double lookaheadDistUnit = lookaheadPosRot.Length() / planetRad;
	const vector3d preloadDir = (lookaheadPosRot.Dot(subShipDir) > 0.0 && lookaheadDistUnit > 0.1)
		? lookaheadPosRot.Normalized()
		: subShipDir;
	const double targetDistUnit = Clamp(std::min(lookaheadDistUnit, distUnit * 0.55), 1.005, distUnit);

	m_preloadCampos = preloadDir * targetDistUnit;
	m_preloadDir = preloadDir;
	m_preloadActive = true;
}

void GeoSphere::AddQuadSplitRequest(double dist, SQuadSplitRequest *pReq, GeoPatch *pPatch)
{
	mQuadSplitRequests.emplace_back(dist, pReq, pPatch);
}

void GeoSphere::ProcessQuadSplitRequests()
{
	std::sort(mQuadSplitRequests.begin(), mQuadSplitRequests.end(), [](TDistanceRequest &a, TDistanceRequest &b) { return a.mDistance < b.mDistance; });

	for (auto iter : mQuadSplitRequests) {
		SQuadSplitRequest *ssrd = iter.mpRequest;
		iter.mpRequester->ReceiveJobHandle(Pi::GetAsyncJobQueue()->Queue(new QuadPatchJob(ssrd)));
	}
	mQuadSplitRequests.clear();
}

void GeoSphere::Render(Graphics::Renderer *renderer, const matrix4x4d &modelView, vector3d campos, const float radius, const std::vector<Camera::Shadow> &shadows)
{
	PROFILE_SCOPED()
	m_deferredCloudState.valid = false;
	// store this for later usage in the update method.
	m_tempCampos = campos;
	m_hasTempCampos = true;

	if (m_initStage < eDefaultUpdateState)
		return;

	matrix4x4d trans = modelView;
	trans.Translate(-campos.x, -campos.y, -campos.z);
	renderer->SetTransform(matrix4x4f(trans)); //need to set this for the following line to work
	matrix4x4d modv = matrix4x4d(renderer->GetTransform());
	matrix4x4d proj = matrix4x4d(renderer->GetProjection());
	Graphics::Frustum frustum(modv, proj);
	m_tempFrustum = frustum;

	// no frustum test of entire geosphere, since Space::Render does this
	// for each body using its GetBoundingRadius() value

	//First draw - create materials (they do not change afterwards)
	if (!m_surfaceMaterial)
		SetUpMaterials();

	const SystemBody *sbody = GetSystemBody();
	const double hydro = sbody ? sbody->GetVolatileLiquid() : 0.0;
	const double atmo = sbody ? std::max(0.0, sbody->GetAtmSurfaceDensity()) : 0.0;
	const bool hasWeatherAtmo = sbody && sbody->HasAtmosphere() &&
		atmo > 0.08 &&
		sbody->GetSuperType() != SystemBody::SUPERTYPE_STAR &&
		sbody->GetType() != SystemBody::TYPE_BROWN_DWARF;
	const double planetRadM = sbody ? std::max(sbody->GetRadius(), 100000.0) : 1000000.0;
	const double atmTopM = sbody ? std::max(sbody->GetAtmRadius(), 15000.0) : 15000.0;
	const double camLenD = campos.Length();
	const vector3d camDir = (camLenD > 1e-9) ? (campos / camLenD) : vector3d(0.0, 1.0, 0.0);
	const double camAltM = (camLenD - 1.0) * planetRadM;
	const double gameTime = ObjectViewerView::HasPreviewTime()
		? ObjectViewerView::GetPreviewTime()
		: (Pi::game ? Pi::game->GetTime() : 0.0);
	WeatherState weather{};
	LightningFlash flash{};
	LightningPalette lightningPalette{};
	vector3d flashStrikeDir = camDir;
	if (hasWeatherAtmo) {
		const double sampleAltM = std::clamp(camAltM, 0.0, std::min(3000.0, std::max(1000.0, atmTopM * 0.25)));
		weather = WeatherSystem::Sample(sbody, camDir, sampleAltM, gameTime);
		if (weather.hasAtmosphere) {
			PrecipitationType flashPrecip = weather.precipType;
			if (camAltM < 130000.0) {
				const auto strikes = WeatherSystem::SampleWorldLightning(sbody, camDir * planetRadM, gameTime);
				float bestScore = 0.0f;
				for (const WorldLightningStrike &s : strikes) {
					const float score = std::max(s.flash.intensity, s.flash.cloudFlashIntensity) * s.distFade;
					if (score > bestScore) {
						bestScore = score;
						flash = s.flash;
						flash.intensity *= s.distFade;
						flash.cloudFlashIntensity *= s.distFade;
						flash.fireballIntensity *= s.distFade;
						flashStrikeDir = s.strikeDir;
						flashPrecip = s.precipType;
					}
				}
			}
			lightningPalette = WeatherSystem::ComputeLightningPalette(
				sbody->GetAtmosOxidizing(), sbody->GetAtmSurfaceDensity(), sbody->GetAtmSurfacePressure(),
				double(sbody->GetAverageTemp()), sbody->GetVolcanicity(), flashPrecip);
		}
	}

	float coverage = 0.0f;
	if (hasWeatherAtmo) {
		if (hydro > 0.01) {
			coverage = float(Clamp(0.36 + 0.34 * std::min(hydro, 1.0) + 0.12 * std::min(atmo, 1.5), 0.32, 0.76));
		} else if (atmo > 0.35) {
			coverage = float(Clamp(0.18 + 0.24 * std::min(atmo, 2.0), 0.18, 0.56));
		}
	}

	const double altFadeT = Clamp((camAltM - 22000.0) / 108000.0, 0.0, 1.0);
	const float nearSurfaceWeight = (hasWeatherAtmo && weather.hasAtmosphere)
		? float(1.0 - altFadeT * altFadeT * (3.0 - 2.0 * altFadeT))
		: 0.0f;

	float localOvercast = 0.0f;
	float stormVal = 0.0f;
	float surfWeight = 0.0f;
	float lightningAmb = 0.0f;
	float cloudFlashLevel = 0.0f;
	vector3f liveFlashCol = lightningPalette.cloudMainRgb;
	if (hasWeatherAtmo && weather.hasAtmosphere && coverage > 0.05f && m_atmos && renderer->IsEnhancedGraphicsEnabled()) {
		const float lowCov = Clamp(float(weather.lowerCloudCover), 0.0f, 1.0f);
		const float highCov = Clamp(float(weather.upperCloudCover), 0.0f, 1.0f);
		const float rawCover = Clamp(lowCov + 0.40f * highCov * (1.0f - lowCov), 0.0f, 1.0f);
		localOvercast = Clamp((rawCover - 0.18f) / 0.72f, 0.0f, 1.0f);
		stormVal = Clamp(float(weather.stormIntensity), 0.0f, 1.0f);
		surfWeight = nearSurfaceWeight;

		const float vt = Clamp(flash.cloudVioletTint, 0.0f, 1.0f);
		liveFlashCol = lightningPalette.cloudMainRgb * (1.0f - vt) + lightningPalette.cloudPreRgb * vt;
		const float fbGlow = Clamp(flash.fireballIntensity * lightningPalette.fireballStrength, 0.0f, 1.0f);
		if (fbGlow > 0.01f) {
			const float fbMix = fbGlow * 0.72f;
			liveFlashCol = liveFlashCol * (1.0f - fbMix) + vector3f(1.0f, 0.54f, 0.16f) * fbMix;
		}
		cloudFlashLevel = Clamp(std::max(flash.cloudFlashIntensity, fbGlow * 0.85f), 0.0f, 1.0f) * nearSurfaceWeight;
		const float basePulse = std::max({ flash.intensity, flash.cloudFlashIntensity * 0.9f, fbGlow * 0.85f });
		lightningAmb = Clamp(basePulse, 0.0f, 1.0f) * nearSurfaceWeight * (0.35f + 0.65f * localOvercast);
	}

	// Couple live WeatherSystem haze & aerosols to atmospheric Rayleigh/Mie UBO
	m_atmosphereParameters.weatherMieMult = 1.0f;
	m_atmosphereParameters.weatherOvercast = 0.0f;
	m_atmosphereParameters.weatherMieTint = vector3f(1.0f, 1.0f, 1.0f);
	if (hasWeatherAtmo && weather.hasAtmosphere && renderer->IsEnhancedGraphicsEnabled()) {
		const float stormW = Clamp(float(weather.stormIntensity), 0.0f, 1.0f) * nearSurfaceWeight;
		const float overcastW = localOvercast * nearSurfaceWeight;
		const float precipW = Clamp(float(weather.precipIntensity), 0.0f, 1.0f) * nearSurfaceWeight;
		float mieMult = 1.0f + 0.45f * overcastW + 0.75f * stormW;
		vector3f mieTint(1.0f, 1.0f, 1.0f);

		if (weather.precipType == PrecipitationType::DUST) {
			mieMult += 0.85f * precipW;
			mieTint = mieTint * (1.0f - precipW) + vector3f(1.28f, 0.96f, 0.62f) * precipW;
		} else if (weather.precipType == PrecipitationType::ASH) {
			mieMult += 0.95f * precipW;
			mieTint = mieTint * (1.0f - precipW) + vector3f(1.10f, 0.86f, 0.68f) * precipW;
		} else if (weather.precipType == PrecipitationType::RAIN || weather.precipType == PrecipitationType::SNOW) {
			mieMult += 0.40f * precipW;
			mieTint = mieTint * (1.0f - 0.5f * precipW) + vector3f(0.94f, 0.98f, 1.05f) * (0.5f * precipW);
		}

		m_atmosphereParameters.weatherMieMult = Clamp(mieMult, 1.0f, 2.8f);
		m_atmosphereParameters.weatherOvercast = overcastW;
		m_atmosphereParameters.weatherMieTint = mieTint;
	}

	//Update material parameters
	SetMaterialParameters(trans, radius, shadows, m_atmosphereParameters);

	if (m_atmosphereMaterial.Valid() && m_atmosphereParameters.atmosDensity > 0.0) {
		// make atmosphere sphere slightly bigger than required so
		// that the edges of the pixel shader atmosphere jizz doesn't
		// show ugly polygonal angles
		DrawAtmosphereSurface(renderer, trans, campos,
			m_atmosphereParameters.atmosRadius * 1.02,
			m_atmosphereMaterial);
	}

	Color ambient;
	Color &emission = m_surfaceMaterial->emissive;

	// save old global ambient
	const Color oldAmbient = renderer->GetAmbientColor();

	if (GetSystemBody()->IsBlackHole()) {
		ambient.r = ambient.g = ambient.b = 0;
		ambient.a = 255;
		emission = Color(0, 0, 0, 255);
	} else if ((GetSystemBody()->GetSuperType() == SystemBody::SUPERTYPE_STAR) || (GetSystemBody()->GetType() == SystemBody::TYPE_BROWN_DWARF)) {
		// stars should emit light and terrain should be visible from distance
		ambient.r = ambient.g = ambient.b = 51;
		ambient.a = 255;
		emission = GetSystemBody()->GetStarColor();
		emission.a = 255;
	} else {
		// give planet some ambient lighting if the viewer is close to it
		double camdist = 0.1 / campos.LengthSqr();
		// why the fuck is this returning 0.1 when we are sat on the planet??
		// JJ: Because campos is relative to a unit-radius planet - 1.0 at the surface
		// XXX oh well, it is the value we want anyway...
		ambient.r = ambient.g = ambient.b = camdist * 255;
		ambient.a = 255;
	}

	renderer->SetAmbientColor(ambient);

	// Physically scaled ocean turbulence from local atmosphere density (wind forcing) & surface gravity (restoring force)
	if (m_surfaceMaterial.Valid()) {
		const double gNorm = Clamp(sbody->CalcSurfaceGravity() / 9.80665, 0.15, 4.0);
		const double atm = atmo;
		const float stormBoost = (hasWeatherAtmo && weather.hasAtmosphere) ? float(weather.stormIntensity) * nearSurfaceWeight : 0.0f;
		const float turbulence = float(Clamp(pow(std::max(atm, 0.08), 0.55) / pow(gNorm, 0.45) + 0.35 * double(stormBoost), 0.25, 2.35));
		const float waveSpeed = float(Clamp(sqrt(gNorm) * (0.75 + 0.35 * std::min(atm, 2.5)) + 0.22 * double(stormBoost), 0.45, 2.35));
		const float whitecapFactor = float(Clamp((atm * 0.90) / pow(gNorm, 0.55) - 0.12 + 0.60 * double(stormBoost), 0.0, 2.10));
		const float waterQuality = float(Clamp(Pi::config->Int("WaterQuality", 2), 0, 3));
		static const size_t s_waterParamsHash = "WaterParams"_hash;
		m_surfaceMaterial->SetPushConstant(s_waterParamsHash, vector3f(turbulence, waveSpeed, whitecapFactor), waterQuality);

		static const size_t s_cloudWeatherHash = "CloudWeather"_hash;
		m_surfaceMaterial->SetPushConstant(s_cloudWeatherHash, vector3f(localOvercast, stormVal, surfWeight), lightningAmb);
		static const size_t s_lightningColorHash = "LightningColor"_hash;
		m_surfaceMaterial->SetPushConstant(s_lightningColorHash, liveFlashCol);

		const double icyness = sbody ? Clamp(sbody->GetVolatileIces(), 0.0, 1.0) : 0.0;
		const double avgTemp = sbody ? double(sbody->GetAverageTemp()) : 288.0;
		const char *colorName = m_terrain ? m_terrain->GetColorFractalName() : "";
		const bool isStarOrBH = !sbody || sbody->IsBlackHole() ||
			sbody->GetSuperType() == SystemBody::SUPERTYPE_STAR ||
			sbody->GetType() == SystemBody::TYPE_BROWN_DWARF;
		const bool isIceFractal = !isStarOrBH && (std::strcmp(colorName, "Ice") == 0);
		const bool isIcyDwarf = !isStarOrBH && (std::strcmp(colorName, "DwarfPlanet") == 0) && (icyness > 0.45);
		const float iceSupport = (isIceFractal || isIcyDwarf)
			? 1.0f
			: (isStarOrBH ? 0.0f : float(Clamp(icyness / 0.03, 0.0, 1.0) * Clamp((350.0 - avgTemp) / 40.0, 0.0, 1.0)));
		const float iceWorldBias = (isIceFractal || isIcyDwarf)
			? float(Clamp(0.65 + 0.35 * icyness, 0.65, 1.0))
			: float(Clamp((icyness - 0.45) / 0.50, 0.0, 1.0) * Clamp((265.0 - avgTemp) / 45.0, 0.0, 1.0));
		const float coldFactor = float(Clamp((273.15 - avgTemp) / 150.0, 0.0, 1.0));
		const float snowBias = Clamp(
			0.26f + 0.24f * coldFactor + 0.12f * float(Clamp(atmo / 0.85, 0.0, 1.0)) + 0.06f * (1.0f - iceWorldBias),
			0.24f, 0.68f);
		const float iceQuality = float(Clamp(Pi::config->Int("IceQuality", 3), 0, 4));
		static const size_t s_iceParamsHash = "IceParams"_hash;
		m_surfaceMaterial->SetPushConstant(s_iceParamsHash, vector3f(iceSupport, iceWorldBias, snowBias), iceQuality);
	}

	renderer->SetTransform(matrix4x4f(modelView));

	if (s_debugFlags & GeoSphere::DebugFlags::DEBUG_WIREFRAME)
		renderer->SetWireFrameMode(true);

	if (s_debugFlags & GeoSphere::DebugFlags::DEBUG_SORTGEOPATCHES) {
		// Gather the patches that could be rendered
		for (int i = 0; i < NUM_PATCHES; i++) {
			m_patches[i]->GatherRenderablePatches(m_visiblePatches, renderer, campos, frustum);
		}

		// distance sort the patches
		std::sort(m_visiblePatches.begin(), m_visiblePatches.end(), [&, campos](const std::pair<double, GeoPatch *> &a, const std::pair<double, GeoPatch *> &b) {
			return (a.first) < (b.first);
		});

		// cull occluded patches somehow?
		// create frustum from corner points, something vertical, and the campos??? Cull anything within that frustum?

		// render the sorted patches
		for (std::pair<double, GeoPatch *> &pPatch : m_visiblePatches) {
			pPatch.second->RenderImmediate(renderer, campos, modelView);
		}

		// must clear this after each render otherwise it just accumulates every patch ever drawn!
		m_visiblePatches.clear();
	} else {
		for (int i = 0; i < NUM_PATCHES; i++) {
			m_patches[i]->Render(renderer, campos, modelView, frustum);
		}
	}

	if (s_debugFlags & GeoSphere::DebugFlags::DEBUG_WIREFRAME)
		renderer->SetWireFrameMode(false);

	// Enhanced Graphics: analytical ray-sphere dual-deck dynamic cloud layers (zero sagitta, visible from ground & orbit)
	const int atmoQuality = Pi::config ? Clamp(Pi::config->Int("AtmosphereQuality", 3), 0, 4) : 3;
	if (renderer->IsEnhancedGraphicsEnabled() && atmoQuality > 0 && m_cloudMaterial.Valid() && m_cloudInsideMaterial.Valid() && m_cloudAboveMaterial.Valid() && m_cloudAboveInsideMaterial.Valid() && hasWeatherAtmo) {
		if (coverage > 0.05f && m_atmos) {
			DeferredCloudState st;
			st.valid = true;
			st.trans = trans;
			st.planetRadM = planetRadM;
			st.atmTopM = atmTopM;
			st.camLenD = camLenD;
			st.camDir = camDir;
			st.camAltM = camAltM;
			st.atmo = atmo;
			st.coverage = coverage;
			st.nearSurfaceWeight = nearSurfaceWeight;
			st.cloudFlashLevel = cloudFlashLevel;
			st.liveFlashCol = liveFlashCol;
			st.weather = weather;
			st.flash = flash;
			st.flashStrikeDir = flashStrikeDir;

			if (m_deferClouds) {
				m_deferredCloudState = st;
			} else {
				RenderClouds(renderer, st);
			}
		}
	}

	renderer->SetAmbientColor(oldAmbient);

	renderer->GetStats().AddToStatCount(Graphics::Stats::STAT_PLANETS, 1);
}

void GeoSphere::RenderDeferredClouds(Graphics::Renderer *renderer)
{
	if (!m_deferredCloudState.valid)
		return;
	RenderClouds(renderer, m_deferredCloudState);
	m_deferredCloudState.valid = false;
}

void GeoSphere::RenderClouds(Graphics::Renderer *renderer, const DeferredCloudState &st)
{
	const SystemBody *sbody = GetSystemBody();
	const int atmoQuality = Pi::config ? Clamp(Pi::config->Int("AtmosphereQuality", 3), 0, 4) : 3;
	if (!renderer->IsEnhancedGraphicsEnabled() || atmoQuality <= 0 || !m_cloudMaterial.Valid() || !m_cloudInsideMaterial.Valid() || !m_cloudAboveMaterial.Valid() || !m_cloudAboveInsideMaterial.Valid() || !m_atmos || st.coverage <= 0.05f)
		return;

	const matrix4x4d &trans = st.trans;
	const double planetRadM = st.planetRadM;
	const double atmTopM = st.atmTopM;
	const double camLenD = st.camLenD;
	const vector3d &camDir = st.camDir;
	const double camAltM = st.camAltM;
	const double atmo = st.atmo;
	const float coverage = st.coverage;
	const float nearSurfaceWeight = st.nearSurfaceWeight;
	const float cloudFlashLevel = st.cloudFlashLevel;
	const vector3f &liveFlashCol = st.liveFlashCol;
	const WeatherState &weather = st.weather;
	const LightningFlash &flash = st.flash;

	const double maxTerrainM = m_terrain ? (m_terrain->GetMaxHeight() * planetRadM) : 0.0;

	const double terrainClearLow = maxTerrainM * 1.10 + 1800.0;
	const double globalLowM = std::max(std::clamp(planetRadM * 0.00052, 2200.0, 5000.0), terrainClearLow);
	const double weatherLowM = (weather.hasAtmosphere && weather.lowerCloudAltM > 100.0)
		? std::max(std::clamp(weather.lowerCloudAltM, 1600.0, std::max(5500.0, atmTopM * 0.50)), terrainClearLow)
		: globalLowM;
	const double lowerAltM = globalLowM * (1.0 - double(nearSurfaceWeight)) + weatherLowM * double(nearSurfaceWeight);

	const double globalHighM = std::max(std::clamp(planetRadM * 0.00142, 7400.0, 12800.0), lowerAltM + 3200.0);
	const double weatherHighM = (weather.hasAtmosphere && weather.upperCloudAltM > 100.0)
		? std::max(std::clamp(weather.upperCloudAltM, lowerAltM + 3200.0, std::max(9500.0, atmTopM * 0.72)), lowerAltM + 3200.0)
		: globalHighM;
	const double upperAltM = globalHighM * (1.0 - double(nearSurfaceWeight)) + weatherHighM * double(nearSurfaceWeight);

	const vector3f strikeDirObj = vector3f(st.flashStrikeDir.NormalizedSafe());

	const float seed = float((sbody ? sbody->GetSeed() : 0u) & 0xFFFFu) * 0.001f;
	const float camAlt = float(camLenD);
	const Color4f aCol = m_atmosphereParameters.atmosCol.ToColor4f();
	const double viewRadD = std::max(vector3d(trans[0], trans[1], trans[2]).Length(), 1.0);
	const vector3f sphereCenter = vector3f((trans * vector3d(0.0)) / viewRadD);
	const matrix4x4f &projMat = renderer->GetProjection();
	const float projC = projMat[10];
	const float projD = projMat[14];

	static const size_t s_cloudParamsName = "cloudParams"_hash;
	static const size_t s_cloudTintName = "cloudTint"_hash;
	static const size_t s_weatherParamsName = "weatherParams"_hash;
	static const size_t s_cloudScaleName = "cloudScale"_hash;
	static const size_t s_cloudGeomName = "cloudGeom"_hash;
	static const size_t s_cloudCenterName = "cloudCenter"_hash;
	static const size_t s_layerParamsName = "layerParams"_hash;
	static const size_t s_flashCellName = "flashCell"_hash;
	static const size_t s_flashColorName = "flashColor"_hash;
	static const size_t s_camDirObjName = "camDirObj"_hash;
	static const size_t s_cloudQualityName = "cloudQuality"_hash;

	const float stormIntensity = (weather.hasAtmosphere ? float(weather.stormIntensity) : 0.0f) * nearSurfaceWeight;
	const double atmoDrive = Clamp(std::pow(std::max(atmo, 0.005), 0.65), 0.04, 1.65);
	const double radiusRatio = Clamp(planetRadM / 6371000.0, 0.25, 10.0);
	const float windDriftScale = float(Clamp(atmoDrive / radiusRatio, 0.015, 2.2));
	const float dustFactor = ((weather.hasAtmosphere && weather.precipType == PrecipitationType::DUST) ? float(weather.precipIntensity) : 0.0f) * nearSurfaceWeight;
	const float planetRadKm = float(planetRadM * 0.001);
	const float camAltKm = float(camAltM * 0.001);
	const float atmoDense = float(Clamp(atmo / 2.5, 0.0, 1.0));
	const float camLocalWeight = weather.hasAtmosphere ? nearSurfaceWeight : 0.0f;
	const float lowerLocalCover = weather.hasAtmosphere ? float(weather.lowerCloudCover) : coverage;
	const float upperLocalCover = weather.hasAtmosphere ? float(weather.upperCloudCover) : (coverage * 0.55f);
	const float upperGlobalCover = Clamp(coverage * 0.58f + 0.14f, 0.18f, 0.68f);
	const vector3f camDirF = vector3f(camDir.NormalizedSafe());
	float znear = 0.0f, zfar = 0.0f;
	renderer->GetNearFarRange(znear, zfar);
	const double safeNearMargin = std::max(0.015, (double(znear) / planetRadM) * 4.0);

	auto drawCloudLayer = [&](double layerAltM, float layerType, float globalCov, float localCov, float windMult, float opacityScale, float seedOff, float flashScale) {
		const double cloudRadD = 1.0 + (layerAltM / planetRadM);
		const double rDiffD = (cloudRadD - camLenD) * (cloudRadD + camLenD);
		const double boundRadD = std::max(double(m_atmosphereParameters.atmosRadius) * 1.02, cloudRadD * 1.025);
		const float cloudRad = float(cloudRadD);
		const float cloudAltKm = float(layerAltM * 0.001);

		const double halfThickBaseM = (layerType < 0.5f)
			? (550.0 + 600.0 * double(stormIntensity))
			: (350.0 + 300.0 * double(stormIntensity));
		const double halfThickM = std::min(halfThickBaseM, layerAltM * 0.45);
		const double layerBotM = layerAltM - halfThickM;
		const bool isInsideBound = (camLenD < boundRadD + safeNearMargin);
		const bool isAboveOrInside = (camAltM >= layerBotM);
		Graphics::Material *cloudMat = isAboveOrInside
			? (isInsideBound ? m_cloudAboveInsideMaterial.Get() : m_cloudAboveMaterial.Get())
			: (isInsideBound ? m_cloudInsideMaterial.Get() : m_cloudMaterial.Get());
		cloudMat->SetPushConstant(s_cloudParamsName, vector3f(globalCov, seed + seedOff, camAlt), cloudRad);
		cloudMat->SetPushConstant(s_cloudTintName, vector3f(
			Clamp(0.78f + 0.22f * aCol.r, 0.0f, 1.0f),
			Clamp(0.82f + 0.18f * aCol.g, 0.0f, 1.0f),
			Clamp(0.88f + 0.12f * aCol.b, 0.0f, 1.0f)), 0.94f);
		cloudMat->SetPushConstant(s_weatherParamsName, vector3f(stormIntensity, windDriftScale * windMult, flash.cloudVioletTint), dustFactor);
		cloudMat->SetPushConstant(s_cloudScaleName, vector3f(planetRadKm, cloudAltKm, camAltKm), atmoDense);
		cloudMat->SetPushConstant(s_cloudGeomName, vector3f(float(rDiffD), float(viewRadD), projC), projD);
		cloudMat->SetPushConstant(s_cloudCenterName, sphereCenter);
		cloudMat->SetPushConstant(s_layerParamsName, vector3f(layerType, localCov, camLocalWeight), opacityScale);
		cloudMat->SetPushConstant(s_flashCellName, strikeDirObj, cloudFlashLevel * flashScale);
		cloudMat->SetPushConstant(s_flashColorName, liveFlashCol);
		cloudMat->SetPushConstant(s_camDirObjName, camDirF);
		cloudMat->SetPushConstant(s_cloudQualityName, float(atmoQuality));

		renderer->SetTransform(matrix4x4f(trans * matrix4x4d::ScaleMatrix(boundRadD)));
		m_atmos->Draw(renderer, cloudMat);
	};

	const float upperFlashScale = (flash.strikeType == LightningStrikeType::HEAVY_UPWARD_SPRITE) ? 0.68f : 0.35f;
	// Render single lower deck on Low/Medium (<= 2) and dual altitude layers on High/Extreme (>= 3)
	if (atmoQuality <= 2) {
		drawCloudLayer(lowerAltM, 0.0f, coverage, lowerLocalCover, 1.0f, 0.98f, 0.0f, 1.0f);
	} else if (camAltM < lowerAltM) {
		drawCloudLayer(upperAltM, 1.0f, upperGlobalCover, upperLocalCover, 1.55f, 0.62f, 13.7f, upperFlashScale);
		drawCloudLayer(lowerAltM, 0.0f, coverage, lowerLocalCover, 1.0f, 0.98f, 0.0f, 1.0f);
	} else {
		drawCloudLayer(lowerAltM, 0.0f, coverage, lowerLocalCover, 1.0f, 0.98f, 0.0f, 1.0f);
		drawCloudLayer(upperAltM, 1.0f, upperGlobalCover, upperLocalCover, 1.55f, 0.62f, 13.7f, upperFlashScale);
	}
}

void GeoSphere::SetUpMaterials()
{
	// XXX: this has to be synced with the vertex format used in GeoPatch
	auto vtxFormat = GeoPatchContext::GetVertexFormatDesc();

	GetSystemBody()->CalcAtmosphereParams(m_atmosphereParameters);
	// normal star has a different setup path than geosphere terrain does
	if (GetSystemBody()->GetSuperType() == SystemBody::SUPERTYPE_STAR) {
		Graphics::MaterialDescriptor surfDesc;
		surfDesc.lighting = false;
		Graphics::RenderStateDesc rsd;
		m_surfaceMaterial.Reset(Pi::renderer->CreateMaterial("geosphere_star", surfDesc, rsd, vtxFormat));
	} else {
		// Request material for this star or planet, with or without
		// atmosphere. Separate material for surface and sky.
		Graphics::MaterialDescriptor surfDesc;
		const Uint32 effect_flags = m_terrain->GetSurfaceEffects();
		if (effect_flags & Terrain::EFFECT_LAVA)
			surfDesc.effect = Graphics::EFFECT_GEOSPHERE_TERRAIN_WITH_LAVA;
		else if (effect_flags & Terrain::EFFECT_WATER)
			surfDesc.effect = Graphics::EFFECT_GEOSPHERE_TERRAIN_WITH_WATER;
		else
			surfDesc.effect = Graphics::EFFECT_GEOSPHERE_TERRAIN;

		if ((GetSystemBody()->GetType() == SystemBody::TYPE_BROWN_DWARF) ||
			(GetSystemBody()->GetType() == SystemBody::TYPE_STAR_M)) {
			//dim star (emits and receives light)
			surfDesc.lighting = true;
			// emits light, so atmosphere should not affect visible light
			surfDesc.quality &= ~Graphics::HAS_ATMOSPHERE;
		} else {
			//planetoid with or without atmosphere
			surfDesc.lighting = true;
			if (m_atmosphereParameters.atmosDensity > 0.0) {
				surfDesc.quality |= Graphics::HAS_ATMOSPHERE;
			}
		}

		//solid blendmode
		Graphics::RenderStateDesc rsd;
		surfDesc.quality |= Graphics::HAS_ECLIPSES;
		const int scattering = Pi::config->Int("RealisticScattering");
		switch (scattering) {
		case 1:
			/* fallthrough */
		case 2:
			m_surfaceMaterial.Reset(Pi::renderer->CreateMaterial("rayleigh_geosphere_terrain", surfDesc, rsd, vtxFormat));
			break;
		default:
			m_surfaceMaterial.Reset(Pi::renderer->CreateMaterial("geosphere_terrain", surfDesc, rsd, vtxFormat));
			break;
		}

		m_texHi.Reset(Graphics::TextureBuilder::Model("textures/high.dds").GetOrCreateTexture(Pi::renderer, "model"));
		m_texLo.Reset(Graphics::TextureBuilder::Model("textures/low.dds").GetOrCreateTexture(Pi::renderer, "model"));
		m_texOceanSwell.Reset(Graphics::TextureBuilder("textures/ocean_waves_swell.png", Graphics::LINEAR_REPEAT, true, false, true, false, true).GetOrCreateTexture(Pi::renderer, "ocean"));
		m_texOceanChop.Reset(Graphics::TextureBuilder("textures/ocean_waves_chop.png", Graphics::LINEAR_REPEAT, true, false, true, false, true).GetOrCreateTexture(Pi::renderer, "ocean"));
		m_texTerrainRegolith.Reset(Graphics::TextureBuilder("textures/terrain_regolith.png", Graphics::LINEAR_REPEAT, true, false, true, false, true).GetOrCreateTexture(Pi::renderer, "terrain"));
		m_texTerrainCliff.Reset(Graphics::TextureBuilder("textures/terrain_cliff.png", Graphics::LINEAR_REPEAT, true, false, true, false, true).GetOrCreateTexture(Pi::renderer, "terrain"));
		m_texTerrainIce.Reset(Graphics::TextureBuilder("textures/terrain_ice.png", Graphics::LINEAR_REPEAT, true, false, true, false, true).GetOrCreateTexture(Pi::renderer, "terrain"));
		m_surfaceMaterial->SetTexture("texture0"_hash, m_texHi.Get());
		m_surfaceMaterial->SetTexture("texture1"_hash, m_texLo.Get());
		m_surfaceMaterial->SetTexture("oceanTexA"_hash, m_texOceanSwell.Get());
		m_surfaceMaterial->SetTexture("oceanTexB"_hash, m_texOceanChop.Get());
		m_surfaceMaterial->SetTexture("terrainRegolithTex"_hash, m_texTerrainRegolith.Get());
		m_surfaceMaterial->SetTexture("terrainCliffTex"_hash, m_texTerrainCliff.Get());
		m_surfaceMaterial->SetTexture("terrainIceTex"_hash, m_texTerrainIce.Get());
	}

	CreateAtmosphereMaterial();
}

void GeoSphere::CreateAtmosphereMaterial()
{
	Graphics::RenderStateDesc rsd;
	// atmosphere is blended over the background
	rsd.blendMode = Graphics::BLEND_ALPHA_ONE;
	rsd.cullMode = Graphics::CULL_FRONT;
	rsd.depthWrite = false;

	Graphics::MaterialDescriptor skyDesc;
	skyDesc.effect = Graphics::EFFECT_GEOSPHERE_SKY;
	skyDesc.lighting = true;
	skyDesc.quality |= Graphics::HAS_ECLIPSES;

	Graphics::VertexFormatDesc atmosVtxFmt = m_atmos->GetVertexFormat();

	const int scattering = Pi::config->Int("RealisticScattering");
	switch (scattering) {
	case 1:
		m_atmosphereMaterial.Reset(Pi::renderer->CreateMaterial("rayleigh_geosphere_sky_fast", skyDesc, rsd, atmosVtxFmt));
		break;
	case 2:
		m_atmosphereMaterial.Reset(Pi::renderer->CreateMaterial("rayleigh_geosphere_sky_full", skyDesc, rsd, atmosVtxFmt));
		break;
	default:
		m_atmosphereMaterial.Reset(Pi::renderer->CreateMaterial("geosphere_sky", skyDesc, rsd, atmosVtxFmt));
		break;
	}

	Graphics::RenderStateDesc cloudRsd;
	cloudRsd.blendMode = Graphics::BLEND_ALPHA;
	cloudRsd.cullMode = Graphics::CULL_BACK;
	cloudRsd.depthTest = true;
	cloudRsd.depthWrite = false;

	Graphics::MaterialDescriptor cloudDesc;
	cloudDesc.lighting = true;
	m_cloudMaterial.Reset(Pi::renderer->CreateMaterial("planet_clouds", cloudDesc, cloudRsd, atmosVtxFmt));

	Graphics::RenderStateDesc cloudInsideRsd = cloudRsd;
	cloudInsideRsd.cullMode = Graphics::CULL_FRONT;
	m_cloudInsideMaterial.Reset(Pi::renderer->CreateMaterial("planet_clouds", cloudDesc, cloudInsideRsd, atmosVtxFmt));

	Graphics::RenderStateDesc cloudAboveRsd = cloudRsd;
	cloudAboveRsd.depthTest = false;
	m_cloudAboveMaterial.Reset(Pi::renderer->CreateMaterial("planet_clouds", cloudDesc, cloudAboveRsd, atmosVtxFmt));

	Graphics::RenderStateDesc cloudAboveInsideRsd = cloudInsideRsd;
	cloudAboveInsideRsd.depthTest = false;
	m_cloudAboveInsideMaterial.Reset(Pi::renderer->CreateMaterial("planet_clouds", cloudDesc, cloudAboveInsideRsd, atmosVtxFmt));
}
