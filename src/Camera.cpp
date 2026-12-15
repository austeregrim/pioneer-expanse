// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "Camera.h"

#include "Body.h"
#include "Frame.h"
#include "Game.h"
#include "Pi.h"
#include "Planet.h"
#include "Player.h"
#include "Sfx.h"
#include "Space.h"
#include "SpaceStation.h"

#include "galaxy/StarSystem.h"
#include "graphics/TextureBuilder.h"
#include "graphics/Types.h"
#include "graphics/RenderState.h"
#include "graphics/VertexBuffer.h"

#include "profiler/Profiler.h"

#include <SDL_timer.h>

using namespace Graphics;

// if a body would render smaller than this many pixels, just ignore it
static const float OBJECT_HIDDEN_PIXEL_THRESHOLD = 2.0f;

// if a terrain object would render smaller than this many pixels, draw a billboard instead
static const float BILLBOARD_PIXEL_THRESHOLD = 8.0f;

CameraContext::CameraContext(float width, float height, float fovAng, float zNear, float zFar) :
	m_width(width),
	m_height(height),
	m_fovAng(fovAng),
	m_zNear(zNear),
	m_zFar(zFar),
	m_frustum(m_width, m_height, DEG2RAD(m_fovAng), m_zNear, m_zFar),
	m_projMatrix(matrix4x4f::InfinitePerspectiveMatrix(DEG2RAD(m_fovAng), m_width / m_height, m_zNear)),
	m_frame(FrameId::Invalid),
	m_pos(0.0),
	m_orient(matrix3x3d::Identity),
	m_camFrame(FrameId::Invalid)
{
}

CameraContext::~CameraContext()
{
	if (m_camFrame)
		EndFrame();
}

void CameraContext::SetFovAng(float newAng)
{
	m_fovAng = newAng;
	const float fovAngRadians = DEG2RAD(m_fovAng);
	m_frustum = Frustum(m_width, m_height, fovAngRadians, m_zNear, m_zFar);
	m_projMatrix = matrix4x4f::InfinitePerspectiveMatrix(fovAngRadians, m_width / m_height, m_zNear);
}

void CameraContext::SetViewportSize(float width, float height)
{
	if (width <= 0.0f || height <= 0.0f)
		return;
	m_width = width;
	m_height = height;
	const float fovAngRadians = DEG2RAD(m_fovAng);
	m_frustum = Frustum(m_width, m_height, fovAngRadians, m_zNear, m_zFar);
	m_projMatrix = matrix4x4f::InfinitePerspectiveMatrix(fovAngRadians, m_width / m_height, m_zNear);
}

void CameraContext::BeginFrame()
{
	assert(m_frame.valid());
	assert(!m_camFrame.valid());

	// make temporary camera frame
	m_camFrame = Frame::CreateCameraFrame(m_frame);

	Frame *camFrame = Frame::GetFrame(m_camFrame);
	// move and orient it to the camera position
	camFrame->SetOrient(m_orient, Pi::game ? Pi::game->GetTime() : 0.0);
	camFrame->SetPosition(m_pos);

	// make sure old orient and interpolated orient (rendering orient) are not rubbish
	camFrame->ClearMovement();
	camFrame->UpdateInterpTransform(1.0); // update root-relative pos/orient
}

void CameraContext::EndFrame()
{
	assert(m_frame.valid());
	assert(m_camFrame.valid());

	Frame::DeleteCameraFrame(m_camFrame);

	m_camFrame = FrameId::Invalid;
}

void CameraContext::ApplyDrawTransforms(Graphics::Renderer *r)
{
	Graphics::SetFov(m_fovAng);
	r->SetProjection(GetProjectionMatrix());
	r->SetTransform(matrix4x4f::Identity);
}

bool Camera::BodyAttrs::sort_BodyAttrs(const BodyAttrs &a, const BodyAttrs &b)
{
	// both drawing last; distance order
	if (a.bodyFlags & Body::FLAG_DRAW_LAST && b.bodyFlags & Body::FLAG_DRAW_LAST)
		return a.camDist > b.camDist;

	// a drawing last; draw b first
	if (a.bodyFlags & Body::FLAG_DRAW_LAST)
		return false;

	// b drawing last; draw a first
	if (b.bodyFlags & Body::FLAG_DRAW_LAST)
		return true;

	// both in normal draw; distance order
	return a.camDist > b.camDist;
}

Camera::Camera(RefCountedPtr<CameraContext> context, Graphics::Renderer *renderer) :
	m_context(context),
	m_renderer(renderer)
{
	Graphics::MaterialDescriptor desc;
	desc.textures = 1;

	Graphics::RenderStateDesc rsd;
	rsd.blendMode = Graphics::BLEND_ALPHA_ONE;
	rsd.depthWrite = false;
	rsd.primitiveType = Graphics::POINTS;

	Graphics::VertexFormatDesc vfmt = Graphics::VertexFormatDesc::FromAttribSet(Graphics::ATTRIB_POSITION | Graphics::ATTRIB_NORMAL);

	m_billboardMaterial.reset(m_renderer->CreateMaterial("billboards", desc, rsd, vfmt));
	m_billboardMaterial->SetTexture("texture0"_hash,
		Graphics::TextureBuilder::Billboard("textures/planet_billboard.dds").GetOrCreateTexture(m_renderer, "billboard"));
}

static void position_system_lights(Frame *camFrame, Frame *frame, std::vector<Camera::LightSource> &lights)
{
	PROFILE_SCOPED()
	if (lights.size() > 3) return;

	SystemBody *body = frame->GetSystemBody();
	// IsRotFrame check prevents double counting
	if (body && !frame->IsRotFrame() && (body->GetSuperType() == SystemBody::SUPERTYPE_STAR)) {
		vector3d lpos = frame->GetPositionRelTo(camFrame->GetId());

		const Color &col = body->GetStarColor();

		const Color lightCol(col[0], col[1], col[2], 0);
		vector3f lightpos(lpos.x, lpos.y, lpos.z);
		Graphics::Light light(Graphics::Light::LIGHT_DIRECTIONAL, lightpos, lightCol, lightCol);
		lights.push_back(Camera::LightSource(frame->GetBody(), light));
	}

	for (FrameId kid : frame->GetChildren()) {
		Frame *kid_f = Frame::GetFrame(kid);
		position_system_lights(camFrame, kid_f, lights);
	}
}

void Camera::Update()
{
	FrameId camFrame = m_context->GetTempFrame();

	// evaluate each body and determine if/where/how to draw it
	m_sortedBodies.clear();
	m_spaceStations.clear();
	for (Body *b : Pi::game->GetSpace()->GetBodies()) {
		BodyAttrs attrs;
		attrs.body = b;
		attrs.billboard = false; // false by default
		attrs.calcAtmosphereLighting = false; // false by default
		attrs.calcInteriorLighting = false;

		// If the body wishes to be excluded from the draw, skip it.
		if (b->GetFlags() & Body::FLAG_DRAW_EXCLUDE)
			continue;

		// In Scenic/Inspector mode, render only celestial bodies (stars, planets, moons, gas giants)
		if (m_scenicMode && !b->IsType(ObjectType::TERRAINBODY) && !b->IsType(ObjectType::STAR))
			continue;

		// Non-player ships in Supercruise (and all sublight ships while the player is in Supercruise) do not render 3D meshes
		const bool playerInSC = Pi::player && (Pi::player->GetFlightState() == Ship::SUPERCRUISE);
		if (b != Pi::player && b->IsType(ObjectType::SHIP) &&
			(playerInSC || static_cast<const Ship *>(b)->GetFlightState() == Ship::SUPERCRUISE))
			continue;

		// determine position and transform for draw
		//		Frame::GetFrameTransform(b->GetFrame(), camFrame, attrs.viewTransform);		// doesn't use interp coords, so breaks in some cases
		Frame *f = Frame::GetFrame(b->GetFrame());
		attrs.viewTransform = f->GetInterpOrientRelTo(camFrame);
		attrs.viewTransform.SetTranslate(f->GetInterpPositionRelTo(camFrame));
		attrs.viewCoords = attrs.viewTransform * b->GetInterpPosition();

		// cull off-screen objects (never frustum-cull stars against side planes —
		// their corona billboard spans 2.6x clip radius and stars are drawn on the
		// backdrop pass, so only skip if strictly behind the camera).
		double rad = b->GetClipRadius();
		if (b->IsType(ObjectType::STAR)) {
			if (attrs.viewCoords.z > rad)
				continue;
		} else if (!m_context->GetFrustum().TestSphereInfinite(attrs.viewCoords, rad))
			continue;

		attrs.camDist = attrs.viewCoords.Length();
		attrs.bodyFlags = b->GetFlags();

		// approximate pixel width (disc diameter) of body on screen
		// FIXME: this should reference a property set on the camera instead of querying the window size
		const float pixSize = m_context->GetHeight() * 2.0 * rad / (attrs.camDist * Graphics::GetFovFactor());

		// terrain objects are visible from distance but might not have any discernable features
		if (b->IsType(ObjectType::TERRAINBODY)) {
			if (pixSize < BILLBOARD_PIXEL_THRESHOLD) {
				attrs.billboard = true;

				// scale the position of the terrain body until it fits within the far plane for its billboard to be rendered
				// Note that with an infinite projection matrix there is no far plane and this is somewhat unnecessary
				double zFar = m_context->GetZFar();
				double scaleFactor = zFar / attrs.viewCoords.Length() - 0.000001; // tiny nudge closer from the far plane

				attrs.billboardPos = vector3f(attrs.viewCoords * std::min(scaleFactor, 1.0));

				// limit the minimum billboard size for planets so they're always a little visible
				attrs.billboardSize = std::max(1.0f, pixSize);
				if (b->IsType(ObjectType::STAR)) {
					attrs.billboardColor = b->GetSystemBody()->GetStarColor();
				} else if (b->IsType(ObjectType::PLANET)) {
					// XXX this should incorporate some lighting effect
					// (ie, colour of the illuminating star(s))
					attrs.billboardColor = b->GetSystemBody()->GetAlbedo();
				} else {
					attrs.billboardColor = Color::WHITE;
				}

				// this should always be the main star in the system - except for the star itself!
				if (!m_lightSources.empty() && !b->IsType(ObjectType::STAR)) {
					const Graphics::Light &light = m_lightSources[0].GetLight();
					attrs.billboardColor *= light.GetDiffuse(); // colour the billboard a little with the Starlight
				}

				attrs.billboardColor.a = 255; // no alpha, these things are hard enough to see as it is
			}
		} else if (pixSize < OBJECT_HIDDEN_PIXEL_THRESHOLD) {
			continue;
		}

		Body *parentBody = f->GetBody();
		if (parentBody && parentBody->GetType() == ObjectType::PLANET) {
			auto *planet = static_cast<Planet *>(parentBody);

			double atmo_rad_sqr = planet->GetAtmosphereRadius() * planet->GetAtmosphereRadius();
			if (b->IsType(ObjectType::MODELBODY) && b->GetPosition().LengthSqr() <= atmo_rad_sqr)
				attrs.calcAtmosphereLighting = true;
		}

		if(b->IsType(ObjectType::SHIP)) {
			attrs.calcInteriorLighting = true;
		}

		m_sortedBodies.push_back(attrs);

		if(b->IsType(ObjectType::SPACESTATION)) {
			m_spaceStations.push_back(b);
		}
	}

	// depth sort
	m_sortedBodies.sort();
}

void Camera::Draw(const Body *excludeBody)
{
	PROFILE_SCOPED()

	FrameId camFrameId = m_context->GetTempFrame();
	FrameId rootFrameId = Pi::game->GetSpace()->GetRootFrame();

	Frame *camFrame = Frame::GetFrame(camFrameId);
	Frame *rootFrame = Frame::GetFrame(rootFrameId);

	m_renderer->ClearScreen();

	matrix4x4d trans2bg;
	Frame::GetFrameTransform(rootFrameId, camFrameId, trans2bg);
	trans2bg.ClearToRotOnly();

	// Pick up to four suitable system light sources (stars), or use inspector override light
	m_lightSources.clear();
	m_lightSources.reserve(4);
	if (m_overrideLightEnabled) {
		const vector3f dir = (m_overrideLightDir.LengthSqr() > 1e-6f) ? m_overrideLightDir.Normalized() : vector3f(0.f, 1.f, 0.f);
		Graphics::Light light(Graphics::Light::LIGHT_DIRECTIONAL, dir * 1.49598e11f, m_overrideLightColor, m_overrideLightColor);
		m_lightSources.push_back(LightSource(nullptr, light));
	} else {
		position_system_lights(camFrame, rootFrame, m_lightSources);
	}

	if (m_lightSources.empty()) {
		const bool inInterstellarVoid = Pi::game && Pi::game->IsNormalSpace() &&
			Pi::game->GetSpace() && Pi::game->GetSpace()->GetStarSystem() &&
			Pi::game->GetSpace()->GetStarSystem()->IsInterstellarVoid();
		if (inInterstellarVoid) {
			// Deep interstellar space: very dim galactic starlight fill so ships/plumes stand out
			Graphics::Light light(Graphics::Light::LIGHT_DIRECTIONAL, vector3f(0.35f, 0.70f, 0.62f).Normalized(), Color(42, 48, 64, 255), Color(42, 48, 64, 255));
			m_lightSources.push_back(LightSource(0, light));
		} else {
			// no lights means we're somewhere weird (eg hyperspace). fake one
			Graphics::Light light(Graphics::Light::LIGHT_DIRECTIONAL, vector3f(0.f), Color::WHITE, Color::WHITE);
			m_lightSources.push_back(LightSource(0, light));
		}
	}

	// Fade space background based on planetary atmosphere thickness AND stellar proximity/glare (auto-exposure)
	float bgIntensity = 1.f;
	float skyWashout = 0.f;
	m_inAtmosphere = false;
	const Body *atmoPlanetBody = nullptr;
	vector3f atmoLocalUp(0.f, 1.f, 0.f);
	Frame *camParent = Frame::GetFrame(camFrame->GetParent());
	if (camParent && camParent->IsRotFrame()) {
		//check if camera is near a planet
		Body *camParentBody = camParent->GetBody();
		if (camParentBody && camParentBody->IsType(ObjectType::PLANET)) {
			Planet *planet = static_cast<Planet *>(camParentBody);
			const vector3f relpos(planet->GetInterpPositionRelTo(camFrameId));
			double altitude(relpos.Length());
			double pressure, density;
			planet->GetAtmosphericState(altitude, &pressure, &density);
			if (pressure >= 0.001) {
				m_inAtmosphere = true;
				atmoPlanetBody = camParentBody;
				const vector3f localUp = (-relpos).Normalized();
				atmoLocalUp = localUp;
				skyWashout = 0.f;
				const Body *pBody = m_scenicMode ? nullptr : Pi::game->GetPlayer();
				for (Uint32 i = 0; i < m_lightSources.size(); i++) {
					// Set up data for eclipses. All bodies are assumed to be spheres.
					const LightSource &it = m_lightSources[i];
					const vector3f lightDir(it.GetLight().GetPosition().Normalized());
					const float shadow = pBody ? ShadowedIntensity(i, pBody, camParentBody) : 1.0f;
					const float starLum = Clamp((it.GetLight().GetDiffuse().GetLuminance() / 255.0f) * 1.6f, 0.35f, 1.0f);
					const float sunSinElev = lightDir.Dot(localUp);
					const float twilightDay = ComputeTwilightDayFactor(sunSinElev, pressure);
					skyWashout = Clamp(skyWashout + shadow * starLum * twilightDay, 0.0f, 1.0f);
				}

				bgIntensity = ComputeAtmosphereBgIntensity(pressure, density, skyWashout);
			}
		}
	}

	// Stellar glare & HDR auto-exposure adaptation:
	// Near a star (especially looking toward its photosphere), dim the background stars and skybox
	// down toward near-black; turning away or moving further out restores the full starry sky.
	float maxStarGlare = 0.0f;
	float totalVisibleFlux = 0.0f;
	if (Pi::game->IsNormalSpace()) {
		const Body *pBody = m_scenicMode ? nullptr : Pi::game->GetPlayer();
		for (Uint32 i = 0; i < m_lightSources.size(); ++i) {
			const Body *starBody = m_lightSources[i].GetBody();
			if (!starBody || !starBody->IsType(ObjectType::STAR))
				continue;
			const SystemBody *sb = starBody->GetSystemBody();
			if (!sb)
				continue;

			const vector3d starCamPos = starBody->GetInterpPositionRelTo(camFrameId);
			const double dist = starCamPos.Length();
			if (dist <= 1.0)
				continue;

			const double starR = std::max(1000.0, sb->GetRadius());
			const double lum = (sb->GetType() <= SystemBody::TYPE_STAR_MAX) ? std::max(0.01, StarSystem::starLuminosities[sb->GetType()]) : 1.0;
			const double effDistRadii = dist / (starR * std::max(0.75, std::pow(lum, 0.35)));
			const double sinAng = Clamp(starR / dist, 0.0, 1.0);
			const double angRadius = std::asin(sinAng);

			// Camera looks along -Z in camera frame
			const vector3d starDir = starCamPos / dist;
			const double viewDot = Clamp(-starDir.z, -1.0, 1.0);
			const double angToCenter = std::acos(viewDot);
			const double angToLimb = std::max(0.0, angToCenter - angRadius);

			// Direct photosphere/corona glare when the stellar disc is in or near the viewport
			const float fovWeight = float(std::pow(Clamp(1.0 - angToLimb / 1.05, 0.0, 1.0), 1.1));
			// Proximity falloff scaled by luminosity: completely blacks out skybox near the star
			const float distFade = float(Clamp(1.0 / (1.0 + std::pow(effDistRadii / 55.0, 2.2)), 0.0, 1.0));
			float shadow = 1.0f;
			if (m_inAtmosphere && atmoPlanetBody != nullptr) {
				const float otherShadow = pBody ? float(ShadowedIntensity(i, pBody, atmoPlanetBody)) : 1.0f;
				const float sunSinElev = m_lightSources[i].GetLight().GetPosition().Normalized().Dot(atmoLocalUp);
				const float ht = Clamp((sunSinElev + 0.04f) / 0.08f, 0.0f, 1.0f);
				const float horizonVis = ht * ht * (3.0f - 2.0f * ht);
				shadow = otherShadow * horizonVis;
			} else {
				shadow = pBody ? float(ShadowedIntensity(i, pBody)) : 1.0f;
			}

			const double distAU = dist / 149598000000.0;
			totalVisibleFlux += float(lum / std::max(distAU * distAU, 0.0004)) * shadow;

			const float glare = Clamp(distFade * (0.08f + 0.95f * fovWeight) * shadow, 0.0f, 1.0f);
			maxStarGlare = std::max(maxStarGlare, glare);
		}
		bgIntensity = Clamp(bgIntensity * (1.0f - maxStarGlare), 0.0f, 1.0f);
	}

	if (m_renderer->IsHdrAutoExposureEnabled()) {
		const float fluxExp = Clamp(std::pow(1.0f / std::max(totalVisibleFlux, 0.015f), 0.16f), 0.62f, 1.80f);
		const float glareStop = 1.0f - maxStarGlare * 0.52f;
		const float atmoTarget = (1.25f + (0.90f - 1.25f) * skyWashout) * glareStop;
		const float targetExposure = m_inAtmosphere
			? Clamp(atmoTarget, 0.45f, 1.45f)
			: Clamp(fluxExp * glareStop, 0.42f, 1.85f);

		const Uint32 nowTick = SDL_GetTicks();
		const float dtExp = (m_lastExposureTick > 0 && nowTick >= m_lastExposureTick)
			? Clamp(float(nowTick - m_lastExposureTick) * 0.001f, 0.0f, 0.25f)
			: 0.016f;
		m_lastExposureTick = nowTick;
		m_adaptedExposure += (targetExposure - m_adaptedExposure) * Clamp(dtExp * 2.8f, 0.0f, 1.0f);
		m_renderer->SetSceneExposure(m_adaptedExposure);
		bgIntensity = Clamp(bgIntensity * Clamp(m_adaptedExposure, 0.35f, 1.25f), 0.0f, 1.0f);
	} else {
		m_adaptedExposure = 1.0f;
		m_renderer->SetSceneExposure(1.0f);
	}

	if (Pi::player && Pi::player->IsHyperspaceJumpSurging()) {
		const float p = Pi::player->GetHyperspaceJumpSurgeProgress();
		bgIntensity = bgIntensity + (1.0f - bgIntensity) * Clamp(p * 1.5f, 0.0f, 1.0f);
	} else if (Pi::game && Pi::game->GetHyperspaceEntryFovFactor() > 0.0f) {
		const float f = Pi::game->GetHyperspaceEntryFovFactor();
		bgIntensity = bgIntensity + (1.0f - bgIntensity) * Clamp(f * 1.5f, 0.0f, 1.0f);
	}

	m_bgIntensity = bgIntensity;
	Pi::game->GetSpace()->GetBackground()->SetIntensity(bgIntensity);
	{
		Graphics::ScopedPerfPass pass(m_renderer, Graphics::PerfPass::SKYBOX_BG);
		Pi::game->GetSpace()->GetBackground()->Draw(trans2bg);
	}

	{
		std::vector<Graphics::Light> rendererLights;
		rendererLights.reserve(m_lightSources.size());
		for (size_t i = 0; i < m_lightSources.size(); i++)
			rendererLights.push_back(m_lightSources[i].GetLight());
		m_renderer->SetLights(rendererLights.size(), &rendererLights[0]);
	}

	if (!m_scenicMode) {
		std::vector<Graphics::SpotLight> spotLights;
		spotLights.reserve(Graphics::MAX_SPOT_LIGHTS);
		auto collectShipSpots = [&](const Ship *s) {
			if (!s || s->IsDead() || s->GetFlightState() == Ship::HYPERSPACE)
				return;
			if (s->IsDocked() && (!s->GetDockedWith() || !s->GetDockedWith()->IsGroundStation()))
				return;
			if (!s->GetForwardLightsEnabled() && !s->GetLandingLightsEnabled())
				return;
			Frame *f = Frame::GetFrame(s->GetFrame());
			if (!f)
				return;
			matrix4x4d viewT = f->GetInterpOrientRelTo(camFrameId);
			viewT.SetTranslate(f->GetInterpPositionRelTo(camFrameId));
			s->CollectSpotLights(viewT * s->GetInterpMatrix(), spotLights);
		};
		if (Pi::player) {
			collectShipSpots(Pi::player);
		}
		for (const BodyAttrs &attrs : m_sortedBodies) {
			if (spotLights.size() >= Graphics::MAX_SPOT_LIGHTS)
				break;
			if (!attrs.body || attrs.body == Pi::player || !attrs.body->IsType(ObjectType::SHIP))
				continue;
			if (attrs.camDist > 1600.0)
				continue;
			collectShipSpots(static_cast<const Ship *>(attrs.body));
		}
		m_renderer->SetSpotLights(uint32_t(spotLights.size()), spotLights.empty() ? nullptr : spotLights.data());
	} else {
		m_renderer->SetSpotLights(0, nullptr);
	}

	// Save lights for later restoring
	oldLightIntensities.clear();
	std::vector<float> lightIntensities;
	for (size_t i = 0; i < m_lightSources.size(); i++) {
		oldLightIntensities.push_back(m_renderer->GetLight(i).GetIntensity());
		lightIntensities.push_back(1.0f);
	}

	Graphics::VertexArray billboards(Graphics::ATTRIB_POSITION | Graphics::ATTRIB_NORMAL);

	for (const BodyAttrs &attrs : m_sortedBodies) {
		if (attrs.body == excludeBody)
			continue;
		if (attrs.billboard) {
			billboards.Add(attrs.billboardPos, vector3f(0.f, 0.f, attrs.billboardSize));
		}
	}

	if (!billboards.IsEmpty()) {
		const float billAtten = m_inAtmosphere ? Clamp(0.15f + 0.85f * bgIntensity, 0.15f, 1.0f) : 1.0f;
		const uint8_t bc = uint8_t(Clamp(billAtten * 255.0f, 0.0f, 255.0f));
		m_billboardMaterial->diffuse = Color(bc, bc, bc, 255);
		Graphics::Renderer::MatrixTicket mt(m_renderer, matrix4x4f::Identity);
		m_renderer->DrawBuffer(&billboards, m_billboardMaterial.get());
	}

	for (std::list<BodyAttrs>::iterator i = m_sortedBodies.begin(); i != m_sortedBodies.end(); ++i) {
		BodyAttrs *attrs = &(*i);

		// explicitly exclude a single body if specified (eg player), billboards, and draw-last bodies
		if (attrs->body == excludeBody || attrs->billboard || (attrs->bodyFlags & Body::FLAG_DRAW_LAST))
			continue;

		PrepareLighting(attrs->body, attrs->calcAtmosphereLighting, attrs->calcInteriorLighting);
		if (!attrs->body->IsType(ObjectType::TERRAINBODY)) {
			Graphics::ScopedPerfPass pass(m_renderer, Graphics::PerfPass::MODELS_SHIPS);
			attrs->body->Render(m_renderer, this, attrs->viewCoords, attrs->viewTransform);
		} else {
			attrs->body->Render(m_renderer, this, attrs->viewCoords, attrs->viewTransform);
		}
	}

	RestoreLighting();

	if (Pi::game && Pi::game->IsNormalSpace() && Pi::game->GetSpace()) {
		Graphics::ScopedPerfPass pass(m_renderer, Graphics::PerfPass::RINGS_BELTS);
		Pi::game->GetSpace()->RenderAsteroidBelts(m_renderer, this, camFrameId);
	}

	// Render FLAG_DRAW_LAST bodies (e.g. Beams, Projectiles) after opaque asteroid belt meshes
	// so depth-tested additive weapon fire is visible in front of asteroids and occluded behind them.
	for (std::list<BodyAttrs>::iterator i = m_sortedBodies.begin(); i != m_sortedBodies.end(); ++i) {
		BodyAttrs *attrs = &(*i);

		if (attrs->body == excludeBody || attrs->billboard || !(attrs->bodyFlags & Body::FLAG_DRAW_LAST))
			continue;

		PrepareLighting(attrs->body, attrs->calcAtmosphereLighting, attrs->calcInteriorLighting);
		if (!attrs->body->IsType(ObjectType::TERRAINBODY)) {
			Graphics::ScopedPerfPass pass(m_renderer, Graphics::PerfPass::MODELS_SHIPS);
			attrs->body->Render(m_renderer, this, attrs->viewCoords, attrs->viewTransform);
		} else {
			attrs->body->Render(m_renderer, this, attrs->viewCoords, attrs->viewTransform);
		}
	}

	RestoreLighting();

	if (!m_scenicMode) {
		float illuminationFactor = 1.f;
		if (Pi::game && Pi::player && !Pi::player->IsDead()) {
			double amb = 0.0, direct = 1.0;
			CalcLighting(Pi::player, amb, direct);
			illuminationFactor = Clamp(float(amb + direct), 0.08f, 1.0f);
			illuminationFactor = std::pow(illuminationFactor, 1.5);
		}
		Graphics::ScopedPerfPass pass(m_renderer, Graphics::PerfPass::MODELS_SHIPS);
		SfxManager::RenderAll(m_renderer, rootFrameId, camFrameId, illuminationFactor);
	}
}

// Calculates the ambiently and directly lit portions of the lighting model taking into account the atmosphere and sun positions at a given location
// 1. Calculates the amount of direct illumination available taking into account
//    * multiple suns
//    * sun positions relative to up direction i.e. light is dimmed as suns set
//    * Thickness of the atmosphere overhead i.e. as atmospheres get thicker light starts dimming earlier as sun sets, without atmosphere the light switches off at point of sunset
// 2. Calculates the split between ambient and directly lit portions taking into account
//    * Atmosphere density (optical thickness) of the sky dome overhead
//        as optical thickness increases the fraction of ambient light increases
//        this takes altitude into account automatically
//    * As suns set the split is biased towards ambient
void Camera::CalcLighting(const Body *b, double &ambient, double &direct) const
{
	const double minAmbient = 0.05;
	ambient = minAmbient;
	direct = 1.0;

	Frame *bFrame = Frame::GetFrame(b->GetFrame());
	if (!bFrame) return;
	Body *astro = bFrame->GetBody();
	if (!astro || !astro->IsType(ObjectType::PLANET))
		return;

	Planet *planet = static_cast<Planet *>(astro);
	FrameId rotFrame = planet->GetFrame();

	// position relative to the rotating frame of the planet
	vector3d upDir = b->GetInterpPositionRelTo(rotFrame);
	const double planetRadius = planet->GetSystemBody()->GetRadius();
	const double dist = std::max(planetRadius, upDir.Length());
	upDir.Normalize();

	double pressure, density;
	planet->GetAtmosphericState(dist, &pressure, &density);
	double surfaceDensity;
	Color cl;
	planet->GetSystemBody()->GetAtmosphereFlavor(&cl, &surfaceDensity);

	// approximate optical thickness fraction as fraction of density remaining relative to earths
	double opticalThicknessFraction = density / EARTH_ATMOSPHERE_SURFACE_DENSITY;

	// tweak optical thickness curve - lower exponent ==> higher altitude before ambient level drops
	// Commenting this out, since it leads to a sharp transition at
	// atmosphereRadius, where density is suddenly 0
	//opticalThicknessFraction = pow(std::max(0.00001,opticalThicknessFraction),0.15); //max needed to avoid 0^power

	if (opticalThicknessFraction < 0.0001)
		return;

	//step through all the lights and calculate contributions taking into account sun position
	double light = 0.0;
	double light_clamped = 0.0;

	const std::vector<Camera::LightSource> &lightSources = m_lightSources;
	for (const LightSource &source : m_lightSources) {
		double sunAngle;
		// calculate the extent the sun is towards zenith
		const Body *lightBody = source.GetBody();
		if (lightBody) {
			// relative to the rotating frame of the planet
			const vector3d lightDir = (lightBody->GetInterpPositionRelTo(rotFrame).Normalized());
			sunAngle = lightDir.Dot(upDir);
		} else {
			// light is the default light for systems without lights
			sunAngle = 1.0;
		}

		const double critAngle = -sqrt(dist * dist - planetRadius * planetRadius) / dist;

		//0 to 1 as sunangle goes from critAngle to 1.0
		double sunAngle2 = (Clamp(sunAngle, critAngle, 1.0) - critAngle) / (1.0 - critAngle);

		// angle at which light begins to fade on Earth
		const double surfaceStartAngle = 0.3;
		// angle at which sun set completes, which should be after sun has dipped below the horizon on Earth
		const double surfaceEndAngle = -0.18;

		const double start = std::min((surfaceStartAngle * opticalThicknessFraction), 1.0);
		const double end = std::max((surfaceEndAngle * opticalThicknessFraction), -0.2);

		sunAngle = (Clamp(sunAngle - critAngle, end, start) - end) / (start - end);

		light += sunAngle;
		light_clamped += sunAngle2;
	}

	light_clamped /= lightSources.size();
	light /= lightSources.size();

	// brightness depends on optical depth and intensity of light from all the stars
	direct = 1.0 - Clamp((1.0 - light), 0.0, 1.0) * Clamp(opticalThicknessFraction, 0.0, 1.0);

	// ambient light fraction
	// alter ratio between directly and ambiently lit portions towards ambiently lit as sun sets
	const double fraction = (0.2 + 0.8 * (1.0 - light_clamped)) * Clamp(opticalThicknessFraction, 0.0, 1.0);

	// fraction of light left over to be lit directly
	direct = (1.0 - fraction) * direct;

	// scale ambient by amount of light
	ambient = fraction * (Clamp((light), 0.0, 1.0)) * 0.25;

	ambient = std::max(minAmbient, ambient);
}

float Camera::ComputeTwilightDayFactor(float sunSinElev, double pressure)
{
	const float pScale = Clamp((float(pressure) - 0.001f) / 0.5f, 0.0f, 1.0f);
	const float minElev = -0.14f - 0.12f * pScale; // -8 deg (thin) to -15 deg (thick)
	const float maxElev = 0.01f + 0.02f * pScale;  // +0.6 deg (thin) to +1.7 deg (thick)
	const float t = Clamp((sunSinElev - minElev) / (maxElev - minElev), 0.0f, 1.0f);
	return t * t * (3.0f - 2.0f * t);
}

float Camera::ComputeAtmosphereBgIntensity(double pressure, double density, float skyWashout)
{
	const float pT = Clamp((float(pressure) - 0.001f) / (0.05f - 0.001f), 0.0f, 1.0f);
	const float atmoOpacity = pT * pT * (3.0f - 2.0f * pT);
	const float daylightSuppression = Clamp(atmoOpacity * skyWashout * 1.15f, 0.0f, 1.0f);
	const float nightExtinction = Clamp(float(density) * 0.08f, 0.0f, 0.18f);
	return Clamp((1.0f - nightExtinction) * (1.0f - daylightSuppression), 0.0f, 1.0f);
}

void Camera::CalcShadows(const int lightNum, const Body *b, std::vector<Shadow> &shadowsOut, const Body *ignoreBody) const
{
	// Set up data for eclipses. All bodies are assumed to be spheres.
	const Body *lightBody = m_lightSources[lightNum].GetBody();
	if (!lightBody)
		return;

	const double lightRadius = lightBody->GetPhysRadius();
	const vector3d bLightPos = lightBody->GetPositionRelTo(b);
	const vector3d lightDir = bLightPos.Normalized();

	double bRadius;
	if (b->IsType(ObjectType::TERRAINBODY))
		bRadius = b->GetSystemBody()->GetRadius();
	else
		bRadius = b->GetPhysRadius();

	// Look for eclipsing third bodies:
	for (const Body *b2 : Pi::game->GetSpace()->GetBodies()) {
		if (b2 == b || b2 == lightBody || b2 == ignoreBody || !(b2->IsType(ObjectType::PLANET) || b2->IsType(ObjectType::STAR)))
			continue;

		double b2Radius = b2->GetSystemBody()->GetRadius();
		vector3d b2pos = b2->GetPositionRelTo(b);
		const double perpDist = lightDir.Dot(b2pos);

		if (perpDist <= 0 || perpDist > bLightPos.Length())
			// b2 isn't between b and lightBody; no eclipse
			continue;

		// Project to the plane perpendicular to lightDir, taking the line between the shadowed sphere
		// (b) and the light source as zero. Our calculations assume that the light source is at
		// infinity. All lengths are normalised such that b has radius 1. srad is then the radius of the
		// occulting sphere (b2), and lrad is the apparent radius of the light disc when considered to
		// be at the distance of b2, and projectedCentre is the normalised projected position of the
		// centre of b2 relative to the centre of b. The upshot is that from a point on b, with
		// normalised projected position p, the picture is of a disc of radius lrad being occulted by a
		// disc of radius srad centred at projectedCentre-p. To determine the light intensity at p, we
		// then just need to estimate the proportion of the light disc being occulted.
		const double srad = b2Radius / bRadius;
		const double lrad = (lightRadius / bLightPos.Length()) * perpDist / bRadius;
		if (srad / lrad < 0.01) {
			// any eclipse would have negligible effect - ignore
			continue;
		}
		const vector3d projectedCentre = (b2pos - perpDist * lightDir) / bRadius;
		if (projectedCentre.Length() < 1 + srad + lrad) {
			// some part of b is (partially) eclipsed
			Camera::Shadow shadow = { projectedCentre, srad, lrad };
			shadowsOut.push_back(shadow);
		}
	}
}

float discCovered(const double dist, const double rad)
{
	// proportion of unit disc covered by a second disc of radius rad placed
	// dist from centre of first disc.
	//
	// WLOG, the second disc is displaced horizontally to the right.
	// xl = rightwards distance to intersection of the two circles.
	// xs = normalised leftwards distance from centre of second disc to intersection.
	// d = vertical distance to an intersection point
	// The clampings handle the cases where one disc contains the other.
	const double radsq = rad * rad;
	const double xl = Clamp((dist * dist + 1.0 - radsq) / (2.0 * std::max(0.001, dist)), -1.0, 1.0);
	const double xs = Clamp((dist - xl) / std::max(0.001, rad), -1.0, 1.0);
	const double d = sqrt(std::max(0.0, 1.0 - xl * xl));

	const double th = Clamp(acos(xl), 0.0, M_PI);
	const double th2 = Clamp(acos(xs), 0.0, M_PI);

	assert(!is_nan(d) && !is_nan(th) && !is_nan(th2));

	// covered area can be calculated as the sum of segments from the two
	// discs plus/minus some triangles, and it works out as follows:
	return Clamp((th + radsq * th2 - dist * d) / M_PI, 0.0, 1.0);
}

static std::vector<Camera::Shadow> shadows;

float Camera::ShadowedIntensity(const int lightNum, const Body *b, const Body *ignoreBody) const
{
	shadows.clear();
	shadows.reserve(16);
	CalcShadows(lightNum, b, shadows, ignoreBody);
	double product = 1.0;
	for (std::vector<Camera::Shadow>::const_iterator it = shadows.begin(), itEnd = shadows.end(); it != itEnd; ++it)
		product *= 1.0 - discCovered(it->centre.Length() / it->lrad, it->srad / it->lrad);
	return float(product);
}

// PrincipalShadows(b,n): returns the n biggest shadows on b in order of size
void Camera::PrincipalShadows(const Body *b, const int n, std::vector<Shadow> &shadowsOut) const
{
	shadows.clear();
	shadows.reserve(16);
	for (size_t i = 0; i < 4 && i < m_lightSources.size(); i++) {
		CalcShadows(i, b, shadows);
	}
	shadowsOut.reserve(shadows.size());
	std::sort(shadows.begin(), shadows.end());
	std::vector<Shadow>::reverse_iterator it = shadows.rbegin(), itREnd = shadows.rend();
	for (int i = 0; i < n; i++) {
		if (it == itREnd) break;
		shadowsOut.push_back(*(it++));
	}
}
void Camera::CalcInteriorLighting(const Body* b, Color4ub &sLight, double &sFac) const
{
	for(const auto& ss : m_spaceStations) {
		const SpaceStation* as_ss = static_cast<SpaceStation *>(ss);
		const double distance2 = as_ss->GetPositionRelTo(b).LengthSqr();
		const double maxClip = b->GetClipRadius() + ss->GetClipRadius();

		// This short-circuits for efficient checking. Only one station may actually set
		// lighting values in CalcInteriorLighting, which is why we return as soon as that happens
		if (distance2 < maxClip * maxClip && as_ss->CalcInteriorLighting(b, sLight, sFac))
			return;
	}
}

void Camera::PrepareLighting(const Body *b, bool doAtmosphere, bool doInteriors) const
{
	std::vector<float> lightIntensities;

	double ambient = 0.05, direct = 1.0;
	if (doAtmosphere)
		CalcLighting(b, ambient, direct);

	Color4ub ambientLightColor = Color::WHITE;
	Color4ub stationLightColor = Color::WHITE;
	double stationFactor = 0.0;

	if (doInteriors)
		CalcInteriorLighting(b, stationLightColor, stationFactor);

	direct = direct * (1.0 - stationFactor);
	ambient = ambient * (1.0 - stationFactor) + stationFactor;

	for (size_t i = 0; i < m_lightSources.size(); i++)
		lightIntensities.push_back(direct * ShadowedIntensity(i, b));

	// Setup dynamic lighting parameters
	Color4ub ambientMix = (ambientLightColor.Shade((float)stationFactor)
						   + stationLightColor.Shade(1.0f - stationFactor)).Shade(1.0 - ambient);
	ambientMix.a = 255;

	m_renderer->SetAmbientColor(ambientMix);
	m_renderer->SetLightIntensity(m_lightSources.size(), lightIntensities.data());

}

void Camera::RestoreLighting() const
{
	m_renderer->SetAmbientColor(Color::WHITE);
	m_renderer->SetLightIntensity(m_lightSources.size(), oldLightIntensities.data());
}
