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

	inline float Smoothstep(float edge0, float edge1, float x)
	{
		const float t = Clamp((x - edge0) / std::max(edge1 - edge0, 1e-6f), 0.0f, 1.0f);
		return t * t * (3.0f - 2.0f * t);
	}

	inline float Hash2D01(int ix, int iy, uint32_t seed)
	{
		uint32_t h = uint32_t(ix) * 0x9E3779B1u ^ uint32_t(iy) * 0x85EBCA77u ^ seed;
		h ^= h >> 16;
		h *= 0x7FEB352Du;
		h ^= h >> 15;
		h *= 0x846CA68Bu;
		h ^= h >> 16;
		return float(h >> 8) * (1.0f / 16777216.0f);
	}

	inline float ValueNoise2D(float x, float y, uint32_t seed)
	{
		const int ix = int(std::floor(x));
		const int iy = int(std::floor(y));
		const float fx = x - float(ix);
		const float fy = y - float(iy);
		const float sx = fx * fx * (3.0f - 2.0f * fx);
		const float sy = fy * fy * (3.0f - 2.0f * fy);
		const float n00 = Hash2D01(ix, iy, seed);
		const float n10 = Hash2D01(ix + 1, iy, seed);
		const float n01 = Hash2D01(ix, iy + 1, seed);
		const float n11 = Hash2D01(ix + 1, iy + 1, seed);
		const float nx0 = n00 + (n10 - n00) * sx;
		const float nx1 = n01 + (n11 - n01) * sx;
		return nx0 + (nx1 - nx0) * sy;
	}

	inline void EmitQuadBillboard(
		Graphics::VertexArray &va,
		const vector3f &pt, const vector3f &fallbackUp,
		float halfW, float halfH, float rotRad,
		float u0, float v0, float u1, float v1,
		const Color &col)
	{
		const float dSq = pt.LengthSqr();
		if (dSq < 0.12f)
			return;
		const vector3f toCam = -pt * (1.0f / std::sqrt(dSq));
		vector3f camRight = fallbackUp.Cross(toCam);
		if (camRight.LengthSqr() < 1e-6f)
			camRight = vector3f(1.0f, 0.0f, 0.0f).Cross(toCam);
		camRight = camRight.NormalizedSafe();
		const vector3f camUp = toCam.Cross(camRight).NormalizedSafe();

		const float c = std::cos(rotRad);
		const float s = std::sin(rotRad);
		const vector3f ax = (camRight * c + camUp * s) * halfW;
		const vector3f ay = (camUp * c - camRight * s) * halfH;

		const vector3f p00 = pt - ax - ay;
		const vector3f p10 = pt + ax - ay;
		const vector3f p11 = pt + ax + ay;
		const vector3f p01 = pt - ax + ay;

		va.Add(p00, col, vector2f(u0, v0));
		va.Add(p10, col, vector2f(u1, v0));
		va.Add(p11, col, vector2f(u1, v1));
		va.Add(p00, col, vector2f(u0, v0));
		va.Add(p11, col, vector2f(u1, v1));
		va.Add(p01, col, vector2f(u0, v1));
	}

} // namespace

WeatherEffects::WeatherEffects(Ship *ship) :
	m_ship(ship),
	m_precipVerts(Graphics::ATTRIB_POSITION | Graphics::ATTRIB_DIFFUSE, NUM_PARTICLES * 2),
	m_flakeVerts(Graphics::ATTRIB_POSITION | Graphics::ATTRIB_DIFFUSE | Graphics::ATTRIB_UV0, NUM_PARTICLES * 6),
	m_emberVerts(Graphics::ATTRIB_POSITION | Graphics::ATTRIB_DIFFUSE | Graphics::ATTRIB_UV0, (NUM_PARTICLES / 3 + NUM_VOLCANIC_PARTICLES) * 6),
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

void WeatherEffects::InitSpriteAtlas(Graphics::Renderer *r)
{
	if (m_spriteAtlasTex.Valid() || !r)
		return;

	constexpr int ATLAS_SIZE = 128;
	constexpr int CELL_SIZE = 64;
	std::vector<uint8_t> pixels(size_t(ATLAS_SIZE * ATLAS_SIZE * 4), 0);

	auto setPixel = [&](int gx, int gy, float lum, float alpha) {
		const size_t idx = size_t(gy * ATLAS_SIZE + gx) * 4;
		const uint8_t c = uint8_t(Clamp(lum * 255.0f + 0.5f, 0.0f, 255.0f));
		const uint8_t a = uint8_t(Clamp(alpha * 255.0f + 0.5f, 0.0f, 255.0f));
		pixels[idx + 0] = c;
		pixels[idx + 1] = c;
		pixels[idx + 2] = c;
		pixels[idx + 3] = a;
	};

	for (int py = 0; py < CELL_SIZE; ++py) {
		for (int px = 0; px < CELL_SIZE; ++px) {
			// 2 px transparent margin inside each 64x64 cell to prevent atlas bleeding
			if (px < 2 || px >= CELL_SIZE - 2 || py < 2 || py >= CELL_SIZE - 2)
				continue;

			const float u = (float(px) + 0.5f) / float(CELL_SIZE);
			const float v = (float(py) + 0.5f) / float(CELL_SIZE);
			const float dx = u * 2.0f - 1.0f;
			const float dy = v * 2.0f - 1.0f;
			const float r = std::sqrt(dx * dx + dy * dy);
			const float ang = std::atan2(dy, dx);

			// Cell (0,0): Feathery 6-fold dendritic snowflake with soft cottony halo
			{
				const float arm6 = 0.5f + 0.5f * std::cos(ang * 6.0f);
				const float subBranch = 0.5f + 0.5f * std::cos(r * 16.0f + std::cos(ang * 6.0f) * 1.4f);
				const float floc = ValueNoise2D(u * 10.0f, v * 10.0f, 0x13572468u);
				const float core = std::exp(-r * r * 5.2f);
				const float dendrite = std::exp(-r * 2.7f) * (0.45f + 0.55f * std::pow(arm6, 2.2f)) * (0.72f + 0.28f * subBranch);
				const float edgeFade = 1.0f - Smoothstep(0.62f, 0.96f, r);
				const float alpha = Clamp((core * 0.65f + dendrite * 0.72f) * (0.78f + 0.34f * floc) * edgeFade, 0.0f, 1.0f);
				const float lum = Clamp(0.86f + 0.14f * core, 0.0f, 1.0f);
				setPixel(px, py, lum, alpha);
			}

			// Cell (1,0): Irregular tattered volcanic ash flake
			{
				const float lobe = 0.22f * std::cos(ang * 2.0f + 0.6f) + 0.16f * std::sin(ang * 3.0f - 0.9f) + 0.10f * std::cos(ang * 5.0f);
				const float n = ValueNoise2D(u * 9.0f + 3.1f, v * 9.0f + 1.7f, 0x2468ACE0u);
				const float effR = r / Clamp(0.76f + lobe + (n - 0.5f) * 0.28f, 0.38f, 1.25f);
				const float body = 1.0f - Smoothstep(0.55f, 0.96f, effR);
				const float grain = 0.68f + 0.32f * ValueNoise2D(u * 16.0f, v * 16.0f, 0x99887766u);
				setPixel(CELL_SIZE + px, py, grain, Clamp(body * (0.75f + 0.25f * n), 0.0f, 1.0f));
			}

			// Cell (0,1): Fine thin discrete dust grain (NO trailing streak)
			{
				const float effR = std::sqrt((dx * 1.15f) * (dx * 1.15f) + (dy * 0.88f) * (dy * 0.88f));
				const float n = ValueNoise2D(u * 11.0f, v * 11.0f, 0x55AA33CCu);
				const float edge = 1.0f - Smoothstep(0.32f, 0.86f, effR + (n - 0.5f) * 0.14f);
				setPixel(px, CELL_SIZE + py, 0.82f + 0.18f * n, Clamp(edge * (0.80f + 0.20f * n), 0.0f, 1.0f));
			}

			// Cell (1,1): Landing-dusting soft puff (matches exhaust.frag circular noise puff)
			{
				const float edge = 1.0f - Smoothstep(0.12f, 0.96f, r);
				const float n = ValueNoise2D(u * 3.5f, v * 3.5f, 0xCAFEBABEu);
				const float puff = edge * (0.52f + 0.48f * n);
				setPixel(CELL_SIZE + px, CELL_SIZE + py, 0.88f + 0.12f * n, Clamp(puff, 0.0f, 1.0f));
			}
		}
	}

	const vector3f texSize{ static_cast<float>(ATLAS_SIZE), static_cast<float>(ATLAS_SIZE), 0.0f };
	const Graphics::TextureDescriptor texDesc(
		Graphics::TEXTURE_RGBA_8888, texSize, Graphics::LINEAR_CLAMP,
		true, false, false, 0, Graphics::TEXTURE_2D);
	m_spriteAtlasTex.Reset(r->CreateTexture(texDesc));
	if (m_spriteAtlasTex.Valid()) {
		m_spriteAtlasTex->Update(pixels.data(), texSize, Graphics::TEXTURE_RGBA_8888);
	}
}

void WeatherEffects::InitMaterials(Graphics::Renderer *r)
{
	if (!r)
		return;

	InitSpriteAtlas(r);

	Graphics::MaterialDescriptor desc;
	desc.vertexColors = true;

	auto vfmt = Graphics::VertexFormatDesc::FromAttribSet(Graphics::ATTRIB_POSITION | Graphics::ATTRIB_DIFFUSE);

	Graphics::RenderStateDesc precipRsd;
	precipRsd.blendMode = Graphics::BLEND_ALPHA;
	precipRsd.depthWrite = false;
	precipRsd.primitiveType = Graphics::LINE_SINGLE;
	m_precipMaterial.Reset(r->CreateMaterial("unlit", desc, precipRsd, vfmt));

	Graphics::MaterialDescriptor flakeDesc;
	flakeDesc.vertexColors = true;
	flakeDesc.textures = 1;
	const auto flakeVfmt = Graphics::VertexFormatDesc::FromAttribSet(
		Graphics::ATTRIB_POSITION | Graphics::ATTRIB_DIFFUSE | Graphics::ATTRIB_UV0);
	Graphics::RenderStateDesc flakeRsd;
	flakeRsd.blendMode = Graphics::BLEND_ALPHA;
	flakeRsd.depthWrite = false;
	flakeRsd.cullMode = Graphics::CULL_NONE;
	flakeRsd.primitiveType = Graphics::TRIANGLES;
	m_flakeMaterial.Reset(r->CreateMaterial("unlit", flakeDesc, flakeRsd, flakeVfmt));
	if (m_flakeMaterial.Valid() && m_spriteAtlasTex.Valid()) {
		m_flakeMaterial->SetTexture("texture0"_hash, m_spriteAtlasTex.Get());
	}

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
	uint32_t sizeRng = flash.boltSeed ^ 0x5A17C31Du;
	const float physScale = 2800.0f * (0.85f + 0.35f * LcgUnit(sizeRng));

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
	const float baseWidth = std::clamp(std::max(3.0f, camDistM * 0.0014f), 3.0f, 12.0f) * (0.45f + 0.65f * peakScale);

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
			? std::clamp(physScale * 0.14f, 95.0f, 460.0f) * (0.55f + 0.45f * palette.fireballStrength)
			: std::clamp(physScale * 0.065f, 42.0f, 185.0f) * palette.fireballStrength;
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

			const float cloudGlowR = std::clamp(physScale * 0.22f, 160.0f, 820.0f) * (0.45f + 0.55f * strokeInt);
			const float groundGlowR = std::clamp(physScale * 0.085f, 50.0f, 290.0f) * (0.45f + 0.55f * strokeInt);
			emitBloomDisc(topPt, cloudGlowR, scaleAdditiveCol(palette.boltMidRgb.x, palette.boltMidRgb.y, palette.boltMidRgb.z, strokeInt * 0.55f));
			emitBloomDisc(endPt, groundGlowR, scaleAdditiveCol(palette.boltCoreRgb.x, palette.boltCoreRgb.y, palette.boltCoreRgb.z, strokeInt * 0.62f));

			const float glareFade = Clamp((strokeInt - 0.14f) / 0.86f, 0.0f, 1.0f);
			if (glareFade > 0.001f) {
				Color endGlareCol = scaleAdditiveCol(palette.boltCoreRgb.x, palette.boltCoreRgb.y, palette.boltCoreRgb.z, Clamp(strokeInt * 1.02f, 0.0f, 1.0f));
				endGlareCol.a = Uint8(Clamp(glareFade * 165.0f, 0.0f, 255.0f));
				emitGlareQuad(endPt, std::clamp(physScale * 0.07f, 44.0f, 250.0f) * glareFade, endGlareCol);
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
		const float cellRad = std::clamp(physScale * 0.34f, 280.0f, 1350.0f) * (0.55f + 0.45f * cf);
		emitBloomDisc(cellCorePt, cellRad, scaleAdditiveCol(cRgb.x, cRgb.y, cRgb.z, cf * 0.54f));
		emitBloomDisc(cellBreakPt, cellRad * 0.65f, scaleAdditiveCol(cRgb.x, cRgb.y, cRgb.z, cf * 0.48f));

		const float cloudGlareRamp = Clamp((cf - 0.18f) / 0.32f, 0.0f, 1.0f);
		const float cloudGlareSmooth = cloudGlareRamp * cloudGlareRamp * (3.0f - 2.0f * cloudGlareRamp);
		if (cloudGlareSmooth > 0.005f) {
			Color cloudGlareCol = scaleAdditiveCol(cRgb.x, cRgb.y, cRgb.z, Clamp(cf * 0.90f, 0.0f, 1.0f) * cloudGlareSmooth);
			cloudGlareCol.a = Uint8(Clamp(cloudGlareSmooth * 105.0f, 0.0f, 255.0f));
			emitGlareQuad(cellCorePt, std::clamp(physScale * 0.15f, 180.0f, 520.0f) * (0.35f + 0.65f * cf) * cloudGlareSmooth, cloudGlareCol);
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
			const float breakGlowR = std::clamp(physScale * 0.20f, 150.0f, 760.0f) * (0.45f + 0.55f * sInt);
			const float topPlumeR = std::clamp(physScale * 0.28f, 220.0f, 1050.0f) * (0.45f + 0.55f * sInt);
			emitBloomDisc(startPt, breakGlowR, scaleAdditiveCol(palette.boltMidRgb.x, palette.boltMidRgb.y, palette.boltMidRgb.z, sInt * 0.62f));
			emitBloomDisc(endPt, topPlumeR, scaleAdditiveCol(palette.leaderMidRgb.x, palette.leaderMidRgb.y, palette.leaderMidRgb.z, sInt * 0.52f));

			const float glareFade = Clamp((sInt - 0.12f) / 0.88f, 0.0f, 1.0f);
			if (glareFade > 0.001f) {
				Color breakGlare = scaleAdditiveCol(palette.boltCoreRgb.x, palette.boltCoreRgb.y, palette.boltCoreRgb.z, Clamp(sInt * 1.05f, 0.0f, 1.0f));
				breakGlare.a = Uint8(Clamp(glareFade * 175.0f, 0.0f, 255.0f));
				emitGlareQuad(startPt, std::clamp(physScale * 0.11f, 80.0f, 380.0f) * glareFade, breakGlare);

				Color topGlare = scaleAdditiveCol(palette.leaderCoreRgb.x, palette.leaderCoreRgb.y, palette.leaderCoreRgb.z, sInt * 0.90f);
				topGlare.a = Uint8(Clamp(glareFade * 125.0f, 0.0f, 255.0f));
				emitGlareQuad(endPt, std::clamp(physScale * 0.14f, 110.0f, 480.0f) * glareFade, topGlare);
			}
		} else {
			const float cloudGlowR = std::clamp(physScale * 0.26f, 200.0f, 980.0f) * (0.45f + 0.55f * sInt);
			const float groundGlowR = std::clamp(physScale * 0.11f, 70.0f, 380.0f) * (0.45f + 0.55f * sInt);
			emitBloomDisc(startPt, cloudGlowR, scaleAdditiveCol(palette.boltMidRgb.x, palette.boltMidRgb.y, palette.boltMidRgb.z, sInt * 0.62f));
			emitBloomDisc(endPt, groundGlowR, scaleAdditiveCol(palette.boltCoreRgb.x, palette.boltCoreRgb.y, palette.boltCoreRgb.z, sInt * 0.72f));

			const float glareFade = Clamp((sInt - 0.12f) / 0.88f, 0.0f, 1.0f);
			if (glareFade > 0.001f) {
				Color topGlareCol = scaleAdditiveCol(palette.boltMidRgb.x, palette.boltMidRgb.y, palette.boltMidRgb.z, sInt * 0.92f);
				topGlareCol.a = Uint8(Clamp(glareFade * 115.0f, 0.0f, 255.0f));
				emitGlareQuad(startPt, std::clamp(physScale * 0.15f, 120.0f, 540.0f) * glareFade, topGlareCol);

				Color endGlareCol = scaleAdditiveCol(palette.boltCoreRgb.x, palette.boltCoreRgb.y, palette.boltCoreRgb.z, Clamp(sInt * 1.10f, 0.0f, 1.0f));
				endGlareCol.a = Uint8(Clamp(glareFade * 210.0f, 0.0f, 255.0f));
				emitGlareQuad(endPt, std::clamp(physScale * 0.088f, 58.0f, 320.0f) * glareFade, endGlareCol);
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
		m_flakeVisible = false;
		m_emberVisible = false;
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
		m_flakeVisible = false;
		m_emberVisible = false;
		m_volcanicVisible = false;
		m_lightningVisible = false;
		return;
	}

	if (fs == Ship::DOCKED) {
		const SpaceStation *station = m_ship->GetDockedWith();
		if (!station || !station->IsGroundStation()) {
			m_precipVisible = false;
			m_flakeVisible = false;
			m_emberVisible = false;
			m_volcanicVisible = false;
			m_lightningVisible = false;
			return;
		}
	}

	const Frame *frame = Frame::GetFrame(m_ship->GetFrame());
	const Body *astro = frame ? frame->GetBody() : nullptr;
	if (!frame || !frame->IsRotFrame() || !astro || !astro->IsType(ObjectType::PLANET)) {
		m_precipVisible = false;
		m_flakeVisible = false;
		m_emberVisible = false;
		m_volcanicVisible = false;
		m_lightningVisible = false;
		return;
	}

	const Planet *planet = static_cast<const Planet *>(astro);
	const SystemBody *sbody = planet->GetSystemBody();
	if (!sbody) {
		m_precipVisible = false;
		m_flakeVisible = false;
		m_emberVisible = false;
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
		m_flakeVisible = false;
		m_emberVisible = false;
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

	// 2. Precipitation (Rain streaks + Snow/Ash/Dust textured particles & embers)
	m_precipVisible = false;
	m_flakeVisible = false;
	m_emberVisible = false;
	m_flakeVerts.Clear();
	m_emberVerts.Clear();

	const double precipCeilingAgl = std::max(cloudCeiling * 1.18, 450.0);
	if (agl <= precipCeilingAgl && weather.precipType != PrecipitationType::NONE && weather.precipIntensity > 0.05) {
		const float altFade = float(1.0 - Clamp((agl - precipCeilingAgl * 0.72) / std::max(1.0, precipCeilingAgl * 0.28), 0.0, 1.0));
		const float intensityAlpha = float(Clamp(0.36 + 0.62 * weather.precipIntensity + 0.12 * weather.stormIntensity, 0.0, 0.98)) * altFade;
		const vector3f upF = vector3f(up);
		const vector3f eastF = vector3f(east);
		const vector3f northF = vector3f(north);

		if (weather.precipType == PrecipitationType::RAIN) {
			const vector3d fallVel = -up * (15.5 + 5.5 * weather.stormIntensity);
			const vector3d relVelD = fallVel + weather.windVec - shipVel;
			const double relSpeedD = relVelD.Length();
			const vector3f relVel = vector3f(relVelD);
			const vector3f relDir = (relSpeedD > 1e-4) ? vector3f(relVelD / relSpeedD) : vector3f(-up);
			const int activeCount = Clamp(int((180.0 + 1620.0 * std::pow(weather.precipIntensity, 0.85)) * double(densityScale)), 0, NUM_PARTICLES);
			const float streakLen = Clamp(float(relSpeedD) * 0.052f, 0.75f, 6.2f);
			const vector3f streakVec = relDir * streakLen;
			const Color baseCol(198, 222, 245, 232);

			if (activeCount > 0 && intensityAlpha > 0.02f) {
				m_precipVerts.Clear();
				const vector3f step = relVel * timeStep;
				for (int i = 0; i < activeCount; ++i) {
					const float bounds = (i < NEAR_PARTICLES) ? NEAR_BOUNDS : BOX_BOUNDS;
					vector3f &pt = m_particles[i];
					if (!isPaused) {
						pt.x = WrapCoord(pt.x + step.x, bounds);
						pt.y = WrapCoord(pt.y + step.y, bounds);
						pt.z = WrapCoord(pt.z + step.z, bounds);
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
		} else {
			// Air density buoyancy/drag factor: denser air = more buoyancy & slower fall, thin air = faster fall
			const float airDragScale = Clamp(std::sqrt(1.225f / std::max(float(weather.densityKgM3), 0.02f)), 0.35f, 2.60f);

			if (weather.precipType == PrecipitationType::SNOW) {
				// Chemistry-dependent snow crystal density & color
				float chemFallMult = 1.0f;
				float chemFlutterMult = 1.0f;
				Color snowTint(238, 245, 255, 235);
				switch (weather.atmosChemistry) {
				case AtmosChemistry::CO2:
				case AtmosChemistry::CO:
					chemFallMult = 1.55f;
					chemFlutterMult = 0.65f;
					snowTint = Color(224, 232, 244, 230);
					break;
				case AtmosChemistry::SO2_SULFUR:
					chemFallMult = 1.75f;
					chemFlutterMult = 0.58f;
					snowTint = Color(238, 232, 192, 230);
					break;
				case AtmosChemistry::CH4_METHANE:
					chemFallMult = 1.38f;
					chemFlutterMult = 0.72f;
					snowTint = Color(232, 224, 206, 228);
					break;
				case AtmosChemistry::N2:
				case AtmosChemistry::H2:
				case AtmosChemistry::HE:
				case AtmosChemistry::AR:
					chemFallMult = 1.35f;
					chemFlutterMult = 0.74f;
					snowTint = Color(218, 234, 250, 225);
					break;
				case AtmosChemistry::O2_N2:
				default:
					break;
				}

				const float heavyFactor = Clamp(float(weather.precipIntensity - 0.30) / 0.55f, 0.0f, 1.0f);
				const float baseFallSpeed = Clamp((1.05f + 0.55f * heavyFactor) * chemFallMult * airDragScale, 0.45f, 6.5f);
				const float flutterAmp = (0.65f + 1.45f * heavyFactor) * chemFlutterMult / Clamp(airDragScale, 0.5f, 2.2f);
				const int activeCount = Clamp(int((140.0f + 1850.0f * std::pow(float(weather.precipIntensity), 1.15f)) * densityScale), 0, NUM_PARTICLES);
				const vector3f windShipVel = vector3f(weather.windVec * 0.92 - shipVel);

				if (activeCount > 0 && intensityAlpha > 0.02f) {
					for (int i = 0; i < activeCount; ++i) {
						const float bounds = (i < NEAR_PARTICLES) ? NEAR_BOUNDS : BOX_BOUNDS;
						uint32_t h = uint32_t(i) * 0x9E3779B1u ^ 0x4C11DB7u;
						const float rSize = LcgUnit(h);
						const float rPhase = LcgUnit(h) * 6.28318f;
						const float rSpin = LcgSigned(h) * 1.4f;
						const float fallVar = 0.75f + 0.50f * rSize;

						vector3f &pt = m_particles[i];
						if (!isPaused) {
							const float ph = float(gameTime * (1.35 + 0.65 * double(heavyFactor))) + rPhase;
							const float swayE = std::sin(ph) * flutterAmp;
							const float swayN = std::cos(ph * 0.79f + 1.1f) * flutterAmp;
							const float buoyU = std::sin(ph * 1.45f + 2.3f) * (flutterAmp * 0.28f);
							const vector3f curVel = windShipVel - upF * (baseFallSpeed * fallVar)
								+ eastF * swayE + northF * swayN + upF * buoyU;
							pt.x = WrapCoord(pt.x + curVel.x * timeStep, bounds);
							pt.y = WrapCoord(pt.y + curVel.y * timeStep, bounds);
							pt.z = WrapCoord(pt.z + curVel.z * timeStep, bounds);
						}

						const float distFade = Clamp(1.0f - pt.Length() / bounds, 0.0f, 1.0f);
						Color col = snowTint;
						col.a = Uint8(Clamp(float(snowTint.a) * (0.68f + 0.32f * heavyFactor) * intensityAlpha * distFade, 0.0f, 255.0f));
						if (col.a < 4)
							continue;

						// Light dusting: tiny crisp particles (0.014..0.028m). Heavy snow: thick feathery flakes (0.042..0.115m).
						const float minR = 0.014f + 0.028f * heavyFactor;
						const float maxR = 0.028f + 0.087f * heavyFactor;
						const float halfSize = minR + (maxR - minR) * std::pow(rSize, 1.35f);
						const float rot = float(gameTime) * rSpin + rPhase;
						// Cell (0,0): feathery snowflake
						EmitQuadBillboard(m_flakeVerts, pt, upF, halfSize, halfSize, rot,
							0.016f, 0.016f, 0.484f, 0.484f, col);
					}
					m_flakeVisible = (m_flakeVerts.GetNumVerts() >= 3);
				}
			} else if (weather.precipType == PrecipitationType::ASH) {
				const float fallSpeed = Clamp(1.25f * airDragScale, 0.40f, 5.20f);
				const float flutterAmp = 1.35f / Clamp(airDragScale, 0.55f, 2.20f);
				const float emberProb = Clamp(float(0.08 + 0.10 * sbody->GetVolcanicity() + 0.06 * weather.stormIntensity), 0.08f, 0.22f);
				const int activeCount = Clamp(int((200.0f + 1500.0f * std::pow(float(weather.precipIntensity), 0.85f)) * densityScale), 0, NUM_PARTICLES);
				const vector3f windShipVel = vector3f(weather.windVec * 0.95 - shipVel);

				if (activeCount > 0 && intensityAlpha > 0.02f) {
					for (int i = 0; i < activeCount; ++i) {
						const float bounds = (i < NEAR_PARTICLES) ? NEAR_BOUNDS : BOX_BOUNDS;
						uint32_t h = uint32_t(i) * 0x85EBCA77u ^ 0xA511E9B3u;
						const float rType = LcgUnit(h);
						const float rSize = LcgUnit(h);
						const float rTone = LcgUnit(h);
						const float rPhase = LcgUnit(h) * 6.28318f;
						const float rSpin = LcgSigned(h) * 1.8f;
						const bool isEmber = (rType < emberProb);

						vector3f &pt = m_particles[i];
						if (!isPaused) {
							const float ph = float(gameTime * 1.65) + rPhase;
							const float swayE = std::sin(ph) * flutterAmp;
							const float swayN = std::cos(ph * 0.83f + 0.7f) * flutterAmp;
							const float buoyU = std::sin(ph * 1.30f + 1.9f) * (flutterAmp * 0.35f) + (isEmber ? 0.42f : 0.0f);
							const float fallVar = isEmber ? (0.55f + 0.30f * rSize) : (0.72f + 0.56f * rSize);
							const vector3f curVel = windShipVel - upF * (fallSpeed * fallVar)
								+ eastF * swayE + northF * swayN + upF * buoyU;
							pt.x = WrapCoord(pt.x + curVel.x * timeStep, bounds);
							pt.y = WrapCoord(pt.y + curVel.y * timeStep, bounds);
							pt.z = WrapCoord(pt.z + curVel.z * timeStep, bounds);
						}

						const float distFade = Clamp(1.0f - pt.Length() / bounds, 0.0f, 1.0f);
						if (isEmber) {
							const float flicker = 0.65f + 0.35f * std::sin(float(gameTime * 6.5) + rPhase * 3.0f);
							const float emberAlpha = Clamp(intensityAlpha * distFade * flicker, 0.0f, 1.0f);
							if (emberAlpha < 0.04f)
								continue;
							const uint8_t gCol = uint8_t(Clamp((78.0f + 95.0f * rTone) * emberAlpha, 0.0f, 255.0f));
							const uint8_t bCol = uint8_t(Clamp((16.0f + 30.0f * rTone) * emberAlpha, 0.0f, 255.0f));
							const uint8_t rCol = uint8_t(Clamp(255.0f * emberAlpha, 0.0f, 255.0f));
							const float emberR = 0.025f + 0.037f * rSize;
							// Color.a = 0 disables anamorphic/starburst glare in ship_light_glare.frag -> clean hot radial ember
							EmitQuadBillboard(m_emberVerts, pt, upF, emberR, emberR, 0.0f,
								-1.0f, -1.0f, 1.0f, 1.0f, Color(rCol, gCol, bCol, 0));
						} else {
							const uint8_t lum = uint8_t(62 + int(56.0f * rTone));
							Color ashCol(lum, uint8_t(lum - 4), uint8_t(lum - 7), 215);
							ashCol.a = Uint8(Clamp(float(ashCol.a) * intensityAlpha * distFade, 0.0f, 255.0f));
							if (ashCol.a < 4)
								continue;
							const float halfW = 0.032f + 0.063f * rSize;
							const float halfH = halfW * (0.65f + 0.70f * rTone);
							const float rot = float(gameTime) * rSpin + rPhase;
							// Cell (1,0): irregular flaky ash
							EmitQuadBillboard(m_flakeVerts, pt, upF, halfW, halfH, rot,
								0.516f, 0.016f, 0.984f, 0.484f, ashCol);
						}
					}
					m_flakeVisible = (m_flakeVerts.GetNumVerts() >= 3);
					m_emberVisible = (m_emberVerts.GetNumVerts() >= 3);
				}
			} else if (weather.precipType == PrecipitationType::DUST) {
				// Landing-dusting effect: ~22% soft billowing dust puffs + ~78% slightly darker thin discrete dust grains (no trailing lines)
				const Color surfDust = sbody->CalcSurfaceDustColor();
				const float settleSpeed = Clamp(0.65f * airDragScale, 0.25f, 2.20f);
				const int activeCount = Clamp(int((220.0f + 1650.0f * std::pow(float(weather.precipIntensity), 0.85f)) * densityScale), 0, NUM_PARTICLES);
				const vector3f windShipVel = vector3f(weather.windVec * 1.12 - shipVel);

				if (activeCount > 0 && intensityAlpha > 0.02f) {
					for (int i = 0; i < activeCount; ++i) {
						const float bounds = (i < NEAR_PARTICLES) ? NEAR_BOUNDS : BOX_BOUNDS;
						uint32_t h = uint32_t(i) * 0xC2B2AE35u ^ 0x27D4EB2Fu;
						const float rKind = LcgUnit(h);
						const float rSize = LcgUnit(h);
						const float rTone = LcgUnit(h);
						const float rPhase = LcgUnit(h) * 6.28318f;
						const float rSpin = LcgSigned(h) * 2.2f;
						const bool isPuff = (rKind < 0.22f);

						vector3f &pt = m_particles[i];
						if (!isPaused) {
							const float ph = float(gameTime * 2.1) + rPhase;
							const float eddyAmp = isPuff ? 0.75f : 1.15f;
							const vector3f eddy = eastF * (std::sin(ph) * eddyAmp)
								+ northF * (std::cos(ph * 0.87f + 1.4f) * eddyAmp)
								+ upF * (std::sin(ph * 1.25f) * 0.30f);
							const vector3f curVel = windShipVel * (isPuff ? 0.85f : 1.0f) - upF * settleSpeed + eddy;
							pt.x = WrapCoord(pt.x + curVel.x * timeStep, bounds);
							pt.y = WrapCoord(pt.y + curVel.y * timeStep, bounds);
							pt.z = WrapCoord(pt.z + curVel.z * timeStep, bounds);
						}

						const float distFade = Clamp(1.0f - pt.Length() / bounds, 0.0f, 1.0f);
						if (isPuff) {
							const float darkScale = 0.72f + 0.16f * rTone;
							Color puffCol(
								Uint8(Clamp(float(surfDust.r) * darkScale, 0.0f, 255.0f)),
								Uint8(Clamp(float(surfDust.g) * darkScale, 0.0f, 255.0f)),
								Uint8(Clamp(float(surfDust.b) * darkScale, 0.0f, 255.0f)),
								Uint8(Clamp((24.0f + 30.0f * float(weather.precipIntensity)) * intensityAlpha * distFade, 0.0f, 255.0f)));
							if (puffCol.a < 2)
								continue;
							const float puffR = 0.65f + 1.20f * rSize;
							const float rot = float(gameTime) * (rSpin * 0.25f) + rPhase;
							// Cell (1,1): landing dust puff
							EmitQuadBillboard(m_flakeVerts, pt, upF, puffR, puffR, rot,
								0.516f, 0.516f, 0.984f, 0.984f, puffCol);
						} else {
							const float darkScale = 0.52f + 0.20f * rTone;
							Color grainCol(
								Uint8(Clamp(float(surfDust.r) * darkScale, 0.0f, 255.0f)),
								Uint8(Clamp(float(surfDust.g) * darkScale, 0.0f, 255.0f)),
								Uint8(Clamp(float(surfDust.b) * darkScale, 0.0f, 255.0f)),
								Uint8(Clamp((125.0f + 70.0f * rTone) * intensityAlpha * distFade, 0.0f, 255.0f)));
							if (grainCol.a < 4)
								continue;
							const float halfW = 0.018f + 0.028f * rSize;
							const float halfH = halfW * (0.55f + 0.27f * rTone);
							const float rot = float(gameTime) * rSpin + rPhase;
							// Cell (0,1): discrete fine dust grain (no trailing line)
							EmitQuadBillboard(m_flakeVerts, pt, upF, halfW, halfH, rot,
								0.016f, 0.516f, 0.484f, 0.984f, grainCol);
						}
					}
					m_flakeVisible = (m_flakeVerts.GetNumVerts() >= 3);
				}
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
					if (!humidSteam && (i & 3) == 0) {
						const float eAlpha = Clamp(alphaScale * distFade, 0.0f, 1.0f);
						if (eAlpha >= 0.04f) {
							const uint8_t er = uint8_t(Clamp(255.0f * eAlpha, 0.0f, 255.0f));
							const uint8_t eg = uint8_t(Clamp(135.0f * eAlpha, 0.0f, 255.0f));
							const uint8_t eb = uint8_t(Clamp(38.0f * eAlpha, 0.0f, 255.0f));
							EmitQuadBillboard(m_emberVerts, pt, vector3f(up), 0.045f, 0.045f, 0.0f,
								-1.0f, -1.0f, 1.0f, 1.0f, Color(er, eg, eb, 0));
							m_emberVisible = (m_emberVerts.GetNumVerts() >= 3);
						}
						continue;
					}

					Color cHead = humidSteam ? Color(210, 206, 198, 120) : Color(72, 66, 62, 130);
					cHead.a = Uint8(Clamp(float(cHead.a) * alphaScale * distFade, 0.0f, 255.0f));
					if (cHead.a < 4)
						continue;

					Color cTail = cHead;
					cTail.a = Uint8(float(cHead.a) * 0.25f);
					m_volcanicVerts.Add(pt, cHead);
					m_volcanicVerts.Add(pt - streakVec, cTail);
				}

				m_volcanicVisible = (m_volcanicVerts.GetNumVerts() >= 2);
			}
		}
	}
}

void WeatherEffects::Render(Graphics::Renderer *r)
{
	PROFILE_SCOPED();
	if (!r || (!m_precipVisible && !m_flakeVisible && !m_emberVisible && !m_lightningVisible && !m_volcanicVisible))
		return;

	r->SetTransform(matrix4x4f(m_transform));

	if (m_precipVisible && m_precipMaterial.Valid() && m_precipVerts.GetNumVerts() >= 2) {
		r->DrawBuffer(&m_precipVerts, m_precipMaterial.Get());
	}

	if (m_flakeVisible && m_flakeMaterial.Valid() && m_flakeVerts.GetNumVerts() >= 3) {
		r->DrawBuffer(&m_flakeVerts, m_flakeMaterial.Get());
	}

	if (m_volcanicVisible && m_precipMaterial.Valid() && m_volcanicVerts.GetNumVerts() >= 2) {
		r->DrawBuffer(&m_volcanicVerts, m_precipMaterial.Get());
	}

	if (m_emberVisible && m_lightningBloomMaterial.Valid() && m_emberVerts.GetNumVerts() >= 3) {
		r->DrawBuffer(&m_emberVerts, m_lightningBloomMaterial.Get());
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
