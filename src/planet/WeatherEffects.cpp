// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "WeatherEffects.h"

#include "Frame.h"
#include "Game.h"
#include "GameConfig.h"
#include "MathUtil.h"
#include "Pi.h"
#include "Planet.h"
#include "Ship.h"
#include "SpaceStation.h"
#include "galaxy/SystemBody.h"
#include "graphics/RenderState.h"
#include "graphics/Renderer.h"
#include "graphics/Types.h"
#include "planet/WeatherSystem.h"
#include "profiler/Profiler.h"

#include <algorithm>
#include <cmath>

namespace {

	inline float WrapCoord(float v, float bounds)
	{
		const float span = bounds * 2.0f;
		while (v > bounds)
			v -= span;
		while (v < -bounds)
			v += span;
		return v;
	}

	inline uint32_t NextLcg(uint32_t &state)
	{
		state = state * 1664525u + 1013904223u;
		return state;
	}

	inline float LcgSigned(uint32_t &state)
	{
		return (float(NextLcg(state) >> 8) * (1.0f / 16777216.0f)) * 2.0f - 1.0f;
	}

	inline float LcgUnit(uint32_t &state)
	{
		return float(NextLcg(state) >> 8) * (1.0f / 16777216.0f);
	}

} // namespace

WeatherEffects::WeatherEffects(Ship *ship) :
	m_ship(ship),
	m_precipVerts(Graphics::ATTRIB_POSITION | Graphics::ATTRIB_DIFFUSE, NUM_PARTICLES * 2),
	m_volcanicVerts(Graphics::ATTRIB_POSITION | Graphics::ATTRIB_DIFFUSE, NUM_VOLCANIC_PARTICLES * 2),
	m_lightningVerts(Graphics::ATTRIB_POSITION | Graphics::ATTRIB_DIFFUSE, 12000),
	m_lightningBloomVerts(Graphics::ATTRIB_POSITION | Graphics::ATTRIB_DIFFUSE | Graphics::ATTRIB_UV0, 192),
	m_transform(matrix4x4d::Identity),
	m_precipVisible(false),
	m_volcanicVisible(false),
	m_lightningVisible(false)
{
	PROFILE_SCOPED();

	InitMaterials(Pi::renderer);

	m_particles.reserve(NUM_PARTICLES);
	uint32_t rng = 0x7A4B13F9u;
	for (int i = 0; i < NUM_PARTICLES; ++i) {
		const float bounds = (i < NEAR_PARTICLES) ? NEAR_BOUNDS : BOX_BOUNDS;
		m_particles.emplace_back(
			LcgSigned(rng) * bounds,
			LcgSigned(rng) * bounds,
			LcgSigned(rng) * bounds);
	}

	m_volcanicParticles.reserve(NUM_VOLCANIC_PARTICLES);
	for (int i = 0; i < NUM_VOLCANIC_PARTICLES; ++i) {
		m_volcanicParticles.emplace_back(
			LcgSigned(rng) * VOLCANIC_BOUNDS,
			LcgSigned(rng) * VOLCANIC_BOUNDS,
			LcgSigned(rng) * VOLCANIC_BOUNDS);
	}
}

void WeatherEffects::InitMaterials(Graphics::Renderer *r)
{
	if (!r)
		return;

	Graphics::MaterialDescriptor desc;
	desc.vertexColors = true;

	auto vfmt = Graphics::VertexFormatDesc::FromAttribSet(Graphics::ATTRIB_POSITION | Graphics::ATTRIB_DIFFUSE);

	Graphics::RenderStateDesc precipRsd;
	precipRsd.blendMode = Graphics::BLEND_ALPHA;
	precipRsd.depthWrite = false;
	precipRsd.primitiveType = Graphics::LINE_SINGLE;
	m_precipMaterial.Reset(r->CreateMaterial("unlit", desc, precipRsd, vfmt));

	Graphics::RenderStateDesc lightningRsd;
	lightningRsd.blendMode = Graphics::BLEND_ADDITIVE;
	lightningRsd.depthWrite = false;
	lightningRsd.cullMode = Graphics::CULL_NONE;
	lightningRsd.primitiveType = Graphics::TRIANGLES;
	m_lightningMaterial.Reset(r->CreateMaterial("unlit", desc, lightningRsd, vfmt));

	const auto bloomVfmt = Graphics::VertexFormatDesc::FromAttribSet(
		Graphics::ATTRIB_POSITION | Graphics::ATTRIB_DIFFUSE | Graphics::ATTRIB_UV0);
	Graphics::RenderStateDesc bloomRsd;
	bloomRsd.blendMode = Graphics::BLEND_ADDITIVE;
	bloomRsd.depthWrite = false;
	bloomRsd.cullMode = Graphics::CULL_NONE;
	bloomRsd.primitiveType = Graphics::TRIANGLES;
	m_lightningBloomMaterial.Reset(r->CreateMaterial("ship_light_glare", desc, bloomRsd, bloomVfmt));
}

void WeatherEffects::AppendLightningBolt(
	const Planet *planet, const vector3d &camPosRotFrame, double viewerAltM,
	const WorldLightningStrike &strike, const LightningPalette &palette)
{
	const SystemBody *sbody = planet ? planet->GetSystemBody() : nullptr;
	if (!sbody)
		return;

	const LightningFlash &flash = strike.flash;
	vector3d strikeEast, strikeNorth, strikeUp;
	WeatherSystem::BuildLocalENU(strike.strikeDir, strikeEast, strikeNorth, strikeUp);

	const float azimuthRad = flash.azimuthRad;
	const vector3d horizDir = strikeEast * std::cos(double(azimuthRad)) + strikeNorth * std::sin(double(azimuthRad));
	const vector3d latAxis = strikeUp.Cross(horizDir).NormalizedSafe();

	const double planetRadM = sbody->GetRadius();
	const double strikeSurfR = planet->GetTerrainHeight(strike.strikeDir);
	const double strikeTerrainElevM = std::max(0.0, strikeSurfR - planetRadM);

	const double lowerCloudAltM = (strike.lowerCloudAltM > 100.0)
		? strike.lowerCloudAltM
		: Clamp(planetRadM * 0.0012, 2400.0, 5500.0);
	const double upperCloudAltM = (strike.upperCloudAltM > 100.0)
		? strike.upperCloudAltM
		: Clamp(planetRadM * 0.00142, 7400.0, 12800.0);
	const double actualCloudBaseM = std::max(lowerCloudAltM, strikeTerrainElevM + 1400.0);
	const double actualCloudTopM = actualCloudBaseM + Clamp(lowerCloudAltM * 0.28, 550.0, 1400.0);

	const vector3d groundRelCam = strike.strikeDir * strikeSurfR - camPosRotFrame;
	const vector3d cloudBaseRelCam = strike.strikeDir * (planetRadM + actualCloudBaseM) - camPosRotFrame;
	const vector3d cloudTopRelCam = strike.strikeDir * (planetRadM + actualCloudTopM) - camPosRotFrame;

	const double aboveCloud = Clamp((viewerAltM - (actualCloudBaseM + 400.0)) / 1800.0, 0.0, 1.0);
	const double belowCloud = Clamp((actualCloudBaseM - viewerAltM) / 1400.0, 0.0, 1.0);
	const float cloudCovF = float(Clamp(strike.lowerCloudCover, 0.0, 1.0));
	const float boltVis = ((flash.strikeType == LightningStrikeType::HEAVY_UPWARD_SPRITE)
		? float(1.0 - belowCloud * double(cloudCovF) * 0.55)
		: float(1.0 - aboveCloud * double(cloudCovF) * 0.78)) * strike.distFade;

	const float camDistM = float(std::max(120.0, ((groundRelCam + cloudBaseRelCam) * 0.5).Length()));

	auto scaleAdditiveCol = [](float r, float g, float b, float s) -> Color {
		return Color(
			Uint8(Clamp(r * s, 0.0f, 255.0f)),
			Uint8(Clamp(g * s, 0.0f, 255.0f)),
			Uint8(Clamp(b * s, 0.0f, 255.0f)),
			255);
	};

	const Color edgeZero(0, 0, 0, 0);
	const vector3f upF = vector3f(strikeUp);
	const float peakScale = std::max({ flash.intensity, flash.strokeIntensity, flash.cloudFlashIntensity, 0.15f });
	const float baseWidth = std::clamp(camDistM * 0.0022f, 1.6f, 11.5f) * (0.45f + 0.65f * peakScale);

	auto emitRibbon = [&](const vector3f &p0, const vector3f &p1, float halfWidth, const Color &spineCol) {
		const vector3f seg = p1 - p0;
		const float lenSq = seg.LengthSqr();
		if (lenSq < 1e-4f || halfWidth <= 0.01f)
			return;
		const vector3f dir = seg * (1.0f / std::sqrt(lenSq));
		const vector3f mid = (p0 + p1) * 0.5f;
		vector3f toCam = -mid;
		if (toCam.LengthSqr() > 1e-6f)
			toCam = toCam.Normalized();
		else
			toCam = vector3f(0.0f, 0.0f, 1.0f);

		vector3f side = dir.Cross(toCam);
		if (side.LengthSqr() < 1e-6f)
			side = dir.Cross(vector3f(1.0f, 0.0f, 0.0f));
		side = side.NormalizedSafe() * halfWidth;

		const vector3f cap = dir * (halfWidth * 0.35f);
		const vector3f a0 = p0 - cap;
		const vector3f a1 = p1 + cap;
		const vector3f l0 = a0 - side;
		const vector3f r0 = a0 + side;
		const vector3f l1 = a1 - side;
		const vector3f r1 = a1 + side;

		// Left wing fading smoothly from bright plasma spine to zero at edge
		m_lightningVerts.Add(l0, edgeZero);
		m_lightningVerts.Add(a0, spineCol);
		m_lightningVerts.Add(a1, spineCol);
		m_lightningVerts.Add(l0, edgeZero);
		m_lightningVerts.Add(a1, spineCol);
		m_lightningVerts.Add(l1, edgeZero);

		// Right wing fading smoothly from bright plasma spine to zero at edge
		m_lightningVerts.Add(a0, spineCol);
		m_lightningVerts.Add(r0, edgeZero);
		m_lightningVerts.Add(r1, edgeZero);
		m_lightningVerts.Add(a0, spineCol);
		m_lightningVerts.Add(r1, edgeZero);
		m_lightningVerts.Add(a1, spineCol);
	};

	auto emitPaletteSegment = [&](const vector3f &p0, const vector3f &p1, float widthMul, float gain,
		const vector3f &outerRgb, const vector3f &midRgb, const vector3f &coreRgb) {
		const float w = baseWidth * widthMul;
		emitRibbon(p0, p1, w * 6.8f, scaleAdditiveCol(outerRgb.x, outerRgb.y, outerRgb.z, gain * 0.42f));
		emitRibbon(p0, p1, w * 2.4f, scaleAdditiveCol(midRgb.x, midRgb.y, midRgb.z, gain * 0.68f));
		emitRibbon(p0, p1, w * 0.65f, scaleAdditiveCol(coreRgb.x, coreRgb.y, coreRgb.z, Clamp(gain * 1.15f, 0.0f, 1.0f)));
	};

	auto emitBloomDisc = [&](const vector3f &center, float discRadius, const Color &centerCol) {
		if (discRadius <= 0.1f)
			return;
		vector3f toCam = -center;
		if (toCam.LengthSqr() > 1e-6f)
			toCam = toCam.Normalized();
		else
			toCam = vector3f(0.0f, 0.0f, 1.0f);
		vector3f camRight = upF.Cross(toCam);
		if (camRight.LengthSqr() < 1e-6f)
			camRight = vector3f(1.0f, 0.0f, 0.0f).Cross(toCam);
		camRight = camRight.NormalizedSafe() * discRadius;
		const vector3f camUp = toCam.Cross(camRight).NormalizedSafe() * discRadius;

		const int slices = 12;
		const float stepRad = float(2.0 * M_PI / double(slices));
		for (int s = 0; s < slices; ++s) {
			const float th0 = stepRad * float(s);
			const float th1 = stepRad * float((s + 1) % slices);
			const vector3f rim0 = center + camRight * std::cos(th0) + camUp * std::sin(th0);
			const vector3f rim1 = center + camRight * std::cos(th1) + camUp * std::sin(th1);
			m_lightningVerts.Add(center, centerCol);
			m_lightningVerts.Add(rim0, edgeZero);
			m_lightningVerts.Add(rim1, edgeZero);
		}
	};

	auto emitGlareQuad = [&](const vector3f &center, float halfRadius, const Color &glareCol) {
		if (halfRadius <= 0.5f)
			return;
		vector3f toCam = -center;
		if (toCam.LengthSqr() > 1e-6f)
			toCam = toCam.Normalized();
		else
			toCam = vector3f(0.0f, 0.0f, 1.0f);
		vector3f camRight = upF.Cross(toCam);
		if (camRight.LengthSqr() < 1e-6f)
			camRight = vector3f(1.0f, 0.0f, 0.0f).Cross(toCam);
		camRight = camRight.NormalizedSafe() * halfRadius;
		const vector3f camUp = toCam.Cross(camRight).NormalizedSafe() * halfRadius;

		const vector3f p00 = center - camRight - camUp;
		const vector3f p10 = center + camRight - camUp;
		const vector3f p11 = center + camRight + camUp;
		const vector3f p01 = center - camRight + camUp;

		m_lightningBloomVerts.Add(p00, glareCol, vector2f(-1.0f, -1.0f));
		m_lightningBloomVerts.Add(p10, glareCol, vector2f(1.0f, -1.0f));
		m_lightningBloomVerts.Add(p11, glareCol, vector2f(1.0f, 1.0f));
		m_lightningBloomVerts.Add(p00, glareCol, vector2f(-1.0f, -1.0f));
		m_lightningBloomVerts.Add(p11, glareCol, vector2f(1.0f, 1.0f));
		m_lightningBloomVerts.Add(p01, glareCol, vector2f(-1.0f, 1.0f));
	};

	auto emitFireballExplosion = [&](const vector3f &blastOrigin, float fbInt, float fbProg, bool isHeavyBlast) {
		if (palette.fireballStrength <= 0.05f || fbInt <= 0.01f)
			return;
		if (!isHeavyBlast && palette.fireballStrength <= 0.45f)
			return;

		const float expand = std::pow(Clamp(fbProg, 0.0f, 1.0f), 0.55f);
		const float effInt = fbInt * palette.fireballStrength * boltVis;
		if (effInt <= 0.01f)
			return;

		const float baseRad = isHeavyBlast
			? std::clamp(camDistM * 0.14f, 95.0f, 460.0f) * (0.55f + 0.45f * palette.fireballStrength)
			: std::clamp(camDistM * 0.065f, 42.0f, 185.0f) * palette.fireballStrength;
		const float curRadius = baseRad * (0.25f + 0.95f * expand);
		const vector3f fbCenter = blastOrigin + upF * (curRadius * 0.55f * expand);

		uint32_t fbRng = flash.boltSeed ^ 0xF1EBA11u;
		const vector3f eastF = vector3f(strikeEast);
		const vector3f northF = vector3f(strikeNorth);

		// 1. Outer crimson-ember shock envelope
		emitBloomDisc(fbCenter, curRadius * 1.45f, scaleAdditiveCol(210.0f, 48.0f, 12.0f, effInt * 0.62f));

		// 2. 6 billowing off-center orange fire lobes + incandescent yellow-white inner blast cores
		const float coreFade = effInt * Clamp(1.15f - fbProg * 0.75f, 0.15f, 1.0f);
		for (int l = 0; l < 6; ++l) {
			const vector3f lobeDir = (eastF * LcgSigned(fbRng) + northF * LcgSigned(fbRng) + upF * (0.25f + 0.65f * LcgUnit(fbRng))).NormalizedSafe();
			const float lobeDist = curRadius * (0.18f + 0.34f * LcgUnit(fbRng));
			const float lobeRad = curRadius * (0.55f + 0.23f * LcgUnit(fbRng));
			const vector3f lobePos = fbCenter + lobeDir * lobeDist;
			emitBloomDisc(lobePos, lobeRad, scaleAdditiveCol(255.0f, 132.0f, 28.0f, effInt * 0.56f));
			emitBloomDisc(lobePos, lobeRad * 0.46f, scaleAdditiveCol(255.0f, 232.0f, 165.0f, coreFade * 0.68f));
		}

		// 3. Expanding thin compressed shock ring in first half of fireball
		if (fbProg < 0.50f) {
			const float ringInt = effInt * (1.0f - fbProg / 0.50f);
			const float ringRad = curRadius * (0.75f + 0.90f * (fbProg / 0.50f));
			const float ringHalfW = std::max(2.0f, curRadius * 0.045f);
			constexpr int RING_SEGS = 16;
			const float dAng = float(2.0 * M_PI / double(RING_SEGS));
			const Color ringCol = scaleAdditiveCol(255.0f, 215.0f, 125.0f, ringInt * 0.72f);
			for (int s = 0; s < RING_SEGS; ++s) {
				const float a0 = dAng * float(s);
				const float a1 = dAng * float((s + 1) % RING_SEGS);
				const vector3f r0 = fbCenter + (eastF * std::cos(a0) + northF * std::sin(a0)) * ringRad;
				const vector3f r1 = fbCenter + (eastF * std::cos(a1) + northF * std::sin(a1)) * ringRad;
				emitRibbon(r0, r1, ringHalfW, ringCol);
			}
		}

		// 4. Molten orange-gold ignition glare quad
		if (effInt > 0.18f) {
			Color fbGlare = scaleAdditiveCol(255.0f, 195.0f, 92.0f, Clamp(effInt * 1.05f, 0.0f, 1.0f));
			fbGlare.a = Uint8(Clamp((effInt - 0.15f) * 185.0f, 0.0f, 255.0f));
			emitGlareQuad(fbCenter, curRadius * 0.85f, fbGlare);
		}
	};

	uint32_t rng = flash.boltSeed | 1u;

	if (flash.strikeType == LightningStrikeType::STANDARD_DOWNWARD) {
		// Compact, fast classic atmosphere-tinted cloud-to-ground bolt
		const int mainSegs = 10;
		const vector3f topPt = vector3f(cloudBaseRelCam);
		vector3f prevPt = topPt;
		vector3f endPt = topPt;
		const float strokeInt = flash.strokeIntensity * boltVis;

		if (strokeInt > 0.01f) {
			for (int i = 1; i <= mainSegs; ++i) {
				const double frac = double(i) / double(mainSegs);
				const vector3d basePos = cloudBaseRelCam + (groundRelCam - cloudBaseRelCam) * frac;
				const double jitterAmp = (i == mainSegs) ? 16.0 : (58.0 + 40.0 * (1.0 - frac));
				const vector3d offset = latAxis * (double(LcgSigned(rng)) * jitterAmp) +
					horizDir * (double(LcgSigned(rng)) * jitterAmp * 0.45);
				const vector3f nextPt = vector3f(basePos + offset);

				emitPaletteSegment(prevPt, nextPt, 0.78f, strokeInt,
					palette.boltOuterRgb, palette.boltMidRgb, palette.boltCoreRgb);

				if (i >= 2 && i <= mainSegs - 3 && LcgUnit(rng) < 0.40f) {
					vector3f forkStart = nextPt;
					const vector3d forkSide = (latAxis * double(LcgSigned(rng)) + horizDir * double(LcgSigned(rng))).NormalizedSafe();
					for (int f = 1; f <= 3; ++f) {
						const vector3f forkNext = forkStart + vector3f(
							forkSide * (75.0 + 60.0 * double(LcgUnit(rng))) -
							strikeUp * (120.0 + 95.0 * double(LcgUnit(rng))) +
							latAxis * (38.0 * double(LcgSigned(rng))));
						emitPaletteSegment(forkStart, forkNext, 0.42f, strokeInt * 0.72f,
							palette.boltOuterRgb, palette.boltMidRgb, palette.boltCoreRgb);
						forkStart = forkNext;
					}
				}
				prevPt = nextPt;
				endPt = nextPt;
			}

			const float cloudGlowR = std::clamp(camDistM * 0.22f, 160.0f, 820.0f) * (0.45f + 0.55f * strokeInt);
			const float groundGlowR = std::clamp(camDistM * 0.085f, 50.0f, 290.0f) * (0.45f + 0.55f * strokeInt);
			emitBloomDisc(topPt, cloudGlowR, scaleAdditiveCol(palette.boltMidRgb.x, palette.boltMidRgb.y, palette.boltMidRgb.z, strokeInt * 0.55f));
			emitBloomDisc(endPt, groundGlowR, scaleAdditiveCol(palette.boltCoreRgb.x, palette.boltCoreRgb.y, palette.boltCoreRgb.z, strokeInt * 0.62f));

			const float glareFade = Clamp((strokeInt - 0.14f) / 0.86f, 0.0f, 1.0f);
			if (glareFade > 0.001f) {
				Color endGlareCol = scaleAdditiveCol(palette.boltCoreRgb.x, palette.boltCoreRgb.y, palette.boltCoreRgb.z, Clamp(strokeInt * 1.02f, 0.0f, 1.0f));
				endGlareCol.a = Uint8(Clamp(glareFade * 165.0f, 0.0f, 255.0f));
				emitGlareQuad(endPt, std::clamp(camDistM * 0.07f, 44.0f, 250.0f) * glareFade, endGlareCol);
			}
		}

		emitFireballExplosion(endPt, flash.fireballIntensity, flash.fireballProgress, false);
		return;
	}

	// Heavy multi-stage strikes: HEAVY_UPWARD_SPRITE & HEAVY_DOWNWARD_SUPERBOLT
	const bool isUpward = (flash.strikeType == LightningStrikeType::HEAVY_UPWARD_SPRITE);
	const vector3d startPosRelCam = isUpward ? cloudTopRelCam : cloudBaseRelCam;
	const double spriteClimbM = std::max(2800.0, Clamp(upperCloudAltM * 0.48, 3000.0, 5800.0)) * (0.85 + 0.35 * double(LcgUnit(rng)));
	const vector3d endPosRelCam = isUpward ? (cloudTopRelCam + strikeUp * spriteClimbM) : groundRelCam;

	// 1. Internal storm cloud shock glow (Phases 1-5)
	if (flash.cloudFlashIntensity > 0.015f) {
		const float vt = Clamp(flash.cloudVioletTint, 0.0f, 1.0f);
		const float cf = flash.cloudFlashIntensity * strike.distFade;
		const vector3f cRgb = (palette.cloudMainRgb * (1.0f - vt) + palette.cloudPreRgb * vt) * 255.0f;

		const vector3f cellCorePt = vector3f((cloudBaseRelCam + cloudTopRelCam) * 0.5);
		const vector3f cellBreakPt = vector3f(startPosRelCam);
		const float cellRad = std::clamp(camDistM * 0.34f, 280.0f, 1350.0f) * (0.55f + 0.45f * cf);
		emitBloomDisc(cellCorePt, cellRad, scaleAdditiveCol(cRgb.x, cRgb.y, cRgb.z, cf * 0.54f));
		emitBloomDisc(cellBreakPt, cellRad * 0.65f, scaleAdditiveCol(cRgb.x, cRgb.y, cRgb.z, cf * 0.48f));

		if (cf > 0.25f) {
			Color cloudGlareCol = scaleAdditiveCol(cRgb.x, cRgb.y, cRgb.z, Clamp(cf * 0.90f, 0.0f, 1.0f));
			cloudGlareCol.a = Uint8(Clamp((cf - 0.20f) * 115.0f, 0.0f, 255.0f));
			emitGlareQuad(cellCorePt, std::clamp(camDistM * 0.18f, 150.0f, 640.0f) * cf, cloudGlareCol);
		}
	}

	// 2. Deterministically pre-build complete trunk & branch skeleton from boltSeed
	constexpr int MAIN_SEGS = 16;
	std::vector<vector3f> trunkPts;
	trunkPts.reserve(MAIN_SEGS + 1);
	trunkPts.push_back(vector3f(startPosRelCam));

	struct BranchSeg {
		vector3f p0;
		vector3f p1;
		float spawnFrac;
		float endFrac;
	};
	std::vector<BranchSeg> branches;
	branches.reserve(48);

	const double dirSign = isUpward ? 1.0 : -1.0;
	for (int i = 1; i <= MAIN_SEGS; ++i) {
		const double frac = double(i) / double(MAIN_SEGS);
		const vector3d basePos = startPosRelCam + (endPosRelCam - startPosRelCam) * frac;
		const double jitterAmp = isUpward
			? (48.0 + 95.0 * frac)
			: ((i == MAIN_SEGS) ? 22.0 : (78.0 + 55.0 * (1.0 - frac)));
		const vector3d offset = latAxis * (double(LcgSigned(rng)) * jitterAmp) +
			horizDir * (double(LcgSigned(rng)) * jitterAmp * 0.45);
		const vector3f nextPt = vector3f(basePos + offset);
		trunkPts.push_back(nextPt);

		// Spawn 6-9 primary branches along growth direction (+strikeUp feathery cone for upward sprites)
		const float spawnChance = isUpward ? 0.56f : 0.48f;
		if (i >= 2 && i <= MAIN_SEGS - 2 && LcgUnit(rng) < spawnChance) {
			vector3f bStart = nextPt;
			const vector3d bLat = (latAxis * double(LcgSigned(rng)) + horizDir * double(LcgSigned(rng))).NormalizedSafe();
			const int bSegs = isUpward ? 4 : 3;
			const float baseFrac = float(frac);
			const float bSpan = 0.22f;
			for (int f = 1; f <= bSegs; ++f) {
				const float f0 = baseFrac + bSpan * float(f - 1) / float(bSegs);
				const float f1 = baseFrac + bSpan * float(f) / float(bSegs);
				const double latStep = (isUpward ? 110.0 : 95.0) + 85.0 * double(LcgUnit(rng));
				const double vertStep = (isUpward ? 220.0 : 165.0) + 145.0 * double(LcgUnit(rng));
				const vector3f bNext = bStart + vector3f(
					bLat * latStep +
					strikeUp * (dirSign * vertStep) +
					latAxis * (45.0 * double(LcgSigned(rng))));
				branches.push_back({ bStart, bNext, f0, f1 });

				// Secondary sub-twigs
				if (f == 2 && LcgUnit(rng) < 0.55f) {
					const vector3f twigNext = bNext + vector3f(
						bLat * (65.0 * double(LcgUnit(rng))) +
						strikeUp * (dirSign * (110.0 + 75.0 * double(LcgUnit(rng)))) +
						latAxis * (55.0 * double(LcgSigned(rng))));
					branches.push_back({ bNext, twigNext, f1, std::min(1.0f, f1 + 0.09f) });
				}
				bStart = bNext;
			}
		}
	}

	const float prog = Clamp(flash.leaderProgress, 0.0f, 1.0f);

	// Layer 1: Progressive branching atmosphere-tinted leader / upward sprite growth
	if (flash.leaderIntensity > 0.01f && prog > 0.005f) {
		const float lInt = flash.leaderIntensity * boltVis;

		for (int i = 0; i < MAIN_SEGS; ++i) {
			const float s0 = float(i) / float(MAIN_SEGS);
			const float s1 = float(i + 1) / float(MAIN_SEGS);
			if (prog <= s0)
				break;
			const float segT = Clamp((prog - s0) / (s1 - s0), 0.0f, 1.0f);
			const vector3f endSeg = trunkPts[i] + (trunkPts[i + 1] - trunkPts[i]) * segT;
			emitPaletteSegment(trunkPts[i], endSeg, 0.58f, lInt,
				palette.leaderOuterRgb, palette.leaderMidRgb, palette.leaderCoreRgb);
		}

		for (const BranchSeg &b : branches) {
			if (prog <= b.spawnFrac)
				continue;
			const float bT = Clamp((prog - b.spawnFrac) / std::max(0.01f, b.endFrac - b.spawnFrac), 0.0f, 1.0f);
			const vector3f endB = b.p0 + (b.p1 - b.p0) * bT;
			emitPaletteSegment(b.p0, endB, 0.36f, lInt * 0.86f,
				palette.leaderOuterRgb, palette.leaderMidRgb, palette.leaderCoreRgb);
		}
	}

	// Layer 2: Residual superheated plasma filament (visible between restrikes & during cooling fadeout)
	if (flash.residualIntensity > 0.01f) {
		const float rInt = flash.residualIntensity * boltVis;
		const vector3f rOuter(150.0f, 72.0f, 115.0f);
		const vector3f rMid(235.0f, 130.0f, 98.0f);
		const vector3f rCore(255.0f, 218.0f, 185.0f);
		for (int i = 0; i < MAIN_SEGS; ++i) {
			emitPaletteSegment(trunkPts[i], trunkPts[i + 1], 0.30f, rInt, rOuter, rMid, rCore);
		}
	}

	// Layer 3: Major Return Stroke & Restrikes through the established trunk channel
	if (flash.strokeIntensity > 0.01f) {
		const float sInt = flash.strokeIntensity * boltVis;
		const float trunkWidth = isUpward ? 1.35f : 1.45f;

		for (int i = 0; i < MAIN_SEGS; ++i) {
			emitPaletteSegment(trunkPts[i], trunkPts[i + 1], trunkWidth, sInt,
				palette.boltOuterRgb, palette.boltMidRgb, palette.boltCoreRgb);
			// Ionized upper corona plume on upper 25% of upward sprites
			if (isUpward && i >= (MAIN_SEGS * 3) / 4) {
				emitPaletteSegment(trunkPts[i], trunkPts[i + 1], 2.45f, sInt * 0.55f,
					palette.leaderOuterRgb, palette.leaderMidRgb, palette.leaderCoreRgb);
			}
		}

		const vector3f &startPt = trunkPts.front();
		const vector3f &endPt = trunkPts.back();
		if (isUpward) {
			const float breakGlowR = std::clamp(camDistM * 0.20f, 150.0f, 760.0f) * (0.45f + 0.55f * sInt);
			const float topPlumeR = std::clamp(camDistM * 0.28f, 220.0f, 1050.0f) * (0.45f + 0.55f * sInt);
			emitBloomDisc(startPt, breakGlowR, scaleAdditiveCol(palette.boltMidRgb.x, palette.boltMidRgb.y, palette.boltMidRgb.z, sInt * 0.62f));
			emitBloomDisc(endPt, topPlumeR, scaleAdditiveCol(palette.leaderMidRgb.x, palette.leaderMidRgb.y, palette.leaderMidRgb.z, sInt * 0.52f));

			const float glareFade = Clamp((sInt - 0.12f) / 0.88f, 0.0f, 1.0f);
			if (glareFade > 0.001f) {
				Color breakGlare = scaleAdditiveCol(palette.boltCoreRgb.x, palette.boltCoreRgb.y, palette.boltCoreRgb.z, Clamp(sInt * 1.05f, 0.0f, 1.0f));
				breakGlare.a = Uint8(Clamp(glareFade * 175.0f, 0.0f, 255.0f));
				emitGlareQuad(startPt, std::clamp(camDistM * 0.11f, 80.0f, 380.0f) * glareFade, breakGlare);

				Color topGlare = scaleAdditiveCol(palette.leaderCoreRgb.x, palette.leaderCoreRgb.y, palette.leaderCoreRgb.z, sInt * 0.90f);
				topGlare.a = Uint8(Clamp(glareFade * 125.0f, 0.0f, 255.0f));
				emitGlareQuad(endPt, std::clamp(camDistM * 0.14f, 110.0f, 480.0f) * glareFade, topGlare);
			}
		} else {
			const float cloudGlowR = std::clamp(camDistM * 0.26f, 200.0f, 980.0f) * (0.45f + 0.55f * sInt);
			const float groundGlowR = std::clamp(camDistM * 0.11f, 70.0f, 380.0f) * (0.45f + 0.55f * sInt);
			emitBloomDisc(startPt, cloudGlowR, scaleAdditiveCol(palette.boltMidRgb.x, palette.boltMidRgb.y, palette.boltMidRgb.z, sInt * 0.62f));
			emitBloomDisc(endPt, groundGlowR, scaleAdditiveCol(palette.boltCoreRgb.x, palette.boltCoreRgb.y, palette.boltCoreRgb.z, sInt * 0.72f));

			const float glareFade = Clamp((sInt - 0.12f) / 0.88f, 0.0f, 1.0f);
			if (glareFade > 0.001f) {
				Color topGlareCol = scaleAdditiveCol(palette.boltMidRgb.x, palette.boltMidRgb.y, palette.boltMidRgb.z, sInt * 0.92f);
				topGlareCol.a = Uint8(Clamp(glareFade * 115.0f, 0.0f, 255.0f));
				emitGlareQuad(startPt, std::clamp(camDistM * 0.15f, 120.0f, 540.0f) * glareFade, topGlareCol);

				Color endGlareCol = scaleAdditiveCol(palette.boltCoreRgb.x, palette.boltCoreRgb.y, palette.boltCoreRgb.z, Clamp(sInt * 1.10f, 0.0f, 1.0f));
				endGlareCol.a = Uint8(Clamp(glareFade * 210.0f, 0.0f, 255.0f));
				emitGlareQuad(endPt, std::clamp(camDistM * 0.088f, 58.0f, 320.0f) * glareFade, endGlareCol);
			}
		}
	}

	// Layer 4: Localized hydrocarbon fireball explosion in dense methane atmospheres
	const vector3f blastOrigin = isUpward ? trunkPts.front() : trunkPts.back();
	emitFireballExplosion(blastOrigin, flash.fireballIntensity, flash.fireballProgress, true);
}

void WeatherEffects::Update(float timeStep)
{
	PROFILE_SCOPED();
	const int wxQuality = Pi::config ? Clamp(Pi::config->Int("WeatherEffectsQuality", 3), 0, 4) : 3;
	if (!m_ship || m_ship->IsDead() || wxQuality <= 0) {
		m_precipVisible = false;
		m_volcanicVisible = false;
		m_lightningVisible = false;
		return;
	}

	float densityScale = 1.0f;
	switch (wxQuality) {
	case 1: densityScale = 0.25f; break;
	case 2: densityScale = 0.55f; break;
	case 4: densityScale = 1.40f; break;
	case 3:
	default: densityScale = 1.00f; break;
	}

	const Ship::FlightState fs = m_ship->GetFlightState();
	if (fs == Ship::SUPERCRUISE || fs == Ship::HYPERSPACE) {
		m_precipVisible = false;
		m_volcanicVisible = false;
		m_lightningVisible = false;
		return;
	}

	if (fs == Ship::DOCKED) {
		const SpaceStation *station = m_ship->GetDockedWith();
		if (!station || !station->IsGroundStation()) {
			m_precipVisible = false;
			m_volcanicVisible = false;
			m_lightningVisible = false;
			return;
		}
	}

	const Frame *frame = Frame::GetFrame(m_ship->GetFrame());
	const Body *astro = frame ? frame->GetBody() : nullptr;
	if (!frame || !frame->IsRotFrame() || !astro || !astro->IsType(ObjectType::PLANET)) {
		m_precipVisible = false;
		m_volcanicVisible = false;
		m_lightningVisible = false;
		return;
	}

	const Planet *planet = static_cast<const Planet *>(astro);
	const SystemBody *sbody = planet->GetSystemBody();
	if (!sbody) {
		m_precipVisible = false;
		m_volcanicVisible = false;
		m_lightningVisible = false;
		return;
	}

	const double gameTime = Pi::game ? Pi::game->GetTime() : 0.0;
	const vector3d samplePos = m_hasCameraPos ? m_cameraPos : m_ship->GetPosition();
	const WeatherState weather = planet->GetWeatherState(samplePos, gameTime);
	const double cloudCeiling = (weather.lowerCloudAltM > 100.0)
		? weather.lowerCloudAltM
		: Clamp(sbody->GetRadius() * 0.0012, 2400.0, 5500.0);

	if (!weather.hasAtmosphere) {
		m_precipVisible = false;
		m_volcanicVisible = false;
		m_lightningVisible = false;
		return;
	}

	vector3d east, north, up;
	WeatherSystem::BuildLocalENU(samplePos, east, north, up);

	const bool isPaused = (Pi::game && Pi::game->IsPaused()) || (timeStep <= 0.0f);
	const double agl = m_hasCameraPos
		? std::max(0.0, samplePos.Length() - planet->GetTerrainHeight((samplePos.LengthSqr() > 1e-12) ? samplePos.Normalized() : vector3d(0.0, 1.0, 0.0)))
		: m_ship->GetAltitudeRelTo(planet, AltitudeType::ABOVE_TERRAIN);
	const bool camFarFromShip = m_hasCameraPos && ((samplePos - m_ship->GetPosition()).LengthSqr() > 250.0 * 250.0);
	const vector3d shipVel = (fs == Ship::DOCKED || fs == Ship::LANDED || camFarFromShip) ? vector3d(0.0) : m_ship->GetVelocity();

	// 1. Forked lightning bolts & upward cloud-top sprites in storms (world-anchored)
	m_lightningVisible = false;
	m_lightningVerts.Clear();
	m_lightningBloomVerts.Clear();
	const double upperCloudAlt = (weather.upperCloudAltM > 100.0)
		? weather.upperCloudAltM
		: Clamp(sbody->GetRadius() * 0.00142, 7400.0, 12800.0);
	const double lightningCeiling = std::max(upperCloudAlt * 1.8, cloudCeiling * 4.0);
	if (weather.altitudeM <= lightningCeiling) {
		const auto strikes = WeatherSystem::SampleWorldLightning(sbody, samplePos, gameTime);
		for (const WorldLightningStrike &strike : strikes) {
			if (strike.distFade <= 0.01f)
				continue;
			const LightningPalette palette = WeatherSystem::ComputeLightningPalette(
				sbody->GetAtmosOxidizing(), sbody->GetAtmSurfaceDensity(), sbody->GetAtmSurfacePressure(),
				double(sbody->GetAverageTemp()), sbody->GetVolcanicity(), strike.precipType);
			AppendLightningBolt(planet, samplePos, weather.altitudeM, strike, palette);
		}
		m_lightningVisible = (m_lightningVerts.GetNumVerts() >= 3 || m_lightningBloomVerts.GetNumVerts() >= 3);
	}

	// 2. Precipitation & blowing dust streaks
	m_precipVisible = false;
	if (weather.altitudeM <= cloudCeiling * 1.18 && weather.precipType != PrecipitationType::NONE && weather.precipIntensity > 0.05) {
		vector3d fallVel(0.0);
		vector3d windMult = weather.windVec;
		Color baseCol(198, 222, 245, 232);
		float minStreak = 0.5f;
		float maxStreak = 6.0f;
		float streakTimeScale = 0.052f;
		bool hasValidPrecip = true;

		switch (weather.precipType) {
		case PrecipitationType::RAIN:
			fallVel = -up * (15.5 + 5.5 * weather.stormIntensity);
			baseCol = Color(198, 222, 245, 232);
			minStreak = 0.75f;
			maxStreak = 6.2f;
			streakTimeScale = 0.052f;
			break;
		case PrecipitationType::SNOW:
			fallVel = -up * 2.4;
			baseCol = Color(235, 242, 252, 215);
			minStreak = 0.18f;
			maxStreak = 1.2f;
			streakTimeScale = 0.032f;
			break;
		case PrecipitationType::DUST: {
			fallVel = -up * 1.2;
			windMult = weather.windVec * 1.15;
			const Color dust = sbody->CalcSurfaceDustColor();
			baseCol = Color(dust.r, dust.g, dust.b, 200);
			minStreak = 0.40f;
			maxStreak = 3.8f;
			streakTimeScale = 0.040f;
			break;
		}
		case PrecipitationType::ASH:
			fallVel = -up * 2.0;
			baseCol = Color(95, 88, 84, 195);
			minStreak = 0.22f;
			maxStreak = 1.6f;
			streakTimeScale = 0.035f;
			break;
		default:
			hasValidPrecip = false;
			break;
		}

		if (hasValidPrecip) {
			const vector3d relVelD = fallVel + windMult - shipVel;
			const double relSpeedD = relVelD.Length();
			const vector3f relVel = vector3f(relVelD);
			const vector3f relDir = (relSpeedD > 1e-4) ? vector3f(relVelD / relSpeedD) : vector3f(-up);

			const float altFade = float(1.0 - Clamp((weather.altitudeM - cloudCeiling * 0.85) / std::max(1.0, cloudCeiling * 0.33), 0.0, 1.0));
			const int activeCount = Clamp(int((180.0 + 1620.0 * std::pow(weather.precipIntensity, 0.85)) * double(densityScale)), 0, NUM_PARTICLES);
			const float streakLen = Clamp(float(relSpeedD) * streakTimeScale, minStreak, maxStreak);
			const vector3f streakVec = relDir * streakLen;
			const float intensityAlpha = float(Clamp(0.36 + 0.62 * weather.precipIntensity + 0.12 * weather.stormIntensity, 0.0, 0.98)) * altFade;

			if (activeCount > 0 && intensityAlpha > 0.02f) {
				m_precipVerts.Clear();
				const vector3f step = relVel * timeStep;
				const vector3f swirlAxis = vector3f(east);

				for (int i = 0; i < activeCount; ++i) {
					const float bounds = (i < NEAR_PARTICLES) ? NEAR_BOUNDS : BOX_BOUNDS;
					vector3f &pt = m_particles[i];
					if (!isPaused) {
						vector3f curStep = step;
						if (weather.precipType == PrecipitationType::SNOW || weather.precipType == PrecipitationType::ASH) {
							const float swirl = std::sin(float(gameTime * 2.2) + float(i) * 0.73f) * 1.4f * timeStep;
							curStep += swirlAxis * swirl;
						}
						pt.x = WrapCoord(pt.x + curStep.x, bounds);
						pt.y = WrapCoord(pt.y + curStep.y, bounds);
						pt.z = WrapCoord(pt.z + curStep.z, bounds);
					}

					const float distFade = Clamp(1.0f - pt.Length() / bounds, 0.0f, 1.0f);
					Color cHead = baseCol;
					cHead.a = Uint8(Clamp(float(baseCol.a) * intensityAlpha * distFade, 0.0f, 255.0f));
					if (cHead.a < 4)
						continue;
					Color cTail = cHead;
					cTail.a = Uint8(float(cHead.a) * 0.35f);

					m_precipVerts.Add(pt, cHead);
					m_precipVerts.Add(pt - streakVec, cTail);
				}

				m_precipVisible = (m_precipVerts.GetNumVerts() >= 2);
			}
		}
	}

	// 3. Atmosphere-dependent volcanic steam / smoke / rising embers at low altitude
	m_volcanicVisible = false;
	const double volc = sbody->GetVolcanicity();
	if (volc >= 0.40 && agl < 2000.0) {
		double pressure = 0.0, density = 0.0;
		planet->GetAtmosphericState(samplePos.Length(), &pressure, &density);
		if (pressure >= 0.005) {
			const float volcFactor = Clamp(float((volc - 0.35) / 0.65), 0.15f, 1.0f);
			const float altFade = Clamp(float(1.0 - agl / 2000.0), 0.0f, 1.0f);
			const float atmScale = Clamp(float(pressure / 0.18), 0.20f, 1.0f);
			const bool humidSteam = (sbody->GetVolatileLiquid() > 0.05) ||
				(weather.precipType == PrecipitationType::RAIN) ||
				(weather.climateZone == ClimateZone::TROPICAL) ||
				(weather.climateZone == ClimateZone::TEMPERATE);

			const vector3d plumeVelD = up * (humidSteam ? 3.2 : 2.6) + weather.windVec * 0.85 - shipVel;
			const double relSpeedD = plumeVelD.Length();
			const vector3f plumeVel = vector3f(plumeVelD);
			const vector3f plumeDir = (relSpeedD > 1e-4) ? vector3f(plumeVelD / relSpeedD) : vector3f(up);
			const float streakLen = Clamp(float(relSpeedD) * 0.045f, 0.28f, 2.2f);
			const vector3f streakVec = plumeDir * streakLen;

			const int activeCount = Clamp(int((120.0f + 240.0f * volcFactor) * densityScale), 0, NUM_VOLCANIC_PARTICLES);
			const float alphaScale = volcFactor * altFade * atmScale;
			if (activeCount > 0 && alphaScale > 0.02f) {
				m_volcanicVerts.Clear();
				const vector3f baseStep = plumeVel * timeStep;
				const vector3f swirlEast = vector3f(east);
				const vector3f swirlNorth = vector3f(north);

				for (int i = 0; i < activeCount; ++i) {
					vector3f &pt = m_volcanicParticles[i];
					if (!isPaused) {
						const float swirlA = std::sin(float(gameTime * 1.4) + float(i) * 0.61f) * 0.85f * timeStep;
						const float swirlB = std::cos(float(gameTime * 1.1) + float(i) * 0.43f) * 0.85f * timeStep;
						const vector3f curStep = baseStep + swirlEast * swirlA + swirlNorth * swirlB;
						pt.x = WrapCoord(pt.x + curStep.x, VOLCANIC_BOUNDS);
						pt.y = WrapCoord(pt.y + curStep.y, VOLCANIC_BOUNDS);
						pt.z = WrapCoord(pt.z + curStep.z, VOLCANIC_BOUNDS);
					}

					const float distFade = Clamp(1.0f - pt.Length() / VOLCANIC_BOUNDS, 0.0f, 1.0f);
					Color cHead;
					if (humidSteam) {
						cHead = Color(210, 206, 198, 120);
					} else if ((i & 3) == 0) {
						cHead = Color(255, 135, 38, 210);
					} else {
						cHead = Color(72, 66, 62, 130);
					}
					cHead.a = Uint8(Clamp(float(cHead.a) * alphaScale * distFade, 0.0f, 255.0f));
					if (cHead.a < 4)
						continue;

					Color cTail = cHead;
					cTail.a = Uint8(float(cHead.a) * 0.25f);
					m_volcanicVerts.Add(pt, cHead);
					m_volcanicVerts.Add(pt - streakVec * (((i & 3) == 0 && !humidSteam) ? 0.55f : 1.0f), cTail);
				}

				m_volcanicVisible = (m_volcanicVerts.GetNumVerts() >= 2);
			}
		}
	}
}

void WeatherEffects::Render(Graphics::Renderer *r)
{
	PROFILE_SCOPED();
	if (!r || (!m_precipVisible && !m_lightningVisible && !m_volcanicVisible))
		return;

	r->SetTransform(matrix4x4f(m_transform));

	if (m_precipVisible && m_precipMaterial.Valid() && m_precipVerts.GetNumVerts() >= 2) {
		r->DrawBuffer(&m_precipVerts, m_precipMaterial.Get());
	}

	if (m_volcanicVisible && m_precipMaterial.Valid() && m_volcanicVerts.GetNumVerts() >= 2) {
		r->DrawBuffer(&m_volcanicVerts, m_precipMaterial.Get());
	}

	if (m_lightningVisible) {
		if (m_lightningMaterial.Valid() && m_lightningVerts.GetNumVerts() >= 3) {
			r->DrawBuffer(&m_lightningVerts, m_lightningMaterial.Get());
		}
		if (m_lightningBloomMaterial.Valid() && m_lightningBloomVerts.GetNumVerts() >= 3) {
			r->DrawBuffer(&m_lightningBloomVerts, m_lightningBloomMaterial.Get());
		}
	}
}
