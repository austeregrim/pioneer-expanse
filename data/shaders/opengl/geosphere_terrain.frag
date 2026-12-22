// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "attributes.glsl"
#include "lib.glsl"
#include "basesphere_uniforms.glsl"
#include "spotlights.glsl"

#define WATER_SHINE 16.0

uniform sampler2D texture0;
uniform sampler2D texture1;
uniform sampler2D oceanTexA;
uniform sampler2D oceanTexB;
uniform sampler2D terrainRegolithTex;
uniform sampler2D terrainCliffTex;
uniform sampler2D terrainIceTex;
uniform sampler2D demDetailTex;
uniform sampler2D strataLutTex;
in vec2 texCoord0;

uniform int NumShadows;
uniform vec3 PatchTileOffset;
uniform vec3 PatchMacroOffset;
uniform vec4 WaterParams;
uniform float enhancedGraphics;
uniform float uTime;
uniform vec4 CloudWeather;
uniform vec3 LightningColor;
uniform vec4 IceParams;
uniform float TerrainQuality;
uniform vec4 DemParams;
uniform vec4 StrataParams;
uniform vec4 DemScanParams;
uniform vec4 AtmoScanParams;
uniform vec4 LightFlashParams;
uniform float sceneExposure;
uniform float starWhiteBalance;
uniform float spectralScanMode;

in float dist;

in vec3 varyingEyepos;
in vec3 varyingNormal;
in vec3 objNormal;
in vec3 patchLocalPos;
in vec3 varyingObjX;
in vec3 varyingObjY;
in vec3 varyingObjZ;
in vec4 vertexColor;
in float vShoreDistM;
in float vStrataCoordM;
in vec4 vGeoProv;

#ifdef TERRAIN_WITH_LAVA
in vec4 varyingEmission;
#endif

out vec4 frag_color;

uniform float PatchDetailFrequency;

#define detailScaleHi (PatchDetailFrequency * 4.0)
#define detailScaleLo (PatchDetailFrequency * 0.5)

float geoHash31(vec3 p)
{
	p = fract(p * 0.1031);
	p += dot(p, p.yzx + 33.33);
	return fract((p.x + p.y) * p.z);
}

float geoNoise3D(vec3 p)
{
	vec3 i = floor(p);
	vec3 f = fract(p);
	f = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);

	float n000 = geoHash31(i + vec3(0.0, 0.0, 0.0));
	float n100 = geoHash31(i + vec3(1.0, 0.0, 0.0));
	float n010 = geoHash31(i + vec3(0.0, 1.0, 0.0));
	float n110 = geoHash31(i + vec3(1.0, 1.0, 0.0));
	float n001 = geoHash31(i + vec3(0.0, 0.0, 1.0));
	float n101 = geoHash31(i + vec3(1.0, 0.0, 1.0));
	float n011 = geoHash31(i + vec3(0.0, 1.0, 1.0));
	float n111 = geoHash31(i + vec3(1.0, 1.0, 1.0));

	float nx00 = mix(n000, n100, f.x);
	float nx10 = mix(n010, n110, f.x);
	float nx01 = mix(n001, n101, f.x);
	float nx11 = mix(n011, n111, f.x);

	return mix(mix(nx00, nx10, f.y), mix(nx01, nx11, f.y), f.z);
}

float geoFbm3D(vec3 p)
{
	float sum = 0.5 * geoNoise3D(p);
	p = p * 2.12 + vec3(7.3, 13.7, 5.1);
	sum += 0.25 * geoNoise3D(p);
	return sum * (1.0 / 0.75);
}

float evalOrganicSnowOrb(vec3 p, float pFootprint)
{
	const mat3 rotA = mat3(0.80, 0.60, 0.00, -0.48, 0.64, 0.60, 0.36, -0.48, 0.80);
	const mat3 rotB = mat3(0.36, -0.48, 0.80, 0.80, 0.60, 0.00, -0.48, 0.64, 0.60);
	vec3 pA = rotA * p;
	vec3 pB = rotB * p;
	float o1 = geoNoise3D(pA * 5.5 + vec3(3.1, 7.4, 1.9));
	vec3 warp = vec3(o1 - 0.5, geoNoise3D(pB * 5.5 + vec3(9.2, 2.7, 5.3)) - 0.5, geoNoise3D(p * 5.5 + vec3(4.8, 6.1, 8.2)) - 0.5);
	float o2 = geoNoise3D(pB * 12.0 + warp * 1.15);
	float w3 = 1.0 - smoothstep(0.012, 0.036, pFootprint);
	float o3 = (w3 > 0.005) ? geoNoise3D(pA * 25.0 + warp * 1.65) : 0.5;
	return o1 * 0.52 + o2 * 0.32 + mix(0.5, o3, w3) * 0.16;
}

float geoPeriodicNoise3D(vec3 p, float period)
{
	vec3 fp = floor(p);
	vec3 f = p - fp;
	f = f * f * (3.0 - 2.0 * f);

	float per = max(period, 1.0);
	float invPer = 1.0 / per;
	vec3 i0 = fp - per * floor(fp * invPer);
	i0 -= per * step(per - 0.5, i0);
	vec3 i1 = i0 + 1.0;
	i1 -= per * step(per - 0.5, i1);

	float n000 = geoHash31(vec3(i0.x, i0.y, i0.z));
	float n100 = geoHash31(vec3(i1.x, i0.y, i0.z));
	float n010 = geoHash31(vec3(i0.x, i1.y, i0.z));
	float n110 = geoHash31(vec3(i1.x, i1.y, i0.z));
	float n001 = geoHash31(vec3(i0.x, i0.y, i1.z));
	float n101 = geoHash31(vec3(i1.x, i0.y, i1.z));
	float n011 = geoHash31(vec3(i0.x, i1.y, i1.z));
	float n111 = geoHash31(vec3(i1.x, i1.y, i1.z));

	float nx00 = mix(n000, n100, f.x);
	float nx10 = mix(n010, n110, f.x);
	float nx01 = mix(n001, n101, f.x);
	float nx11 = mix(n011, n111, f.x);

	return mix(mix(nx00, nx10, f.y), mix(nx01, nx11, f.y), f.z);
}

float geoPeriodicFbm3D(vec3 p, float period)
{
	float sum = 0.5 * geoPeriodicNoise3D(p, period);
	sum += 0.25 * geoPeriodicNoise3D(p * 2.0, period * 2.0);
	return sum * (1.0 / 0.75);
}

vec4 sampleTexNoTile(sampler2D tex, vec2 uv, vec2 duvdx, vec2 duvdy, float tilePeriod)
{
	vec2 i = floor(uv);
	vec2 f = uv - i;

	vec2 v0 = i;
	vec2 v1 = i + vec2(1.0, 1.0);
	vec2 v2 = (f.x >= f.y) ? (i + vec2(1.0, 0.0)) : (i + vec2(0.0, 1.0));

	float w0 = 1.0 - max(f.x, f.y);
	float w1 = min(f.x, f.y);
	float w2 = abs(f.x - f.y);

	vec3 w = vec3(w0, w1, w2);
	w = w * w * w;
	w /= max(w.x + w.y + w.z, 1e-5);

	// Top 2 dominant simplex corners (cuts textureGrad + trig work by 33% with zero seam)
	vec2 vkA = v0;
	vec2 vkB = v1;
	float wA = w.x;
	float wB = w.y;
	if (w.y >= w.x && w.y >= w.z) {
		vkA = v1; wA = w.y;
		if (w.x >= w.z) { vkB = v0; wB = w.x; } else { vkB = v2; wB = w.z; }
	} else if (w.z >= w.x && w.z >= w.y) {
		vkA = v2; wA = w.z;
		if (w.x >= w.y) { vkB = v0; wB = w.x; } else { vkB = v1; wB = w.y; }
	} else if (w.z > w.y) {
		vkB = v2; wB = w.z;
	}
	bool useB = (wB >= 0.28 * wA);
	float invWSum = 1.0 / max(useB ? (wA + wB) : wA, 1e-5);
	wA *= invWSum;
	wB *= invWSum;

	const vec2 kRot8[8] = vec2[8](
		vec2(1.0, 0.0), vec2(0.70710678, 0.70710678),
		vec2(0.0, 1.0), vec2(-0.70710678, 0.70710678),
		vec2(-1.0, 0.0), vec2(-0.70710678, -0.70710678),
		vec2(0.0, -1.0), vec2(0.70710678, -0.70710678)
	);

	vec2 vidA = mod(vkA, tilePeriod);
	float h0A = geoHash31(vec3(vidA, 17.3));
	vec2 offA = fract(vec2(h0A * 17.371, h0A * 53.917));
	vec2 csA = kRot8[int(clamp(floor(h0A * 8.0), 0.0, 7.0))];
	float cA = csA.x, sA = csA.y;
	mat2 rotA = mat2(cA, -sA, sA, cA);
	vec2 ruvA = rotA * (uv - vkA) + offA;
	vec4 smpA = textureGrad(tex, ruvA, rotA * duvdx, rotA * duvdy);
	vec2 nTexA = smpA.rg * 2.0 - 1.0;
	vec2 nAcc = vec2(cA * nTexA.x - sA * nTexA.y, sA * nTexA.x + cA * nTexA.y) * wA;
	vec2 baAcc = smpA.ba * wA;

	if (useB) {
		vec2 vidB = mod(vkB, tilePeriod);
		float h0B = geoHash31(vec3(vidB, 17.3));
		vec2 offB = fract(vec2(h0B * 17.371, h0B * 53.917));
		vec2 csB = kRot8[int(clamp(floor(h0B * 8.0), 0.0, 7.0))];
		float cB = csB.x, sB = csB.y;
		mat2 rotB = mat2(cB, -sB, sB, cB);
		vec2 ruvB = rotB * (uv - vkB) + offB;
		vec4 smpB = textureGrad(tex, ruvB, rotB * duvdx, rotB * duvdy);
		vec2 nTexB = smpB.rg * 2.0 - 1.0;
		nAcc += vec2(cB * nTexB.x - sB * nTexB.y, sB * nTexB.x + cB * nTexB.y) * wB;
		baAcc += smpB.ba * wB;
	}

	return vec4(nAcc * 0.5 + 0.5, baAcc);
}

vec4 sampleDomAxisNoTile(sampler2D tex, vec3 wPos, vec3 dWdx, vec3 dWdy, vec3 tw, float invScale, float tilePeriod)
{
	if (tw.x >= tw.y && tw.x >= tw.z)
		return sampleTexNoTile(tex, wPos.yz * invScale, dWdx.yz * invScale, dWdy.yz * invScale, tilePeriod);
	if (tw.y >= tw.z)
		return sampleTexNoTile(tex, wPos.xz * invScale, dWdx.xz * invScale, dWdy.xz * invScale, tilePeriod);
	return sampleTexNoTile(tex, wPos.xy * invScale, dWdx.xy * invScale, dWdy.xy * invScale, tilePeriod);
}

vec4 sampleTriPlanarNoTile(sampler2D tex, vec3 wPos, vec3 dWdx, vec3 dWdy, vec3 tw, float invScale, float tilePeriod)
{
	int axisA = 0;
	int axisB = 1;
	float wA = tw.x;
	float wB = tw.y;
	if (tw.y >= tw.x && tw.y >= tw.z) {
		axisA = 1; wA = tw.y;
		if (tw.x >= tw.z) { axisB = 0; wB = tw.x; } else { axisB = 2; wB = tw.z; }
	} else if (tw.z >= tw.x && tw.z >= tw.y) {
		axisA = 2; wA = tw.z;
		if (tw.x >= tw.y) { axisB = 0; wB = tw.x; } else { axisB = 1; wB = tw.y; }
	} else if (tw.z > tw.y) {
		axisB = 2; wB = tw.z;
	}

	vec2 uvA = ((axisA == 0) ? wPos.yz : ((axisA == 1) ? wPos.xz : wPos.xy)) * invScale;
	vec2 dxA = ((axisA == 0) ? dWdx.yz : ((axisA == 1) ? dWdx.xz : dWdx.xy)) * invScale;
	vec2 dyA = ((axisA == 0) ? dWdy.yz : ((axisA == 1) ? dWdy.xz : dWdy.xy)) * invScale;
	vec4 acc = sampleTexNoTile(tex, uvA, dxA, dyA, tilePeriod);
	if (wB >= 0.22 * wA) {
		vec2 uvB = ((axisB == 0) ? wPos.yz : ((axisB == 1) ? wPos.xz : wPos.xy)) * invScale;
		vec2 dxB = ((axisB == 0) ? dWdx.yz : ((axisB == 1) ? dWdx.xz : dWdx.xy)) * invScale;
		vec2 dyB = ((axisB == 0) ? dWdy.yz : ((axisB == 1) ? dWdy.xz : dWdy.xy)) * invScale;
		vec4 accB = sampleTexNoTile(tex, uvB, dxB, dyB, tilePeriod);
		acc = mix(acc, accB, wB / max(wA + wB, 1e-5));
	}
	return acc;
}

vec4 sampleTriPlanar(sampler2D tex, vec3 wPos, vec3 dWdx, vec3 dWdy, vec3 tw, float invScale)
{
	vec4 acc = vec4(0.0);
	float wSum = 0.0;
	if (tw.x > 0.01) {
		acc += textureGrad(tex, wPos.yz * invScale, dWdx.yz * invScale, dWdy.yz * invScale) * tw.x;
		wSum += tw.x;
	}
	if (tw.y > 0.01) {
		acc += textureGrad(tex, wPos.xz * invScale, dWdx.xz * invScale, dWdy.xz * invScale) * tw.y;
		wSum += tw.y;
	}
	if (tw.z > 0.01) {
		acc += textureGrad(tex, wPos.xy * invScale, dWdx.xy * invScale, dWdy.xy * invScale) * tw.z;
		wSum += tw.z;
	}
	return (wSum > 0.0) ? (acc / wSum) : vec4(0.5, 0.5, 0.5, 0.65);
}

vec4 evalIceSubsurfacePlane(
	vec2 uvBase, vec2 dPlane, vec2 duvdx, vec2 duvdy,
	float strataWave, int iceQual, float nearFade, out vec2 midSubN)
{
	midSubN = vec2(0.0);
	const float tilePeriod = 256.0;

	vec2 i = floor(uvBase);
	vec2 f = uvBase - i;
	vec2 v0 = i;
	vec2 v1 = i + vec2(1.0, 1.0);
	vec2 v2 = (f.x >= f.y) ? (i + vec2(1.0, 0.0)) : (i + vec2(0.0, 1.0));

	vec3 w = vec3(1.0 - max(f.x, f.y), min(f.x, f.y), abs(f.x - f.y));
	w = w * w * w;
	w /= max(w.x + w.y + w.z, 1e-5);

	vec2 vkA = v0;
	vec2 vkB = v1;
	float wA = 0.0;
	float wB = 0.0;
	int activeCount = 0;
	for (int k = 0; k < 3; ++k) {
		float wk = (k == 0) ? w.x : ((k == 1) ? w.y : w.z);
		if (wk < 0.03)
			continue;
		vec2 vk = (k == 0) ? v0 : ((k == 1) ? v1 : v2);
		if (activeCount == 0) {
			vkA = vk;
			wA = wk;
			activeCount = 1;
		} else {
			vkB = vk;
			wB = wk;
			activeCount = 2;
			break;
		}
	}
	float wNorm = max(wA + wB, 1e-5);
	wA /= wNorm;
	wB /= wNorm;

	vec2 vidA = mod(vkA, tilePeriod);
	float angA = geoHash31(vec3(vidA, 17.3)) * 6.2831853;
	float cA = cos(angA), sA = sin(angA);
	mat2 rotA = mat2(cA, -sA, sA, cA);
	vec2 offA = vec2(geoHash31(vec3(vidA, 53.7)), geoHash31(vec3(vidA, 91.1)));
	vec2 rdxA = rotA * duvdx;
	vec2 rdyA = rotA * duvdy;

	mat2 rotB = rotA;
	vec2 offB = offA;
	vec2 rdxB = rdxA;
	vec2 rdyB = rdyA;
	float cB = cA, sB = sA;
	if (activeCount > 1) {
		vec2 vidB = mod(vkB, tilePeriod);
		float angB = geoHash31(vec3(vidB, 17.3)) * 6.2831853;
		cB = cos(angB);
		sB = sin(angB);
		rotB = mat2(cB, -sB, sB, cB);
		offB = vec2(geoHash31(vec3(vidB, 53.7)), geoHash31(vec3(vidB, 91.1)));
		rdxB = rotB * duvdx;
		rdyB = rotB * duvdy;
	}

	int steps = (iceQual >= 4) ? 16 : ((iceQual == 3) ? 10 : 6);
#ifdef GL_ES
	if (steps > 8) steps = 8;
#endif
	float zMax = (iceQual >= 4) ? 0.72 : ((iceQual == 3) ? 0.68 : 0.56);
	bool useSecondSimplex = (activeCount > 1) && ((iceQual >= 4) || (iceQual == 3 && wB > 0.08));
	float dz = zMax / float(steps);
	float stepUV = length(dPlane) * dz;
	float wallW = clamp(max(0.085, stepUV * 95.0), 0.085, 0.55);

	vec3 T = vec3(1.0);
	vec3 volCol = vec3(0.0);
	float crackAccum = 0.0;
	vec3 iceAbsorb = exp(-vec3(3.4, 1.05, 0.38) * dz);

#ifdef GL_ES
	for (int s = 0; s < 8; ++s) {
#else
	for (int s = 0; s < 16; ++s) {
#endif
		if (s >= steps)
			break;
		float depthT = (float(s) + 0.5) / float(steps);
		float z = depthT * zMax;

		float layerPhase = z / 0.24 + strataWave;
		float strataPulse = exp(-pow(fract(layerPhase) - 0.5, 2.0) * 55.0);

		vec2 pA = uvBase + dPlane * z - vkA;
		vec4 smp = textureGrad(terrainIceTex, rotA * pA + offA, rdxA, rdyA);
		vec2 nWorld = vec2(cA * (smp.r * 2.0 - 1.0) - sA * (smp.g * 2.0 - 1.0), sA * (smp.r * 2.0 - 1.0) + cA * (smp.g * 2.0 - 1.0));
		float curW = (s == 0) ? 0.075 : wallW;
		float wallHitA = 1.0 - smoothstep(0.01, curW, smp.b);
		float cloudA = smp.a;
		float wallHit = wallHitA;
		float cloudVal = cloudA;
		if (useSecondSimplex) {
			vec2 pB = uvBase + dPlane * z - vkB;
			vec4 smpB = textureGrad(terrainIceTex, rotB * pB + offB, rdxB, rdyB);
			vec2 nB = vec2(cB * (smpB.r * 2.0 - 1.0) - sB * (smpB.g * 2.0 - 1.0), sB * (smpB.r * 2.0 - 1.0) + cB * (smpB.g * 2.0 - 1.0));
			nWorld = nWorld * wA + nB * wB;
			wallHit = wallHitA * wA + (1.0 - smoothstep(0.01, curW, smpB.b)) * wB;
			cloudVal = cloudA * wA + smpB.a * wB;
		}
		if (s == steps / 3) {
			midSubN = nWorld;
		}

		wallHit *= nearFade;
		float stria = (iceQual >= 3 && wallHit > 0.02)
			? (0.78 + 0.44 * geoPeriodicNoise3D(vec3((uvBase + dPlane * z) * 16.0, z * 4.5), 4096.0))
			: 1.0;
		float cloudDens = smoothstep(0.32, 0.88, cloudVal) * nearFade;

		vec3 wallCol = (s == 0)
			? vec3(0.95, 0.98, 1.00)
			: mix(vec3(0.66, 0.92, 1.00), vec3(0.16, 0.62, 0.90), depthT);
		wallCol *= stria * (1.0 + 0.38 * strataPulse);

		vec3 cloudCol = mix(vec3(0.34, 0.74, 0.92), vec3(0.10, 0.42, 0.66), depthT);
		float cloudAmt = clamp(cloudDens * (0.28 + 0.28 * strataPulse + 0.36 * wallHit) + strataPulse * 0.10, 0.0, 0.75);

		float wallAlpha = wallHit * mix(0.76, 0.38, depthT);
		float stepAlpha = clamp(wallAlpha + cloudAmt * 0.48, 0.0, 0.94);
		vec3 stepScatter = wallCol * wallAlpha + cloudCol * (cloudAmt * 0.52);

		volCol += T * stepScatter;
		crackAccum += wallHit * (1.0 - depthT * 0.55) * (T.g * 0.75 + 0.25);
		T *= (1.0 - stepAlpha * 0.72) * iceAbsorb;
	}

	vec2 pBasalA = (uvBase + dPlane * 0.85 - vkA) * 0.42;
	float basalCloud = textureGrad(terrainIceTex, rotA * pBasalA + offA + vec2(0.37, 0.61), rdxA * 0.42, rdyA * 0.42).a;
	vec3 basalCol = mix(vec3(0.024, 0.095, 0.24), vec3(0.055, 0.195, 0.38), smoothstep(0.25, 0.85, basalCloud));
	volCol += T * basalCol;
	return vec4(volCol, clamp(crackAccum * 0.28, 0.0, 1.8));
}

vec4 evalIceSubsurfaceVolume(
	vec3 worldM, vec3 dWdx, vec3 dWdy, vec3 tw, vec3 parallaxStep,
	float strataWave, int iceQual, float nearFade, out vec2 midSubN)
{
	const float invScale = 1.0 / 16.0;
	int axisA = 0;
	int axisB = 1;
	float wA = tw.x;
	float wB = tw.y;
	if (tw.y >= tw.x && tw.y >= tw.z) {
		axisA = 1;
		wA = tw.y;
		if (tw.x >= tw.z) {
			axisB = 0;
			wB = tw.x;
		} else {
			axisB = 2;
			wB = tw.z;
		}
	} else if (tw.z >= tw.x && tw.z >= tw.y) {
		axisA = 2;
		wA = tw.z;
		if (tw.x >= tw.y) {
			axisB = 0;
			wB = tw.x;
		} else {
			axisB = 1;
			wB = tw.y;
		}
	} else {
		axisA = 0;
		wA = tw.x;
		if (tw.y >= tw.z) {
			axisB = 1;
			wB = tw.y;
		} else {
			axisB = 2;
			wB = tw.z;
		}
	}

	vec2 uvA = ((axisA == 0) ? worldM.yz : ((axisA == 1) ? worldM.xz : worldM.xy)) * invScale;
	vec2 dpA = ((axisA == 0) ? parallaxStep.yz : ((axisA == 1) ? parallaxStep.xz : parallaxStep.xy)) * invScale;
	vec2 dxA = ((axisA == 0) ? dWdx.yz : ((axisA == 1) ? dWdx.xz : dWdx.xy)) * invScale;
	vec2 dyA = ((axisA == 0) ? dWdy.yz : ((axisA == 1) ? dWdy.xz : dWdy.xy)) * invScale;
	vec2 nA = vec2(0.0);
	vec4 res = evalIceSubsurfacePlane(uvA, dpA, dxA, dyA, strataWave, iceQual, nearFade, nA);
	midSubN = nA;

	if (wB >= 0.06) {
		vec2 uvB = ((axisB == 0) ? worldM.yz : ((axisB == 1) ? worldM.xz : worldM.xy)) * invScale;
		vec2 dpB = ((axisB == 0) ? parallaxStep.yz : ((axisB == 1) ? parallaxStep.xz : parallaxStep.xy)) * invScale;
		vec2 dxB = ((axisB == 0) ? dWdx.yz : ((axisB == 1) ? dWdx.xz : dWdx.xy)) * invScale;
		vec2 dyB = ((axisB == 0) ? dWdy.yz : ((axisB == 1) ? dWdy.xz : dWdy.xy)) * invScale;
		vec2 nB = vec2(0.0);
		vec4 resB = evalIceSubsurfacePlane(uvB, dpB, dxB, dyB, strataWave, iceQual, nearFade, nB);
		float bT = smoothstep(0.06, 0.94, wB / max(wA + wB, 1e-5));
		res = mix(res, resB, bT);
		midSubN = mix(nA, nB, bT);
	}
	return res;
}

vec3 evalSnowPinpointGlints(
	vec2 gUV, vec2 dUVdx, vec2 dUVdy, float cellFreq,
	vec3 snowN, vec3 lTan, vec3 lBitan, vec3 L, vec3 H, vec2 fovXY,
	float seedOff, float distFade)
{
	vec2 sp = gUV * cellFreq;
	vec2 dpdx = dUVdx * cellFreq;
	vec2 dpdy = dUVdy * cellFreq;
	float cellPx = 1.0 / max(max(length(dpdx), length(dpdy)), 1e-4);
	float aliasFade = smoothstep(2.5, 7.5, cellPx);
	if (aliasFade <= 0.001)
		return vec3(0.0);

	vec2 c = mod(floor(sp), 4096.0);
	vec2 f = fract(sp);
	vec2 j = vec2(geoHash31(vec3(c, seedOff)), geoHash31(vec3(c, seedOff + 13.7)));
	float j2 = geoHash31(vec3(c, seedOff + 31.3));
	vec2 cPos = 0.22 + 0.56 * j;
	vec2 dp = f - cPos;

	vec2 jFov = vec2(geoHash31(vec3(c, seedOff + 59.1)), geoHash31(vec3(c, seedOff + 83.9)));
	vec2 fovPhase = fract(fovXY * 1.85 + jFov) - 0.5;
	float fovCatch = exp(-dot(fovPhase, fovPhase) * 24.0);
	if (fovCatch <= 0.01)
		return vec3(0.0);

	vec2 tilt = (j - 0.5) * 1.45;
	vec3 crystN = normalize(snowN + (lTan * tilt.x + lBitan * tilt.y) * 0.85);
	float align = max(dot(crystN, H), 0.0);
	float flash = pow(align, 64.0) * step(0.18, j2) * fovCatch;
	if (flash <= 0.002)
		return vec3(0.0);

	float det = dpdx.x * dpdy.y - dpdx.y * dpdy.x;
	float invDet = (abs(det) > 1e-7) ? (1.0 / det) : 0.0;
	vec2 pxVec = vec2(dpdy.y * dp.x - dpdy.x * dp.y, -dpdx.y * dp.x + dpdx.x * dp.y) * invDet;
	float rPx = length(pxVec);
	if (rPx > 2.2)
		return vec3(0.0);

	float core = exp(-rPx * rPx * 3.4) * 22.0;
	float facetLit = max(dot(crystN, L), 0.12);
	vec3 glintTint = mix(vec3(0.95, 0.98, 1.04), vec3(1.04, 0.99, 0.94), j2);
	return glintTint * core * flash * facetLit * aliasFade * distFade;
}

vec3 evalHeroSnowStarbursts(
	vec2 gUV, vec2 dUVdx, vec2 dUVdy, float cellFreq,
	vec3 snowN, vec3 lTan, vec3 lBitan, vec3 L, vec3 H, vec2 fovXY,
	float seedOff, float distFade)
{
	vec2 sp = gUV * cellFreq;
	vec2 dpdx = dUVdx * cellFreq;
	vec2 dpdy = dUVdy * cellFreq;
	float cellPx = 1.0 / max(max(length(dpdx), length(dpdy)), 1e-4);
	float aliasFade = smoothstep(4.0, 12.0, cellPx);
	if (aliasFade <= 0.001)
		return vec3(0.0);

	float det = dpdx.x * dpdy.y - dpdx.y * dpdy.x;
	if (abs(det) <= 1e-7)
		return vec3(0.0);
	float invDet = 1.0 / det;

	vec2 baseCell = floor(sp);
	vec2 fracSp = fract(sp);
	vec3 accum = vec3(0.0);

	for (int oy = -1; oy <= 1; ++oy) {
		for (int ox = -1; ox <= 1; ++ox) {
			vec2 cellOff = vec2(float(ox), float(oy));
			vec2 c = mod(baseCell + cellOff, 4096.0);
			float j2 = geoHash31(vec3(c, seedOff + 31.3));
			if (j2 < 0.38)
				continue;

			vec2 jFov = vec2(geoHash31(vec3(c, seedOff + 59.1)), geoHash31(vec3(c, seedOff + 83.9)));
			vec2 fovPhase = fract(fovXY * 2.15 + jFov) - 0.5;
			float fovCatch = exp(-dot(fovPhase, fovPhase) * 32.0);
			if (fovCatch <= 0.01)
				continue;

			vec2 j = vec2(geoHash31(vec3(c, seedOff)), geoHash31(vec3(c, seedOff + 13.7)));
			vec2 tilt = (j - 0.5) * 1.45;
			vec3 crystN = normalize(snowN + (lTan * tilt.x + lBitan * tilt.y) * 0.85);
			float align = max(dot(crystN, H), 0.0);
			float heroFlash = pow(align, 96.0) * fovCatch;
			if (heroFlash <= 0.005)
				continue;

			vec2 cPos = cellOff + (0.24 + 0.52 * j);
			vec2 dp = fracSp - cPos;
			vec2 pxVec = vec2(dpdy.y * dp.x - dpdy.x * dp.y, -dpdx.y * dp.x + dpdx.x * dp.y) * invDet;
			float rPx = length(pxVec);
			if (rPx > 10.0)
				continue;

			float core = exp(-rPx * rPx * 3.6) * 32.0 + exp(-rPx * 1.15) * 2.1;

			float spikeGate = smoothstep(0.06, 0.55, heroFlash);
			float rayLen = mix(0.85, 0.32, smoothstep(0.08, 0.70, heroFlash));
			vec2 p1 = vec2(pxVec.x * 0.9239 - pxVec.y * 0.3827, pxVec.x * 0.3827 + pxVec.y * 0.9239);
			float spike1 = exp(-abs(p1.y) * 4.8) * exp(-abs(p1.x) * rayLen);
			float spike2 = exp(-abs(p1.x) * 4.8) * exp(-abs(p1.y) * rayLen);
			vec2 p2 = vec2(p1.x * 0.7071 - p1.y * 0.7071, p1.x * 0.7071 + p1.y * 0.7071);
			float spike3 = exp(-abs(p2.y) * 5.2) * exp(-abs(p2.x) * (rayLen * 1.55)) * 0.55;
			float spike4 = exp(-abs(p2.x) * 5.2) * exp(-abs(p2.y) * (rayLen * 1.55)) * 0.55;
			float spikes = (spike1 + spike2 + spike3 + spike4) * 7.5 * spikeGate;

			float facetLit = max(dot(crystN, L), 0.14);
			vec3 fringeTint = mix(vec3(1.0), mix(vec3(0.92, 0.97, 1.08), vec3(1.08, 0.98, 0.88), j.x), smoothstep(0.6, 3.0, rPx));
			accum += fringeTint * (core + spikes) * heroFlash * facetLit;
		}
	}

	return accum * aliasFade * distFade;
}

#ifdef TERRAIN_WITH_WATER
void sampleOceanPlane(vec2 uv, vec2 duvdx, vec2 duvdy, float wt, float nearBlend, int waterQual, out vec2 nXY, out float texH, out float foamField)
{
	nXY = vec2(0.0);
	texH = 0.5;
	foamField = 0.0;

	if (waterQual == 1) {
		float s2 = 16.0 / 256.0;
		vec4 c2 = textureGrad(oceanTexB, fract(uv * s2) + fract(vec2(-wt * 0.048, wt * 0.034)), duvdx * s2, duvdy * s2);
		nXY = (c2.rg * 2.0 - 1.0) * 0.58;
		texH = c2.b;
		foamField = c2.a * 0.65;
	} else if (waterQual == 2) {
		float s1 = 4.0 / 256.0;
		float s2 = 16.0 / 256.0;
		vec4 c1 = textureGrad(oceanTexA, fract(uv * s1) + fract(vec2(wt * 0.022, wt * 0.013)), duvdx * s1, duvdy * s1);
		vec4 c2 = textureGrad(oceanTexB, fract(uv * s2) + fract(vec2(-wt * 0.048, wt * 0.034)), duvdx * s2, duvdy * s2);
		vec2 n1 = c1.rg * 2.0 - 1.0;
		vec2 n2 = c2.rg * 2.0 - 1.0;
		nXY = n1 * 0.50 + n2 * 0.42;
		texH = c1.b * 0.55 + c2.b * 0.45;
		foamField = (max(c1.a * 0.85, c2.a * 0.95) * 0.72 + c2.a * 0.45) * (0.55 + 0.70 * c1.b);
	} else {
		float s0 = 1.0 / 256.0;
		float s1 = 4.0 / 256.0;
		float s2 = 16.0 / 256.0;
		float s3 = 64.0 / 256.0;
		vec4 c0 = textureGrad(oceanTexA, fract(uv.yx * s0) + fract(vec2(wt * 0.008, -wt * 0.006)), duvdx.yx * s0, duvdy.yx * s0);
		vec4 c1 = textureGrad(oceanTexA, fract(uv * s1) + fract(vec2(wt * 0.022, wt * 0.013)), duvdx * s1, duvdy * s1);
		vec4 c2 = textureGrad(oceanTexB, fract(uv * s2) + fract(vec2(-wt * 0.048, wt * 0.034)), duvdx * s2, duvdy * s2);
		vec4 c3 = textureGrad(oceanTexB, fract(uv.yx * s3) + fract(vec2(wt * 0.095, -wt * 0.072)), duvdx.yx * s3, duvdy.yx * s3);
		vec2 n0 = c0.gr * 2.0 - 1.0;
		vec2 n1 = c1.rg * 2.0 - 1.0;
		vec2 n2 = c2.rg * 2.0 - 1.0;
		vec2 n3 = c3.gr * 2.0 - 1.0;
		nXY = n0 * 0.16 + n1 * 0.38 + n2 * 0.32 + n3 * (0.24 * nearBlend);
		texH = c0.b * 0.18 + c1.b * 0.42 + c2.b * 0.28 + mix(c2.b, c3.b, nearBlend) * 0.12;
		float texFoam = max(c1.a * 0.85, c2.a * 0.95) * 0.70 + (c2.a * 0.55 + c3.a * 0.45 * nearBlend) * 0.55;
		foamField = texFoam * (0.45 + 0.85 * c0.b);
	}
}
#endif

void main(void)
{
	bool enhanced = (enhancedGraphics >= 0.5);
	vec4 detailMul = vec4(1.0);
	if (!enhanced) {
		vec4 hidetail = texture(texture0, texCoord0 * detailScaleHi);
		vec4 lodetail = texture(texture1, texCoord0 * detailScaleLo);

		// calculate the detail texture contribution from hi and lo textures
		float hiloMix = exp(-0.004 * dist);
		float detailMix = exp(-0.001 * dist);
		vec4 detailVal = mix(lodetail, hidetail, hiloMix);
		detailMul = mix(vec4(1.0), detailVal, detailMix);
	}

	vec3 eyeposScaled = varyingEyepos * geosphereInvRadius;
	vec3 eyenorm = normalize(varyingEyepos);
	vec3 tnorm = normalize(varyingNormal);
	vec4 diff = vec4(0.0);

	float surfaceDist = dist * geosphereInvRadius;
	float scanOverlayLat = 0.0;
	float scanOverlayLon = 0.0;
	float scanOverlayFootprint = 0.0;
	float scanOverlayContour = 0.0;

#ifdef TERRAIN_WITH_WATER
	float specularReflection=0.0;
#endif

#if (NUM_LIGHTS > 0)
	vec3 V = normalize(eyeposScaled - geosphereCenter);

	// Enhanced Graphics: multi-scale geological contrast, tri-planar PBR multi-splat (cliff strata / scree / regolith),
	// animated ocean waves/surf, icy/mineral speculars, and sunlit limb glow
	vec3 surfNorm = tnorm;
	float macroGrad = 0.5;
	float microDetail = 0.5;
	float iceMask = 0.0;
	int iceQual = int(IceParams.w + 0.5);
	float snowMask = 0.0;
	float clearIceMask = 0.0;
	float snowCover = 0.0;
	float frostEdge = 0.0;
	float crackSurf = 0.0;
	vec2 iceTopTexN = vec2(0.0);
	vec2 snowTexN = vec2(0.0);
	float iceDriftMask = 0.5;
	float icePlateTone = 0.5;
	float snowFieldNoise = 0.0;
	float strataWave = 0.0;
	vec3 lTan = vec3(1.0, 0.0, 0.0);
	vec3 lBitan = vec3(0.0, 1.0, 0.0);
	vec3 triW = vec3(0.0, 1.0, 0.0);
	vec3 iceTopNorm = tnorm;
	vec3 iceInnerNorm = tnorm;
	vec3 snowNorm = tnorm;
	vec3 subsurfaceCrackLinear = vec3(0.0);
	float crackDensity = 0.0;
	float iceFresnelTop = 0.0;
	float iceTransmit = 0.0;
	float iceBlend = 0.0;
	vec3 iceFinal = vec3(0.0);
	vec3 worldM = vec3(0.0);
	vec3 worldMacroM = vec3(0.0);
	float waterMask = 0.0;
	float surfFoam = 0.0;
	float waterTurb = 0.5;
	float cliffMask = 0.0;
	float screeMask = 0.0;
	float triAlbedoMod = 1.0;
	vec3 triTint = vec3(1.0);
	float matRoughness = 0.85;
	vec3 enhancedSpec = vec3(0.0);
	float maxSunLit = 0.0;
	float lavaMask = 0.0;
	float charredRim = 0.0;
	vec3 lavaGlow = vec3(0.0);
	float perturbedDistM = vShoreDistM;
	bool pureDeepOcean = false;
	float slopeTaper = 1.0;
	float dampFactor = 0.0;
	float triMid = 0.0;
	float triClose = 0.0;
	float triMicro = 0.0;
	float triFine = 0.0;
	float texCavity = 0.65;
	float texMidB = 0.5;
	float orbContrastDelta = 0.0;
	bool hasDem = (DemParams.x > 0.5);
	vec2 demSlope = vec2(0.0);
	float demRim = 0.0;
	float demElev = 0.0;
	float demNormFade = 0.0;
	vec3 eastObjDem = vec3(1.0, 0.0, 0.0);
	vec3 northObjDem = vec3(0.0, 1.0, 0.0);
	float pixCellMod = 1.0;
	float pixGridTint = 0.0;
	bool isPixelated = false;

	float metersPerViewUnit = geosphereRadius * geosphereInvRadius;
	float distMeters = dist * metersPerViewUnit;
	float macroFade = exp(-0.000018 * distMeters);
	float waveBlend = exp(-0.000035 * distMeters);
	float midFade = exp(-0.00008 * distMeters);
	float closeFade = exp(-0.00045 * distMeters);
	float microFade = exp(-0.0022 * distMeters);
	float fineFade = exp(-0.012 * distMeters);

	if (enhanced) {
		vec3 sDir = normalize(objNormal);

		// Seamless world-locked tri-planar coordinates (exact modulo 4096m / 131072m across all GeoPatch boundaries)
		worldM = patchLocalPos * geosphereRadius + PatchTileOffset;
		worldMacroM = patchLocalPos * geosphereRadius + PatchMacroOffset;
		vec3 dWdx = dFdx(worldM);
		vec3 dWdy = dFdy(worldM);
		float pxMeters = max(max(length(dWdx), length(dWdy)), distMeters * 0.0012);
		vec3 pSphereRaw = normalize(vec3(
			dot(V, varyingObjX),
			dot(V, varyingObjY),
			dot(V, varyingObjZ)));
		float pSphereFootprint = length(fwidth(pSphereRaw));
		scanOverlayFootprint = pSphereFootprint;
		vec3 dSdx = dFdx(pSphereRaw);
		vec3 dSdy = dFdy(pSphereRaw);
		float pixSteps = 0.0;
		vec3 pSphere = pSphereRaw;
		float uPix = 0.0;
		float vPix = 0.0;
		if (DemScanParams.x > 0.5 || DemScanParams.z > 0.5 || AtmoScanParams.z > 0.5) {
			vec3 rawFlat = cross(dFdx(varyingEyepos), dFdy(varyingEyepos));
			float flatLen = length(rawFlat);
			float fragLatNorm = asin(clamp(pSphereRaw.y, -1.0, 1.0)) * 0.63661977;
			scanOverlayLat = fragLatNorm;
			scanOverlayLon = atan(pSphereRaw.x, pSphereRaw.z);
			float scanPixSteps = (DemScanParams.x > 0.5) ? DemScanParams.x : 0.0;
			float scanLat = DemScanParams.y;
			float scanActive = DemScanParams.z;
			isPixelated = (scanPixSteps > 0.5) && ((scanActive < 0.5) || (fragLatNorm <= scanLat));
			pixSteps = isPixelated ? scanPixSteps : 0.0;
			if (pixSteps > 0.5) {
				float uRaw = (atan(pSphereRaw.x, pSphereRaw.z) + 3.14159265) / 6.28318530;
				float vRaw = (-asin(clamp(pSphereRaw.y, -1.0, 1.0)) + 1.57079632) / 3.14159265;
				uPix = (floor(uRaw * (2.0 * pixSteps)) + 0.5) / (2.0 * pixSteps);
				vPix = (floor(vRaw * pixSteps) + 0.5) / pixSteps;
				float lonPix = uPix * 6.28318530 - 3.14159265;
				float latPix = 1.57079632 - vPix * 3.14159265;
				float cLatPix = cos(latPix);
				pSphere = vec3(cLatPix * sin(lonPix), sin(latPix), cLatPix * cos(lonPix));
				tnorm = normalize(varyingObjX * pSphere.x + varyingObjY * pSphere.y + varyingObjZ * pSphere.z);
				if (flatLen > 1e-9) {
					vec3 flatN = rawFlat / flatLen;
					if (dot(flatN, tnorm) < 0.0) flatN = -flatN;
					float facetW = (pixSteps < 36.0) ? 0.85 : ((pixSteps < 80.0) ? 0.50 : 0.22);
					tnorm = normalize(mix(tnorm, flatN, facetW));
				}
				vec2 cellId = floor(vec2(uRaw * (2.0 * pixSteps), vRaw * pixSteps));
				float cellRnd = geoHash31(vec3(cellId, pixSteps));
				float stepWeight = clamp(1.0 - (pixSteps - 10.0) / 180.0, 0.22, 1.0);
				pixCellMod = 1.0 + (cellRnd - 0.5) * 0.16 * stepWeight;
				vec2 cellFrac = fract(vec2(uRaw * (2.0 * pixSteps), vRaw * pixSteps));
				float edgeD = min(min(cellFrac.x, 1.0 - cellFrac.x), min(cellFrac.y, 1.0 - cellFrac.y));
				pixGridTint = (1.0 - smoothstep(0.0, 0.085, edgeD)) * 0.22 * stepWeight;
			}
		}
		vec3 aDir = sDir * sDir;
		triW = aDir * aDir;
		triW /= max(triW.x + triW.y + triW.z, 1e-5);

#ifdef TERRAIN_WITH_WATER
		float shoreDerivM = fwidth(vShoreDistM);
		float shoreMarginM = mix(45.0, min(max(45.0, shoreDerivM * 2.0), 2500.0), smoothstep(15000.0, 80000.0, distMeters));
		pureDeepOcean = (vShoreDistM < -shoreMarginM);
		if (pureDeepOcean) {
			waterMask = 1.0;
		}
#endif

		float bumpMeters = 0.0;
		vec2 texLandN = vec2(0.0);

		// Skip expensive 3D FBM & tri-planar land lookups on pure open-ocean pixels
		if (!pureDeepOcean) {
			if (hasDem && (pixSteps > 0.5 || distMeters > 3400.0)) {
				float cosLatDem = max(sqrt(max(1.0 - pSphere.y * pSphere.y, 0.0)), 0.04);
				eastObjDem = normalize(vec3(pSphere.z, 0.0, -pSphere.x + 1e-6));
				northObjDem = cross(pSphere, eastObjDem);
				vec4 demSmp;
				if (pixSteps > 0.5) {
					float pixLod = max(0.0, log2(max(DemScanParams.w, 64.0) / max(pixSteps, 8.0)));
					demSmp = textureLod(demDetailTex, vec2(uPix, clamp(vPix, 0.001, 0.999)), pixLod);
					demNormFade = smoothstep(0.03, 0.14, cosLatDem);
				} else {
					float uDem = (atan(pSphere.x, pSphere.z) + 3.14159265) / 6.28318530;
					float vDem = (-asin(clamp(pSphere.y, -1.0, 1.0)) + 1.57079632) / 3.14159265;
					vec2 dDemDx = vec2(dot(dSdx, eastObjDem) / (6.28318530 * cosLatDem), -dot(dSdx, northObjDem) / 3.14159265);
					vec2 dDemDy = vec2(dot(dSdy, eastObjDem) / (6.28318530 * cosLatDem), -dot(dSdy, northObjDem) / 3.14159265);
					demSmp = textureGrad(demDetailTex, vec2(uDem, clamp(vDem, 0.001, 0.999)), dDemDx, dDemDy);
					float demTexelRad = max(DemParams.w, 0.002);
					float demTexelFade = smoothstep(demTexelRad * 0.015, demTexelRad * 0.14, pSphereFootprint);
					demNormFade = smoothstep(3500.0, 28000.0, distMeters) * smoothstep(0.03, 0.14, cosLatDem) * demTexelFade;
				}
				demSlope = (demSmp.rg * 2.0 - 1.0) * DemParams.y * demNormFade;
				demRim = (demSmp.a - 0.5) * 2.0 * demNormFade;
				demElev = (demSmp.b - 0.5) * 2.0 * demNormFade * clamp(DemParams.y / 0.78, 0.0, 1.0);
				scanOverlayContour = clamp(length(demSlope) * 1.4 + abs(demRim) * 0.6, 0.0, 1.0);
			}

			macroGrad = hasDem ? 0.5 : geoFbm3D(pSphere * 9.0);
			microDetail = hasDem ? 0.5 : geoFbm3D(pSphere * 36.0 + vec3(macroGrad * 1.4));

			float orbBumpLocal = 0.0;
			float orbitalWeight = (hasDem || isPixelated) ? 0.0 : smoothstep(45000.0, 140000.0, distMeters);
			if (orbitalWeight > 0.005) {
				float wOrb90 = (1.0 - smoothstep(0.06, 0.16, pSphereFootprint * 90.0)) * orbitalWeight;
				float o90 = (wOrb90 > 0.005) ? (geoFbm3D(pSphere * 90.0 + vec3(macroGrad * 0.7)) * 2.0 - 1.0) : 0.0;
				float wOrb280 = (1.0 - smoothstep(0.12, 0.30, pSphereFootprint * 280.0)) * orbitalWeight;
				float o280 = (wOrb280 > 0.005) ? (geoNoise3D(pSphere * 280.0 + vec3(o90 * 0.85)) * 2.0 - 1.0) : 0.0;
				orbContrastDelta = o90 * 0.08 * wOrb90 + o280 * 0.06 * wOrb280;
				orbBumpLocal = o90 * 140.0 * wOrb90 + o280 * 50.0 * wOrb280;
			}

			// Distance-gated 4-scale 3D periodic cubic geological detail (tiered by TerrainQuality & screen footprint)
			int terrQual = int(TerrainQuality + 0.5);
			float triMacro = (!isPixelated && macroFade > 0.015) ? (geoPeriodicNoise3D(worldM * (6.0 / 4096.0), 6.0) * 2.0 - 1.0) : 0.0;
			if (!isPixelated && midFade > 0.025)
				triMid = geoPeriodicNoise3D(worldM * (25.0 / 4096.0) + vec3(triMacro * 0.65), 25.0) * 2.0 - 1.0;
			if (!isPixelated && terrQual >= 2 && closeFade > 0.04 && pxMeters < 6.5)
				triClose = geoPeriodicNoise3D(worldM * (146.0 / 4096.0) + vec3(triMid * 0.65), 146.0) * 2.0 - 1.0;
			if (!isPixelated && terrQual >= 3 && microFade > 0.06 && pxMeters < 1.35)
				triMicro = geoPeriodicNoise3D(worldM * (744.0 / 4096.0) + vec3(triClose * 0.75), 744.0) * 2.0 - 1.0;

			// Physical surface slope relative to radial planet up-vector (0 = flat plain, 1 = vertical cliff)
			float slope = 1.0 - clamp(dot(tnorm, V), 0.0, 1.0);
#ifdef TERRAIN_WITH_WATER
			slopeTaper = 1.0 - smoothstep(0.06, 0.24, slope);
			if (vShoreDistM < 65.0) {
				float shoreMacroM = (geoPeriodicNoise3D(worldM * (13.0 / 4096.0), 13.0) - 0.5) * 18.0;
				float shoreMidM = (geoPeriodicNoise3D(worldM * (48.0 / 4096.0) + vec3(11.3, 5.7, 3.1), 48.0) - 0.5) * 4.2;
				float shoreRangeFade = exp(-abs(vShoreDistM) * 0.025);
				perturbedDistM = vShoreDistM + (shoreMacroM * macroFade + shoreMidM * midFade) * slopeTaper * shoreRangeFade;
			}
			float aaWidth = max(max(fwidth(perturbedDistM), shoreDerivM) * 1.25, 0.32);
			waterMask = 1.0 - smoothstep(-aaWidth, aaWidth, perturbedDistM);
			dampFactor = smoothstep(3.0, -0.25, perturbedDistM) * slopeTaper;
#endif
			if (hasDem) {
				float demLandMask = 1.0 - waterMask;
#ifdef TERRAIN_WITH_WATER
				demLandMask *= smoothstep(0.0, 350.0, vShoreDistM);
#endif
				demNormFade *= demLandMask;
				demSlope *= demLandMask;
				demRim *= demLandMask;
				demElev *= demLandMask;
			}
			cliffMask = smoothstep(0.10, 0.34, slope) * (1.0 - waterMask);
			screeMask = smoothstep(0.03, 0.14, slope) * (1.0 - cliffMask) * (1.0 - waterMask);

			// Detect icy / snowy terrain from vertex albedo (gated by IceParams.x so hot/dry rocks stay matte)
			float iceSupport = (iceQual > 0) ? clamp(IceParams.x, 0.0, 1.0) : 0.0;
			float iceWorldBias = clamp(IceParams.y, 0.0, 1.0);
			float snowBias = clamp(IceParams.z, 0.0, 1.0);
			if (iceSupport > 0.001) {
				float cMax = max(max(vertexColor.r, vertexColor.g), vertexColor.b);
				float cMin = min(min(vertexColor.r, vertexColor.g), vertexColor.b);
				float sat = (cMax > 0.001) ? (cMax - cMin) / cMax : 0.0;
				float lum = dot(vertexColor.rgb, vec3(0.2126, 0.7152, 0.0722));
				float coolBias = clamp((vertexColor.b - vertexColor.r) * 2.5 + 0.5, 0.0, 1.0);
				float lumLo = mix(0.46, 0.28, iceWorldBias);
				float lumHi = mix(0.76, 0.62, iceWorldBias);
				float satHi = mix(0.36, 0.48, iceWorldBias);
				iceMask = smoothstep(lumLo, lumHi, lum) * (1.0 - smoothstep(0.16, satHi, sat)) * (0.80 + 0.20 * coolBias) * iceSupport * (1.0 - waterMask);
			}

			// Organic non-periodic 3D mineral variation (no repeating contour stripes on mountains)
			float strata = clamp(0.5 + triMacro * 0.25 + triMid * 0.25 + (macroGrad - 0.5) * 0.35, 0.0, 1.0);
			float rockRidge = 1.0 - abs(triClose) * 1.4;
			float microRidge = 1.0 - abs(triMicro) * 1.3;
			float rockBias = clamp(cliffMask + screeMask * 0.65, 0.0, 1.0);

			const vec4 kDefaultTriTex = vec4(0.5, 0.5, 0.5, 0.65);
			vec4 texMacro = kDefaultTriTex;
			vec4 texMid = kDefaultTriTex;
			vec4 texNear = kDefaultTriTex;
			bool doRock = (rockBias > 0.22);
			bool doRegolith = (iceMask < 0.95) && (rockBias < 0.78);
			float macroTexW = midFade * (1.0 - smoothstep(12.0, 22.0, pxMeters));
			float midTexW = closeFade * (1.0 - smoothstep(2.0, 4.0, pxMeters));
			float nearTexW = microFade * (1.0 - smoothstep(0.45, 0.90, pxMeters));
			if (!isPixelated && iceMask < 0.95 && terrQual >= 3 && macroTexW > 0.02) {
				texMacro = (rockBias >= 0.5)
					? sampleDomAxisNoTile(terrainCliffTex, worldM, dWdx, dWdy, triW, 1.0 / 64.0, 64.0)
					: sampleDomAxisNoTile(terrainRegolithTex, worldM, dWdx, dWdy, triW, 1.0 / 64.0, 64.0);
			}
			if (!isPixelated && iceMask < 0.95 && midTexW > 0.02) {
				if (doRegolith && doRock && distMeters < 900.0) {
					vec4 regMid = (terrQual >= 3)
						? sampleTriPlanarNoTile(terrainRegolithTex, worldM, dWdx, dWdy, triW, 1.0 / 16.0, 256.0)
						: sampleDomAxisNoTile(terrainRegolithTex, worldM, dWdx, dWdy, triW, 1.0 / 16.0, 256.0);
					vec4 cliffMid = (terrQual >= 3)
						? sampleTriPlanarNoTile(terrainCliffTex, worldM, dWdx, dWdy, triW, 1.0 / 16.0, 256.0)
						: sampleDomAxisNoTile(terrainCliffTex, worldM, dWdx, dWdy, triW, 1.0 / 16.0, 256.0);
					texMid = mix(regMid, cliffMid, rockBias);
				} else if (rockBias >= 0.5) {
					texMid = (terrQual >= 3 && distMeters < 900.0)
						? sampleTriPlanarNoTile(terrainCliffTex, worldM, dWdx, dWdy, triW, 1.0 / 16.0, 256.0)
						: sampleDomAxisNoTile(terrainCliffTex, worldM, dWdx, dWdy, triW, 1.0 / 16.0, 256.0);
				} else {
					texMid = (terrQual >= 3 && distMeters < 900.0)
						? sampleTriPlanarNoTile(terrainRegolithTex, worldM, dWdx, dWdy, triW, 1.0 / 16.0, 256.0)
						: sampleDomAxisNoTile(terrainRegolithTex, worldM, dWdx, dWdy, triW, 1.0 / 16.0, 256.0);
				}
			}
			if (!isPixelated && iceMask < 0.95 && terrQual >= 2 && nearTexW > 0.02) {
				texNear = (rockBias >= 0.5)
					? sampleDomAxisNoTile(terrainCliffTex, worldM, dWdx, dWdy, triW, 1.0 / 4.0, 1024.0)
					: sampleDomAxisNoTile(terrainRegolithTex, worldM, dWdx, dWdy, triW, 1.0 / 4.0, 1024.0);
			}
			if (!isPixelated && terrQual >= 4 && fineFade > 0.030)
				triFine = (texNear.b - 0.5) * 1.8;
			texMidB = texMid.b;
			texLandN = (texMacro.rg * 2.0 - 1.0) * 0.22 * macroTexW
				+ (texMid.rg * 2.0 - 1.0) * 0.72 * midTexW
				+ (texNear.rg * 2.0 - 1.0) * 0.85 * nearTexW;
			float texDetail = (texMacro.b - 0.5) * 0.30 * macroTexW
				+ (texMid.b - 0.5) * 0.78 * midTexW
				+ (texNear.b - 0.5) * 0.65 * nearTexW;
			texCavity = mix(0.65, mix(mix(texMacro.a, texMid.a, midTexW * 0.65), texNear.a, nearTexW * 0.55), max(macroTexW, midTexW));

			bumpMeters = (triMacro * 12.0 * macroFade + triMid * 3.6 * midFade + triClose * 1.10 * closeFade + triMicro * 0.32 * microFade + triFine * 0.09 * fineFade) *
				(0.82 + 0.55 * screeMask + 0.85 * cliffMask) +
				(rockRidge * 0.55 * closeFade + microRidge * 0.18 * microFade) * rockBias +
				(strata - 0.5) * 0.9 * cliffMask * midFade;

			if (orbBumpLocal != 0.0) {
				float orbCoastFade = 1.0 - waterMask;
#ifdef TERRAIN_WITH_WATER
				orbCoastFade *= smoothstep(0.0, 250.0, vShoreDistM);
#endif
				float orbReliefGain = (0.28 + 0.72 * smoothstep(0.004, 0.085, slope)) * orbCoastFade * (1.0 - iceMask * 0.65);
				bumpMeters += orbBumpLocal * orbReliefGain;
			}

			float detailSigned = triMacro * 0.12 * macroFade + triMid * 0.15 * midFade + triClose * 0.16 * closeFade +
				triMicro * 0.11 * microFade + triFine * 0.08 * fineFade * (1.0 - rockBias * 0.35) +
				texDetail +
				(rockRidge * 0.09 * closeFade + microRidge * 0.07 * microFade) * rockBias;
			float cliffStrataDelta = (strata - 0.5) * 0.18 * cliffMask * midFade;
			float creviceAO = mix(1.0, 0.84, smoothstep(0.10, 0.85, -triMid) * midFade) * mix(0.70, 1.12, texCavity);
			triAlbedoMod = clamp((1.0 + detailSigned + cliffStrataDelta) * creviceAO, 0.38, 1.62);

			// Expose slightly cooler/darker fractured bedrock on steep canyon & crater walls
			vec3 cliffBedrockTint = mix(vec3(0.68, 0.69, 0.74), vec3(1.02, 0.92, 0.82), strata);
			vec3 hollowSoilTint = mix(vec3(0.88, 0.86, 0.78), vec3(1.08, 1.02, 0.92), clamp(triClose * 0.5 + 0.5, 0.0, 1.0));
			triTint = mix(hollowSoilTint, cliffBedrockTint, clamp(cliffMask * 0.88 + screeMask * 0.48, 0.0, 1.0) * midFade);

			// 1D tilted stratigraphic column lookup (zero extra GPU 3D FBM loops)
			if (StrataParams.w > 0.5 && iceMask < 0.92 && (cliffMask + screeMask * 0.45) > 0.02) {
				float uStrata = vStrataCoordM * StrataParams.x + triMacro * 0.16 + triMid * 0.06;
				vec4 strataSmp = textureGrad(strataLutTex, vec2(uStrata, 0.5), vec2(dFdx(uStrata), 0.0), vec2(dFdy(uStrata), 0.0));
				vec3 strataTint = strataSmp.rgb * (255.0 / 128.0);
				float bedHardness = strataSmp.a;
				float strataWeight = clamp(cliffMask * 0.92 + screeMask * 0.30, 0.0, 1.0) * (1.0 - iceMask * 0.85) * StrataParams.y * midFade;
				triTint = mix(triTint, triTint * strataTint, strataWeight);
				bumpMeters += (bedHardness - 0.5) * StrataParams.z * cliffMask * StrataParams.y * midFade;
			}

			// Geological provenance weathering modulation (talusScree, impactEjecta, fluvialSilt, volcanicAlt)
			float provTalus = clamp(vGeoProv.x, 0.0, 1.0);
			float provEjecta = clamp(vGeoProv.y, 0.0, 1.0);
			float provSilt = clamp(vGeoProv.z, 0.0, 1.0);
			float provVolc = clamp(vGeoProv.w, 0.0, 1.0);
			if (provTalus > 0.01) {
				bumpMeters += (triClose * 0.45 * closeFade + triMicro * 0.16 * microFade) * provTalus * (1.0 - waterMask);
				triTint = mix(triTint, cliffBedrockTint, provTalus * 0.35 * midFade);
			}
			if (provEjecta > 0.01) {
				triAlbedoMod = clamp(triAlbedoMod * (1.0 + 0.24 * provEjecta * (0.65 + 0.35 * triMid)), 0.38, 1.75);
				bumpMeters += triMicro * 0.14 * microFade * provEjecta;
			}
			if (provSilt > 0.01) {
				float siltFlat = provSilt * (1.0 - cliffMask) * (1.0 - waterMask);
				bumpMeters *= (1.0 - 0.52 * siltFlat);
				triTint = mix(triTint, vec3(0.76, 0.72, 0.64), siltFlat * 0.40 * midFade);
			}
			if (provVolc > 0.01) {
				vec3 basaltTint = vec3(0.72, 0.71, 0.74);
				vec3 sulfurTint = vec3(1.16, 1.06, 0.68);
				vec3 volcTint = mix(basaltTint, sulfurTint, smoothstep(0.55, 0.95, provVolc));
				triTint = mix(triTint, triTint * volcTint, provVolc * 0.55 * midFade);
			}

			if (iceMask > 0.015) {
				const vec4 kDefaultIceTex = vec4(0.5, 0.5, 1.0, 0.5);
				vec4 iceTexRegional = (iceQual >= 2 && macroFade > 0.001)
					? sampleDomAxisNoTile(terrainIceTex, worldMacroM, dWdx, dWdy, triW, 1.0 / 512.0, 256.0)
					: kDefaultIceTex;
				vec4 iceTexMacro = (iceQual >= 3 && midFade > 0.001)
					? sampleTriPlanarNoTile(terrainIceTex, worldM, dWdx, dWdy, triW, 1.0 / 64.0, 64.0)
					: kDefaultIceTex;
				vec4 iceTexMid = kDefaultIceTex;
				if (closeFade > 0.001) {
					if (iceQual == 1) {
						vec2 mUV = (triW.x >= triW.y && triW.x >= triW.z) ? worldM.yz : ((triW.y >= triW.z) ? worldM.xz : worldM.xy);
						vec2 mDx = (triW.x >= triW.y && triW.x >= triW.z) ? dWdx.yz : ((triW.y >= triW.z) ? dWdx.xz : dWdx.xy);
						vec2 mDy = (triW.x >= triW.y && triW.x >= triW.z) ? dWdy.yz : ((triW.y >= triW.z) ? dWdy.xz : dWdy.xy);
						iceTexMid = sampleTexNoTile(terrainIceTex, mUV * (1.0 / 16.0), mDx * (1.0 / 16.0), mDy * (1.0 / 16.0), 256.0);
					} else {
						iceTexMid = sampleTriPlanarNoTile(terrainIceTex, worldM, dWdx, dWdy, triW, 1.0 / 16.0, 256.0);
					}
				}
				vec4 iceTexNear = (iceQual >= 2 && microFade > 0.001)
					? sampleTriPlanarNoTile(terrainIceTex, worldM, dWdx, dWdy, triW, 1.0 / 4.0, 1024.0)
					: kDefaultIceTex;

				icePlateTone = iceTexMid.a;
				iceDriftMask = clamp(
					0.5 + (iceTexRegional.a - 0.5) * 0.28 * macroFade + (iceTexMacro.a - 0.5) * 0.45 * midFade + (iceTexMid.a - 0.5) * 0.55 * closeFade + (iceTexNear.a - 0.5) * 0.25 * microFade,
					0.0, 1.0);
				float cMacro = (1.0 - smoothstep(0.02, 0.14, iceTexMacro.b)) * midFade;
				float cMid = (1.0 - smoothstep(0.02, 0.11, iceTexMid.b)) * closeFade;
				float cNear = (1.0 - smoothstep(0.015, 0.08, iceTexNear.b)) * microFade;
				crackSurf = clamp(cMacro * 0.25 + cMid * 0.72 + cNear * 0.55, 0.0, 1.0);

				// Geological & texture-driven snow distribution (no mid-zoom scalar value-noise blobs)
				float snowOrb = evalOrganicSnowOrb(pSphere, pSphereFootprint);
				float wS37 = (midFade > 0.001) ? (1.0 - smoothstep(14.0, 42.0, pxMeters)) * midFade : 0.0;
				float wS113 = (midFade > 0.001) ? (1.0 - smoothstep(5.0, 15.0, pxMeters)) * midFade : 0.0;
				float wSFine = (iceQual >= 2 && closeFade > 0.001) ? (1.0 - smoothstep(1.8, 5.5, pxMeters)) * closeFade : 0.0;
				float wSPowder = (iceQual >= 3 && microFade > 0.001) ? (1.0 - smoothstep(0.6, 2.0, pxMeters)) * microFade : 0.0;

				vec3 detailAng = worldM * (6.28318530 / 4096.0);
				vec3 detailWarp = worldM + vec3(sin(detailAng.y * 7.0 + detailAng.z * 4.0), sin(detailAng.z * 7.0 + detailAng.x * 4.0), sin(detailAng.x * 7.0 + detailAng.y * 4.0)) * 110.0;

				float s37 = (wS37 > 0.005) ? geoPeriodicNoise3D(detailWarp * (37.0 / 4096.0), 37.0) : 0.5;
				float s113 = (wS113 > 0.005) ? geoPeriodicNoise3D(detailWarp * (113.0 / 4096.0), 113.0) : 0.5;
				float snowFine = (wSFine > 0.005)
					? (geoPeriodicNoise3D(detailWarp * (353.0 / 4096.0), 353.0) * 0.58 + geoPeriodicNoise3D(detailWarp * (1024.0 / 4096.0), 1024.0) * 0.42)
					: 0.5;
				float snowPowder = (wSPowder > 0.005)
					? (geoPeriodicNoise3D(detailWarp * (1024.0 / 4096.0), 1024.0) * 0.55 + geoPeriodicNoise3D(detailWarp * (2048.0 / 4096.0), 2048.0) * 0.45)
					: 0.5;
				strataWave = (snowFine - 0.5) * 0.35 * wSFine;

				snowFieldNoise = 0.5
					+ 0.10 * (snowOrb * 2.0 - 1.0)
					+ 0.14 * demElev
					+ (iceTexRegional.a - 0.5) * 0.24 * macroFade
					+ (iceTexMacro.a - 0.5) * 0.28 * midFade
					+ (iceTexMid.a - 0.5) * 0.24 * closeFade
					+ 0.09 * (s37 * 2.0 - 1.0) * wS37
					+ 0.07 * (s113 * 2.0 - 1.0) * wS113
					+ 0.10 * (snowFine * 2.0 - 1.0) * wSFine
					+ 0.08 * (snowPowder * 2.0 - 1.0) * wSPowder;
				float slopeShed = cliffMask * 0.32 + screeMask * 0.10;
				float snowThreshold = 1.0 - snowBias + slopeShed;
				float snowSoft = mix(0.32, 0.14, closeFade);
				snowCover = smoothstep(snowThreshold - snowSoft, snowThreshold + snowSoft, snowFieldNoise);
				frostEdge = smoothstep(snowThreshold - snowSoft - 0.12, snowThreshold - snowSoft * 0.35, snowFieldNoise) * (1.0 - snowCover);
				snowMask = iceMask * snowCover;
				clearIceMask = iceMask * (1.0 - snowCover);

				iceTopTexN = (iceTexRegional.rg * 2.0 - 1.0) * 0.12 * macroFade
					+ (iceTexMacro.rg * 2.0 - 1.0) * 0.26 * midFade
					+ (iceTexMid.rg * 2.0 - 1.0) * 0.48 * closeFade
					+ (iceTexNear.rg * 2.0 - 1.0) * 0.32 * microFade;
				snowTexN = (iceTexRegional.rg * 2.0 - 1.0) * 0.10 * macroFade
					+ (iceTexMacro.rg * 2.0 - 1.0) * 0.22 * midFade
					+ (iceTexMid.rg * 2.0 - 1.0) * 0.45 * closeFade
					+ (iceTexNear.rg * 2.0 - 1.0) * 0.65 * microFade;

				float iceBump = (iceDriftMask - 0.5) * (0.28 * snowCover + 0.04 * (1.0 - snowCover)) * closeFade;
				bumpMeters = mix(bumpMeters, iceBump, iceMask);
				texLandN = mix(texLandN, mix(iceTopTexN, snowTexN, snowCover), iceMask);
				triTint = mix(triTint, vec3(1.0), iceMask);
				triAlbedoMod = mix(triAlbedoMod, 1.0, iceMask * 0.85);
			}

#ifdef TERRAIN_WITH_LAVA
			if (waterMask < 0.5) {
				float rawLava = smoothstep(0.38, 0.72, vertexColor.r)
					* (1.0 - smoothstep(0.06, 0.18, vertexColor.g))
					* (1.0 - smoothstep(0.06, 0.18, vertexColor.b))
					* (1.0 - waterMask);
				if (rawLava > 0.01) {
					float lavaEdgeFade = exp(-0.00004 * distMeters);
					float lavaDetailFade = exp(-0.00012 * distMeters);
					float edgeN = (lavaEdgeFade > 0.02)
						? (geoFbm3D(worldM * 0.0085) * 0.58 + geoFbm3D(worldM * 0.036) * 0.42)
						: 0.5;
					float lavaZone = smoothstep(0.02, 0.36, rawLava) * (1.0 - smoothstep(0.64, 0.98, rawLava));
					float coastLava = triMid * 0.42 + triClose * 0.24 + (edgeN - 0.5) * 0.55;
					float lavaField = clamp(rawLava + coastLava * lavaZone * (0.45 + 0.55 * lavaEdgeFade), 0.0, 1.0);
					lavaMask = smoothstep(0.30, 0.46, lavaField);
					charredRim = smoothstep(0.10, 0.32, lavaField) * (1.0 - lavaMask) * smoothstep(0.02, 0.18, rawLava);

					if (lavaMask > 0.002 || charredRim > 0.002) {
						float interior = smoothstep(0.34, 0.78, lavaField);
						float orbBaseTemp = 0.25 + 0.30 * interior;
						if (lavaDetailFade < 0.98) {
							float orbPlates = geoFbm3D(sDir * 24.0 + vec3(macroGrad * 1.2));
							float orbRifts = geoFbm3D(sDir * 58.0 + vec3(orbPlates * 1.4));
							float orbFissures = pow(1.0 - abs(orbRifts * 2.0 - 1.0), 2.8) * 0.85
								+ pow(1.0 - abs(orbPlates * 2.0 - 1.0), 2.4) * 0.35;
							orbBaseTemp = clamp(orbFissures * (0.55 + 0.45 * interior) + interior * 0.28 - smoothstep(0.50, 0.82, orbPlates) * 0.38, 0.0, 0.95);
						}
						float detailedTemp = orbBaseTemp;
						float lavaFine = 0.5;
						if (lavaDetailFade > 0.02) {
							vec3 flowP = worldM * 0.016 + vec3(uTime * 0.020, 0.0, -uTime * 0.014);
							float warp = geoFbm3D(flowP * 0.65) * 1.5;
							float lavaCrust = geoFbm3D(flowP + vec3(warp, -warp * 0.7, warp * 0.5));
							lavaFine = geoFbm3D(worldM * 0.088 + vec3(uTime * 0.032, 0.0, -uTime * 0.024));
							float cracks = pow(1.0 - abs(lavaCrust * 2.0 - 1.0), 3.0) * 0.85 + pow(1.0 - abs(lavaFine * 2.0 - 1.0), 3.8) * 0.45;
							float pulse = 0.90 + 0.10 * sin(uTime * 0.65 + lavaCrust * 6.2831);
							detailedTemp = clamp((cracks * (0.80 + 0.45 * interior) + interior * 0.48 - smoothstep(0.54, 0.84, lavaCrust) * 0.44) * pulse, 0.0, 1.0);

							float plateBump = (smoothstep(0.35, 0.72, lavaCrust) * 1.4 - cracks * 0.8) * closeFade;
							bumpMeters = mix(bumpMeters, plateBump, lavaMask * 0.85 * lavaDetailFade);
						}
						float lavaTemp = mix(orbBaseTemp, detailedTemp, lavaDetailFade);

						vec3 fissureCol = mix(
							vec3(0.04, 0.03, 0.03),
							mix(vec3(0.95, 0.14, 0.01),
								mix(vec3(1.65, 0.58, 0.04), vec3(2.2, 1.45, 0.35), smoothstep(0.76, 1.0, lavaTemp)),
								smoothstep(0.46, 0.76, lavaTemp)),
							smoothstep(0.16, 0.46, lavaTemp)
						);
						vec3 rimBounce = vec3(0.75, 0.18, 0.02) * charredRim * (0.45 + 0.55 * lavaFine);
						float lavaDistAtten = 0.72 + 0.28 * exp(-0.000018 * distMeters);
						lavaGlow = (fissureCol * lavaMask + rimBounce) * lavaDistAtten;
#ifdef ATMOSPHERE
						float smokeFade = exp(-0.00014 * distMeters) * smoothstep(0.05, 0.35, lavaMask + charredRim * 0.6);
						if (smokeFade > 0.01) {
							vec3 smokeP = worldM * 0.022 + vec3(uTime * 0.065, uTime * 0.035, -uTime * 0.048);
							float sFbm = geoFbm3D(smokeP);
							float smokeDensity = smoothstep(0.42, 0.80, sFbm) * smokeFade * 0.48;
							vec3 smokeTint = mix(vec3(0.08, 0.075, 0.082), vec3(0.82, 0.28, 0.06), clamp(lavaTemp * 1.15, 0.0, 1.0));
							lavaGlow = mix(lavaGlow, smokeTint, smokeDensity);
						}
#endif
					}
				}
			}
#endif
		}

		vec3 waterSurfNorm = tnorm;
#ifdef TERRAIN_WITH_WATER
		if (waterMask > 0.01) {
			int waterQual = int(WaterParams.w + 0.5);
			if (waterQual > 0) {
				// Quality-tiered world-locked tri-planar FFT ocean waves (1=Medium 1-layer, 2=High 2-layer, 3=Very High 4-cascade)
				float wTurb = clamp(WaterParams.x, 0.30, 2.20);
				float wSpeed = clamp(WaterParams.y, 0.45, 2.20);
				float wCapScale = max(WaterParams.z, 0.0);
				float wt = uTime * wSpeed;

				float nearBlend = exp(-0.003 * distMeters);

				vec3 wavePerturb = vec3(0.0);
				float texH = 0.5;
				float foamField = 0.0;
				if (waveBlend > 0.005) {
					texH = 0.0;
					float wSum = 0.0;

					if (triW.x > 0.06) {
						vec2 pN;
						float pH, pFoam;
						sampleOceanPlane(worldM.yz, dWdx.yz, dWdy.yz, wt, nearBlend, waterQual, pN, pH, pFoam);
						wavePerturb += (varyingObjY * pN.x + varyingObjZ * pN.y) * triW.x;
						texH += pH * triW.x;
						foamField += pFoam * triW.x;
						wSum += triW.x;
					}
					if (triW.y > 0.06) {
						vec2 pN;
						float pH, pFoam;
						sampleOceanPlane(worldM.xz, dWdx.xz, dWdy.xz, wt, nearBlend, waterQual, pN, pH, pFoam);
						wavePerturb += (varyingObjX * pN.x + varyingObjZ * pN.y) * triW.y;
						texH += pH * triW.y;
						foamField += pFoam * triW.y;
						wSum += triW.y;
					}
					if (triW.z > 0.06) {
						vec2 pN;
						float pH, pFoam;
						sampleOceanPlane(worldM.xy, dWdx.xy, dWdy.xy, wt, nearBlend, waterQual, pN, pH, pFoam);
						wavePerturb += (varyingObjX * pN.x + varyingObjY * pN.y) * triW.z;
						texH += pH * triW.z;
						foamField += pFoam * triW.z;
						wSum += triW.z;
					}

					if (wSum > 0.0) {
						float invSum = 1.0 / wSum;
						wavePerturb *= invSum;
						texH *= invSum;
						foamField *= invSum;
					} else {
						texH = 0.5;
					}
				}

				if (!pureDeepOcean && vShoreDistM < 65.0) {
					perturbedDistM += (texH - 0.5) * 0.55 * midFade * slopeTaper;
					float aaSwash = max(fwidth(perturbedDistM) * 1.35, 0.32);
					waterMask = 1.0 - smoothstep(-aaSwash, aaSwash, perturbedDistM);
					dampFactor = smoothstep(3.0, -0.25, perturbedDistM) * slopeTaper;
				}

				float waterDepthM = max(-perturbedDistM, 0.0);
				float shallowWaveTaper = smoothstep(0.0, 0.50, waterDepthM);
				wavePerturb -= tnorm * dot(wavePerturb, tnorm);
				float normalStrength = (0.78 + 0.32 * nearBlend) * clamp(0.55 + 0.55 * wTurb, 0.35, 1.85) * waveBlend * shallowWaveTaper;
				waterSurfNorm = normalize(tnorm + wavePerturb * normalStrength);

				float wOrb24 = (waterQual >= 2 && waveBlend < 0.92) ? (1.0 - smoothstep(0.12, 0.30, pSphereFootprint * 24.0)) : 0.0;
				float wOrb68 = (waterQual >= 2 && waveBlend < 0.92) ? (1.0 - smoothstep(0.12, 0.30, pSphereFootprint * 68.0)) : 0.0;
				float wOrbital = 0.5;
				if (wOrb24 > 0.005 || wOrb68 > 0.005) {
					float p24 = (wOrb24 > 0.005) ? geoNoise3D(pSphere * 24.0 + vec3(uTime * 0.002, -uTime * 0.001, uTime * 0.001)) : 0.5;
					float p68 = (wOrb68 > 0.005) ? geoNoise3D(pSphere * 68.0 - vec3(uTime * 0.003, uTime * 0.002, -uTime * 0.002)) : 0.5;
					wOrbital = 0.5 + (p24 - 0.5) * 0.18 * wOrb24 + (p68 - 0.5) * 0.10 * wOrb68;
				}
				waterTurb = mix(wOrbital, clamp(0.5 + (texH - 0.5) * clamp(0.75 + 0.45 * wTurb, 0.5, 1.6), 0.0, 1.0), waveBlend);

				float whitecap = clamp((foamField - 0.12) * 1.45 * clamp(wCapScale, 0.0, 1.85), 0.0, 1.0) * waveBlend * waterMask;

				float shoreBand = smoothstep(0.08, 0.55, waterDepthM) * (1.0 - smoothstep(1.1, 4.2, waterDepthM)) * slopeTaper;
				float surfDetail = smoothstep(0.46, 0.76, texH * 0.65 + (geoPeriodicNoise3D(worldM * (228.0 / 4096.0), 228.0) - 0.5) * 0.35 + 0.18);
				surfFoam = clamp(shoreBand * surfDetail * (0.18 + 0.30 * closeFade) * midFade * waveBlend + whitecap, 0.0, 0.92);
			}
		}
#endif

		// Mikkelsen physical-meter surface-gradient bump normal (executed in uniform quad control flow)
		vec3 dPdx = dFdx(varyingEyepos) * metersPerViewUnit;
		vec3 dPdy = dFdy(varyingEyepos) * metersPerViewUnit;
		vec3 r1 = cross(dPdy, tnorm);
		vec3 r2 = cross(tnorm, dPdx);
		float det = dot(dPdx, r1);
		vec3 surfGrad = sign(det) * (dFdx(bumpMeters) * r1 + dFdy(bumpMeters) * r2) / max(abs(det), 1e-4);
		float gradLen = length(surfGrad);
		if (gradLen > 0.62) {
			surfGrad *= (0.62 / gradLen);
		}
		float surfGradFade = smoothstep(0.006, 0.05, abs(dot(tnorm, -eyenorm)));
		vec3 landNorm = normalize(tnorm - surfGrad * surfGradFade);
		float texNormFade = smoothstep(0.002, 0.025, abs(dot(tnorm, -eyenorm)));
		if (iceMask > 0.015 || (!pureDeepOcean && (abs(texLandN.x) + abs(texLandN.y)) > 0.002)) {
			vec3 lTanRaw = varyingObjY * triW.x + varyingObjX * triW.y + varyingObjX * triW.z;
			vec3 lTanOrtho = lTanRaw - tnorm * dot(lTanRaw, tnorm);
			lTan = (dot(lTanOrtho, lTanOrtho) > 1e-4) ? normalize(lTanOrtho) : normalize(cross(vec3(0.0, 1.0, 0.0), tnorm + vec3(0.0, 0.0, 1e-4)));
			vec3 lBitanRaw = varyingObjZ * (triW.x + triW.y) + varyingObjY * triW.z;
			vec3 lBitanOrtho = lBitanRaw - tnorm * dot(lBitanRaw, tnorm) - lTan * dot(lBitanRaw, lTan);
			lBitan = (dot(lBitanOrtho, lBitanOrtho) > 1e-4) ? normalize(lBitanOrtho) : normalize(cross(tnorm, lTan));
			if (!pureDeepOcean && (abs(texLandN.x) + abs(texLandN.y)) > 0.002) {
				landNorm = normalize(landNorm + (lTan * texLandN.x + lBitan * texLandN.y) * (1.10 * texNormFade));
			}
		}
		if (hasDem && demNormFade > 0.001) {
			vec3 eastViewDem = normalize(varyingObjX * eastObjDem.x + varyingObjY * eastObjDem.y + varyingObjZ * eastObjDem.z);
			vec3 northViewDem = normalize(varyingObjX * northObjDem.x + varyingObjY * northObjDem.y + varyingObjZ * northObjDem.z);
			landNorm = normalize(landNorm - (eastViewDem * demSlope.x + northViewDem * demSlope.y) * surfGradFade);
		}

		if (iceMask > 0.015) {
			iceTopNorm = normalize(tnorm - surfGrad * (0.03 * surfGradFade) + (lTan * iceTopTexN.x + lBitan * iceTopTexN.y) * (0.10 * texNormFade));
			iceInnerNorm = iceTopNorm;
			snowNorm = normalize(tnorm - surfGrad * (0.42 * surfGradFade) + (lTan * snowTexN.x + lBitan * snowTexN.y) * (0.68 * texNormFade));
			landNorm = normalize(mix(landNorm, mix(iceTopNorm, snowNorm, snowCover), iceMask));
		}
		surfNorm = normalize(mix(landNorm, waterSurfNorm, waterMask));

		// Volumetric front-to-back subsurface ray-march: 3D fracture walls, internal frost clouds & annual freeze-thaw strata
		if (iceMask > 0.015 && (clearIceMask + frostEdge * 0.65) > 0.01) {
			float iceWorldBias = clamp(IceParams.y, 0.0, 1.0);
			vec3 refrDir = refract(eyenorm, iceTopNorm, 1.0 / 1.31);
			vec3 refrObj = vec3(dot(refrDir, varyingObjX), dot(refrDir, varyingObjY), dot(refrDir, varyingObjZ));
			vec3 parallaxStep = refrObj / max(-dot(refrDir, iceTopNorm), 0.30);

			float crackNearFade = (iceQual >= 4)
				? exp(-0.0028 * distMeters)
				: ((iceQual == 3) ? exp(-0.0048 * distMeters) : ((iceQual == 2) ? exp(-0.0095 * distMeters) : 0.0));
			vec2 midSubN = vec2(0.0);
			vec3 distIceFallback = vec3(0.022, 0.090, 0.22) + vec3(0.32, 0.62, 0.86) * crackSurf * 0.42;
			vec4 volRes = vec4(distIceFallback, crackSurf * 0.45);
			if (iceQual >= 2 && crackNearFade > 0.015) {
				volRes = evalIceSubsurfaceVolume(worldM, dWdx, dWdy, triW, parallaxStep, strataWave, iceQual, crackNearFade, midSubN);
				volRes.rgb = mix(distIceFallback, volRes.rgb, smoothstep(0.015, 0.14, crackNearFade));
				iceInnerNorm = normalize(tnorm - surfGrad * (0.16 * surfGradFade) + (lTan * midSubN.x + lBitan * midSubN.y) * (0.68 * texNormFade));
			}
			float macroVein = pow(max(1.0 - abs(clamp(snowFieldNoise, 0.0, 1.0) * 2.0 - 1.0), 0.0), 5.5) * 0.35 * (1.0 - closeFade * 0.6)
				+ pow(max(1.0 - abs(clamp(microDetail, 0.0, 1.0) * 2.0 - 1.0), 0.0), 6.0) * (1.0 - macroFade) * (0.20 + 0.30 * iceWorldBias);

			float iceClarity = (1.0 - frostEdge * 0.45) * clamp(clearIceMask + frostEdge * 0.55, 0.0, 1.0);
			subsurfaceCrackLinear = (volRes.rgb + vec3(0.22, 0.56, 0.88) * macroVein * 0.25) * iceClarity;
			crackDensity = clamp((volRes.a + crackSurf * 0.55 + macroVein * 0.25) * iceClarity, 0.0, 1.8);

			float NdotVIce = clamp(dot(iceTopNorm, -eyenorm), 0.0, 1.0);
			float omIce = 1.0 - NdotVIce;
			float omIce2 = omIce * omIce;
			float schlick = omIce2 * omIce2 * omIce;
			iceFresnelTop = mix(0.18, 0.98, schlick) * (1.0 - crackSurf * 0.20) * clamp(clearIceMask + frostEdge * 0.42, 0.0, 1.0);
			iceTransmit = (1.0 - clamp(iceFresnelTop * 0.65, 0.0, 0.82)) * clearIceMask;
		}

		// Matte soil/grass roughness (0.96), damp swash sand (0.18), scree (0.90), exposed cliff rock (0.68), clear ice (0.06), frost (0.26), snow (0.82), water (0.08)
		float rockRough = mix(0.96, 0.68, cliffMask) - 0.06 * screeMask;
		rockRough = mix(rockRough, 0.18, dampFactor * smoothstep(-0.6, 0.15, perturbedDistM));
		float iceSnowRough = mix(mix(0.06, 0.26, frostEdge), 0.82, snowCover);
		matRoughness = mix(rockRough, iceSnowRough, iceMask);
		matRoughness = mix(matRoughness, 0.08, waterMask);
#ifdef TERRAIN_WITH_LAVA
		matRoughness = mix(matRoughness, 0.52, lavaMask * 0.85);
#endif
	}

#ifdef ATMOSPHERE
	float cloudShade = clamp(CloudWeather.x * CloudWeather.z, 0.0, 1.0);
	float stormShade = clamp(CloudWeather.y * CloudWeather.z, 0.0, 1.0);
	float lightningPulse = clamp(CloudWeather.w, 0.0, 1.0);
#else
	float cloudShade = 0.0;
	float stormShade = 0.0;
	float lightningPulse = 0.0;
#endif
	float maxSunElev = -1.0;
	vec3 oceanFinal = vec3(0.0);

	for (int i=0; i<NUM_LIGHTS; ++i) {
		if (i > 0) {
			vec3 lPosAU = uLight[i].position.xyz / 149598000000.0;
			if (dot(lPosAU, lPosAU) > 2000.0)
				continue;
		}
		vec3 L = normalize(uLight[i].position.xyz);
		maxSunElev = max(maxSunElev, dot(V, L));
		float uneclipsed = clamp(calcUneclipsed(eclipse, NumShadows, V, L), 0.0, 1.0);
		vec4 lightDiff = uLight[i].diffuse;
		if (enhanced) {
			// Only apply gentle white-balance when starlight is strongly monochrome (e.g. deep M-dwarfs)
			float lMax = max(max(lightDiff.r, lightDiff.g), lightDiff.b);
			float lMin = min(min(lightDiff.r, lightDiff.g), lightDiff.b);
			float lSat = (lMax > 0.001) ? (lMax - lMin) / lMax : 0.0;
			float lLum = dot(lightDiff.rgb, vec3(0.2126, 0.7152, 0.0722));
			float wbStrength = smoothstep(0.20, 0.78, lSat) * 0.55 * clamp(starWhiteBalance, 0.0, 1.0);
			lightDiff.rgb = mix(lightDiff.rgb, vec3(max(lLum, 0.26)), wbStrength);
		}
		CalcPlanetDiffuse(diff, lightDiff, L, surfNorm, uneclipsed);

		if (enhanced) {
			float NdotL = max(dot(surfNorm, L), 0.0) * uneclipsed;
			maxSunLit = max(maxSunLit, NdotL);
			vec3 viewDir = -eyenorm;
			vec3 H = normalize(L + viewDir);
			float NdotH = max(dot(surfNorm, H), 0.0);
			float VdotH = max(dot(viewDir, H), 0.0);

			// GGX microfacet specular with roughness-damped Fresnel (prevents plastic sheen on matte soil/grass)
			float a = max(matRoughness * matRoughness, 0.02);
			float a2 = a * a;
			float denom = NdotH * NdotH * (a2 - 1.0) + 1.0;
			float D = a2 / (3.14159 * denom * denom + 1e-4);
			float F0 = mix(mix(0.02, 0.055, cliffMask), 0.045, iceMask);
			float omv = 1.0 - VdotH;
			float omv2 = omv * omv;
			float fresnel = F0 + (max(1.0 - matRoughness, F0) - F0) * (omv2 * omv2 * omv);
			float ggxSpec = clamp(D * fresnel * 0.35, 0.0, 1.6);

			// Dual-layer clear-ice mirror specular + subsurface internal facet/crack TIR glints + snow diamond-dust sparkle + wet sand sheen
			vec3 rockSpecCol = mix(lightDiff.rgb, vec3(1.0, 0.95, 0.88), 0.25);
			float rockSpec = ggxSpec * (cliffMask * 0.24 + screeMask * 0.06 + dampFactor * 0.35) * (0.65 + 0.35 * microDetail);

			vec3 iceSpecTotal = vec3(0.0);
			vec3 snowSparkle = vec3(0.0);
			if (iceMask > 0.015) {
				float roughTop = mix(0.014, 0.075, frostEdge + crackSurf * 0.30);
				float aTop = max(roughTop * roughTop, 0.00020);
				float aTop2 = aTop * aTop;
				float NdotH_top = max(dot(iceTopNorm, H), 0.0);
				float denomTop = NdotH_top * NdotH_top * (aTop2 - 1.0) + 1.0;
				float D_top = aTop2 / (3.14159 * denomTop * denomTop + 1e-4);
				float F_top = 0.08 + 0.92 * pow(max(1.0 - VdotH, 0.0), 5.0);
				float topGlazeSpec = (clamp(D_top * F_top * 0.55, 0.0, 4.5) + pow(NdotH_top, 650.0) * 5.2 + pow(NdotH_top, 110.0) * 0.78) * clamp(clearIceMask + frostEdge * 0.40, 0.0, 1.0);

				float NdotH_inner = max(dot(iceInnerNorm, H), 0.0);
				float aIn2 = 0.0008;
				float denomIn = NdotH_inner * NdotH_inner * (aIn2 - 1.0) + 1.0;
				float D_in = aIn2 / (3.14159 * denomIn * denomIn + 1e-4);
				float innerSpec = clamp(D_in * 0.08 * 0.45, 0.0, 1.35) * iceTransmit;
				float crackTir = crackDensity * (pow(NdotH_inner, 48.0) * 1.55 + pow(NdotH_top, 160.0) * 1.40) * iceTransmit;

				// Glaring pinpoint diamond-dust glints + rare 3x3 hero starburst flares strictly on snow & frost
				float glintMask = iceMask * clamp(smoothstep(0.18, 0.65, snowCover) + smoothstep(0.35, 0.85, frostEdge) * 0.45, 0.0, 1.0);
				float sparkleNear = exp(-0.10 * distMeters);
				float sparkleMid = (iceQual >= 3) ? (exp(-0.022 * distMeters) * smoothstep(2.0, 8.0, distMeters)) : 0.0;
				float heroNear = exp(-0.045 * distMeters);
				float heroFar = (iceQual >= 3) ? (exp(-0.016 * distMeters) * smoothstep(8.0, 18.0, distMeters)) : 0.0;
				if (iceQual >= 2 && (sparkleNear + sparkleMid + heroNear + heroFar) > 0.01 && glintMask > 0.02) {
					vec2 gUV = (triW.x >= triW.y && triW.x >= triW.z) ? worldM.yz : ((triW.y >= triW.z) ? worldM.xz : worldM.xy);
					vec2 dUVdx = (triW.x >= triW.y && triW.x >= triW.z) ? dWdx.yz : ((triW.y >= triW.z) ? dWdx.xz : dWdx.xy);
					vec2 dUVdy = (triW.x >= triW.y && triW.x >= triW.z) ? dWdy.yz : ((triW.y >= triW.z) ? dWdy.xz : dWdy.xy);
					vec3 pinMid = (sparkleMid > 0.01)
						? evalSnowPinpointGlints(gUV, dUVdx, dUVdy, 22.0, snowNorm, lTan, lBitan, L, H, eyenorm.xy, 1.7, sparkleMid)
						: vec3(0.0);
					vec3 pinNear = (sparkleNear > 0.01)
						? evalSnowPinpointGlints(gUV, dUVdx, dUVdy, 64.0, snowNorm, lTan, lBitan, L, H, eyenorm.xy, 23.1, sparkleNear)
						: vec3(0.0);
					vec3 hero1 = (heroNear > 0.01)
						? evalHeroSnowStarbursts(gUV, dUVdx, dUVdy, 6.0, snowNorm, lTan, lBitan, L, H, eyenorm.xy, 47.3, heroNear)
						: vec3(0.0);
					vec3 hero2 = (heroFar > 0.01)
						? evalHeroSnowStarbursts(gUV, dUVdx, dUVdy, 2.0, snowNorm, lTan, lBitan, L, H, eyenorm.xy, 89.7, heroFar)
						: vec3(0.0);
					snowSparkle = (pinMid + pinNear + hero1 + hero2) * glintMask;
				}

				vec3 topSpecCol = mix(lightDiff.rgb, vec3(0.95, 0.98, 1.0), 0.25);
				vec3 innerSpecCol = mix(lightDiff.rgb, vec3(0.36, 0.80, 1.0), 0.72);
				vec3 crackGlintCol = mix(lightDiff.rgb, vec3(0.50, 0.88, 1.0), 0.78);
				iceSpecTotal = topSpecCol * topGlazeSpec + innerSpecCol * innerSpec + crackGlintCol * crackTir;
			}

			float sunElev = dot(V, L);
			float sunAboveHoriz = smoothstep(-0.005, 0.10, sunElev);
			float cwDirect = clamp(1.0 - cloudShade * 0.92 - stormShade * 0.08, 0.04, 1.0);
			float iceCloudSpec = clamp(1.0 - cloudShade * 0.55 - stormShade * 0.25, 0.28, 1.0);
			// Crisp glittering ocean sun sparkle + whitecap illumination (attenuated by clouds and warm dusk limb shift)
			vec3 sunGlintCol = lightDiff.rgb * mix(vec3(1.0, 0.48, 0.18), vec3(1.0), smoothstep(0.0, 0.22, sunElev));
			float waterSpec = (pow(NdotH, 240.0) * 2.4 + pow(NdotH, 42.0) * 0.16) * waterMask * (1.0 - surfFoam * 0.85) * cwDirect * cwDirect * sunAboveHoriz;
			float specDistFade = mix(exp(-0.000045 * distMeters), 0.03 + 0.97 * exp(-0.000035 * distMeters), iceMask);
			vec3 landSpec = (iceSpecTotal * iceCloudSpec + rockSpecCol * rockSpec * (1.0 - iceMask * 0.75) * cwDirect) *
				(1.0 - waterMask) * specDistFade;
			vec3 foamLight = lightDiff.rgb * vec3(0.92, 0.95, 0.98) * surfFoam * 0.55 * mix(1.0, 0.40, cloudShade) * smoothstep(-0.02, 0.14, sunElev);
			enhancedSpec += (landSpec + sunGlintCol * waterSpec + foamLight) * NdotL;
			enhancedSpec += lightDiff.rgb * snowSparkle * sunAboveHoriz * uneclipsed * mix(0.45, 1.0, iceCloudSpec) * (1.0 - waterMask);
		}

#ifdef TERRAIN_WITH_WATER
		// Legacy broad WATER_SHINE=16 specular only for Classic mode (Enhanced renders Fresnel sky reflection + crisp glitter)
		if (!enhanced && vShoreDistM < 0.0) {
			CalcPlanetSpec(specularReflection, uLight[i], L, surfNorm, eyenorm, WATER_SHINE);
		}
#endif
	}

	vec4 surfAlbedo = vertexColor;
#ifdef TERRAIN_WITH_WATER
	if (!enhanced && vShoreDistM < 0.0) {
		surfAlbedo.rgb = mix(surfAlbedo.rgb, vec3(0.0, 0.05, 0.20), smoothstep(0.0, -4.0, vShoreDistM));
	}
#endif
	if (enhanced) {
		float orbitalContrast = clamp(mix(0.90, 1.12, clamp(macroGrad * 0.55 + microDetail * 0.45, 0.0, 1.0)) + orbContrastDelta, 0.74, 1.28);
		float contrastMod = mix(1.0, orbitalContrast, mix(0.35, 1.0, 1.0 - macroFade) * (hasDem ? 0.15 : 1.0)) * triAlbedoMod;
		vec3 mineralTint = mix(vec3(0.94, 0.97, 1.03), vec3(1.04, 0.98, 0.93), macroGrad) * triTint;
		vec3 icyLift = mix(vec3(1.0), vec3(0.92, 0.98, 1.08), iceMask * 0.55);
		vec3 landAlbedo = clamp(surfAlbedo.rgb * contrastMod * mineralTint * icyLift, 0.0, 1.25);
		if (isPixelated) {
			landAlbedo *= pixCellMod;
			landAlbedo = mix(landAlbedo, landAlbedo * 0.82 + vec3(0.015, 0.065, 0.038), pixGridTint);
		}
		if (hasDem && demNormFade > 0.001) {
			landAlbedo *= clamp(1.0 + demRim * DemParams.z + demElev * 0.14, 0.68, 1.38);
			float demSteep = smoothstep(0.18, 0.68, length(demSlope));
			float demLum = dot(landAlbedo, vec3(0.30, 0.50, 0.20));
			landAlbedo = mix(landAlbedo, vec3(demLum * 0.78), demSteep * 0.35 * demNormFade);
		}
		float cavityShade = mix(1.0,
			clamp(0.78 + 0.22 * dot(surfNorm, V) + (triClose * 0.10 + triMicro * 0.11 + triFine * 0.10) * closeFade, 0.62, 1.24),
			(1.0 - waterMask) * midFade);
		landAlbedo *= cavityShade;
		float earthLum = dot(landAlbedo, vec3(0.32, 0.48, 0.20));
		float dryCrevice = clamp((1.0 - texCavity) * 0.75 + smoothstep(0.20, 0.80, -triClose * 0.5 + 0.5) * 0.30, 0.0, 0.72);
		float gravelFleck = smoothstep(0.54, 0.86, texMidB) * closeFade * 0.52;
		vec3 dustyEarth = vec3(earthLum * 1.12, earthLum * 0.90, earthLum * 0.64);
		vec3 weatheredStone = vec3(earthLum * 0.96, earthLum * 0.94, earthLum * 0.88);
		float coverFade = (1.0 - iceMask) * (1.0 - waterMask) * midFade;
		landAlbedo = mix(landAlbedo, dustyEarth, dryCrevice * coverFade * 0.72);
		landAlbedo = mix(landAlbedo, weatheredStone, gravelFleck * coverFade * 0.65);
		landAlbedo *= (1.0 - cloudShade * (0.52 + 0.24 * stormShade));
#ifdef TERRAIN_WITH_LAVA
		vec3 cooledBasalt = vec3(0.055) * triAlbedoMod;
		landAlbedo = mix(landAlbedo, cooledBasalt, clamp(lavaMask + charredRim * 0.82, 0.0, 1.0));
#endif
		// Soft wet-sand transition along the physical-meter shoreline
		vec3 beachSand = mix(landAlbedo, landAlbedo * vec3(0.58, 0.56, 0.52), dampFactor);

		// Hemispherical sky-dome diffuse bounce so snow stays crisp white under overcast skies while staying dark at night
		float dayGateHemi = smoothstep(-0.10, 0.22, maxSunElev) * (0.22 + 0.78 * pow(max(maxSunElev, 0.0), 0.70));
		float skyHemiLit = dayGateHemi * (0.32 - 0.08 * cloudShade);

		// Snow surface polish: crisp clean white snow (direct + hemispherical sky diffuse), cool blue hollow shadows & frost rim
		if (snowMask > 0.01) {
			float snowHollow = clamp(0.5 + (iceDriftMask - 0.5) * 0.65 + (icePlateTone - 0.5) * 0.25, 0.0, 1.0);
			vec3 snowShadowTint = mix(vec3(0.76, 0.88, 1.00), vec3(1.04, 1.06, 1.08), snowHollow);
			vec3 cleanSnow = vec3(0.94, 0.97, 1.00) * (1.0 - cloudShade * (0.22 + 0.16 * stormShade));
			vec3 snowBase = mix(beachSand, cleanSnow, 0.86 * closeFade + 0.14 * (1.0 - closeFade));
			float NdotVSnow = clamp(dot(snowNorm, -eyenorm), 0.0, 1.0);
			float snowRim = pow(max(1.0 - NdotVSnow, 0.0), 3.2) * 0.12;
			vec3 snowPolished = snowBase * snowShadowTint + vec3(0.78, 0.88, 1.0) * snowRim * clamp(dot(snowNorm, V) * 0.5 + 0.5, 0.2, 1.0);
			beachSand = mix(beachSand, snowPolished, snowMask * (0.06 + 0.16 * macroFade + 0.78 * closeFade));
		}

		// Crisp white snow dusting on snowy rocky flats & hollows (ice worlds)
		float iceWorldBiasVal = clamp(IceParams.y, 0.0, 1.0);
		if (iceQual > 0 && iceWorldBiasVal > 0.45 && macroFade > 0.01 && (1.0 - iceMask) > 0.02 && (1.0 - waterMask) > 0.02) {
			float wR2 = (midFade > 0.001) ? (1.0 - smoothstep(5.0, 15.0, pxMeters)) * midFade : 0.0;
			float rOrb = evalOrganicSnowOrb(pSphere, pSphereFootprint);
			vec4 rIceTex = sampleDomAxisNoTile(terrainIceTex, worldMacroM, dWdx, dWdy, triW, 1.0 / 512.0, 256.0);
			vec3 rDetAng = worldM * (6.28318530 / 4096.0);
			vec3 rDetWarp = worldM + vec3(sin(rDetAng.y * 7.0 + rDetAng.z * 4.0), sin(rDetAng.z * 7.0 + rDetAng.x * 4.0), sin(rDetAng.x * 7.0 + rDetAng.y * 4.0)) * 110.0;
			float r2 = (wR2 > 0.005) ? geoPeriodicNoise3D(rDetWarp * (113.0 / 4096.0), 113.0) : 0.5;
			float rockSnowN = 0.5
				+ (rOrb - 0.5) * 0.40
				+ (rIceTex.a - 0.5) * 0.45 * macroFade
				+ (r2 - 0.5) * 0.42 * wR2;
			float rockySnow = smoothstep(0.50, 0.78, rockSnowN - cliffMask * 0.42)
				* clamp((iceWorldBiasVal - 0.45) / 0.35, 0.0, 1.0) * (1.0 - waterMask) * (1.0 - iceMask) * macroFade;
			if (rockySnow > 0.01) {
				vec3 cleanRockSnow = vec3(0.92, 0.96, 1.00) * (1.0 - cloudShade * (0.24 + 0.16 * stormShade));
				beachSand = mix(beachSand, cleanRockSnow, rockySnow * 0.85);
			}
		}

		surfAlbedo.rgb = mix(beachSand, vec3(0.02, 0.06, 0.14), waterMask);

		// Clear-ice translucent body, volumetric 3D fracture walls & dual-layer reflections (crisp sky/cloud mirror + airless cryo-horizon)
		iceBlend = clamp(clearIceMask + frostEdge * 0.45, 0.0, 1.0) * (1.0 - waterMask) * (0.05 + 0.14 * macroFade + 0.81 * midFade);
		if (iceMask > 0.015 && iceBlend > 0.01) {
			vec3 rTopRaw = reflect(eyenorm, iceTopNorm);
			vec3 iceReflDirTop = normalize(rTopRaw + V * max(0.016 - dot(rTopRaw, V), 0.0));
			vec3 rInnerRaw = reflect(eyenorm, iceInnerNorm);
			vec3 iceReflDirInner = normalize(rInnerRaw + V * max(0.025 - dot(rInnerRaw, V), 0.0));

			vec3 iceEnvTop = vec3(0.0);
			vec3 iceEnvInner = vec3(0.0);
#ifdef ATMOSPHERE
			float cDayIce = smoothstep(-0.06, 0.24, maxSunElev) * (0.14 + 0.86 * pow(max(maxSunElev, 0.0), 0.80));
			float horizSilver = exp(-max(dot(iceReflDirTop, V), 0.0) * 6.5);
			if (iceQual == 1) {
				iceEnvTop = mix(atmosColor.rgb * 0.34, vec3(0.55, 0.65, 0.78), horizSilver * 0.55) * cDayIce;
				iceEnvTop = max(iceEnvTop, vec3(0.008, 0.012, 0.020));
			} else {
				vec3 surfPosIce = eyeposScaled - geosphereCenter;
				vec2 rViewIce = raySphereIntersect(-surfPosIce, iceReflDirTop, geosphereAtmosTopRad);
				float rAtmosDistIce = max(rViewIce.y, 0.0) * geosphereRadius;
				vec3 rAIce = surfPosIce;
				vec3 rBIce = surfPosIce + iceReflDirTop * max(rViewIce.y, 0.0);
				float rLdprodIce = AtmosLengthDensityProduct(rAIce, rBIce, atmosColor.a * geosphereAtmosFogDensity, rAtmosDistIce, geosphereAtmosInvScaleHeight);
				float rFogIce = 1.0 / exp(rLdprodIce);
				vec4 rAtmosDiffIce = vec4(0.0);
				float rSkySpecIce = 0.0;
				vec3 duskSunIce = vec3(0.0);
				if (rViewIce.y > 0.001) {
					for (int j = 0; j < NUM_LIGHTS; ++j) {
						vec3 L = normalize(uLight[j].position.xyz);
						float unecl = clamp(calcUneclipsedSky(eclipse, NumShadows, rAIce, rBIce, L), 0.0, 1.0);
						CalcPlanetDiffuse(rAtmosDiffIce, toLinear(uLight[j].diffuse), L, V, unecl);
						rSkySpecIce += pow(max(dot(L, iceReflDirTop), 0.0), 64.0) * unecl * INV_NUM_LIGHTS;
						float sElev = dot(V, L);
						float tw = exp(-pow((sElev - 0.015) * 9.0, 2.0)) * smoothstep(-0.08, 0.02, sElev);
						float sAlign = pow(max(dot(iceReflDirTop, L), 0.0), 3.0);
						duskSunIce += vec3(0.95, 0.42, 0.14) * uLight[j].diffuse.rgb * tw * sAlign * unecl * 0.45;
					}
				}
				rAtmosDiffIce = toSRGB(rAtmosDiffIce);
				rAtmosDiffIce = 1.0 - exp(-rAtmosDiffIce);
				float rAtmPowerIce = (rAtmosDiffIce.r + rAtmosDiffIce.g + rAtmosDiffIce.b) / 3.0;
				vec4 rSunsetIce = vec4(0.8, clamp(pow(rAtmPowerIce, 0.8), 0.0, 1.0), clamp(pow(rAtmPowerIce, 1.2), 0.0, 1.0), 1.0);
				vec3 trueIceSky = ((1.0 - rFogIce) * (rAtmosDiffIce * vec4(atmosColor.rgb, 1.0))
					+ (0.02 - clamp(rFogIce, 0.0, 0.01)) * rAtmosDiffIce * rLdprodIce * rSunsetIce
					+ atmosColor * rSkySpecIce * (1.0 - rFogIce) * rSunsetIce).rgb;
				float duskFadeIce = smoothstep(-0.14, 0.24, maxSunElev);
				trueIceSky = trueIceSky * mix(0.08, 1.0, duskFadeIce) * smoothstep(-0.20, -0.04, maxSunElev) + duskSunIce * (1.0 - rFogIce);
				iceEnvTop = max(trueIceSky, vec3(0.008, 0.012, 0.020));

				if (cloudShade > 0.01) {
					vec2 cloudReflUV = vec2(dot(iceReflDirTop, lTan), dot(iceReflDirTop, lBitan)) / max(dot(iceReflDirTop, V) + 0.14, 0.14);
					float cloudPat = smoothstep(0.34, 0.68, geoFbm3D(vec3(cloudReflUV * 0.42 + vec2(uTime * 0.004), 1.3)));
					vec3 cloudUnder = mix(vec3(0.26, 0.30, 0.36), vec3(0.14, 0.17, 0.22), stormShade);
					vec3 cloudBright = mix(vec3(0.76, 0.82, 0.90), vec3(0.46, 0.52, 0.60), stormShade);
					vec3 overcastIce = mix(cloudUnder, cloudBright, clamp(cloudPat * 0.80 + horizSilver * 0.45, 0.0, 1.0)) * cDayIce;
					iceEnvTop = mix(
						iceEnvTop,
						max(overcastIce, vec3(0.006, 0.008, 0.014)),
						clamp(cloudShade * (0.82 + 0.14 * stormShade), 0.0, 0.95));
				}
				vec3 lColIce = (dot(LightningColor, LightningColor) > 0.001) ? LightningColor : vec3(0.76, 0.88, 1.0);
				iceEnvTop += lColIce * 0.78 * lightningPulse * 0.24;
			}
			if (iceQual >= 3) {
				float innerElevShift = clamp(0.78 + 0.35 * (1.0 - max(dot(iceReflDirInner, V), 0.0)), 0.68, 1.18);
				iceEnvInner = iceEnvTop * innerElevShift * vec3(0.28, 0.72, 0.98);
			} else {
				iceEnvInner = vec3(0.0);
			}
			vec3 litIceDiff = diff.rgb;
#else
			// Airless icy moons: sunlit cryo-horizon scatter + galactic Milky Way band sheen
			float iceHorizonLit = smoothstep(-0.08, 0.35, maxSunElev);
			float topHoriz = exp(-max(dot(iceReflDirTop, V), 0.0) * 5.0);
			float topGalactic = exp(-abs(dot(iceReflDirTop, vec3(0.052, 0.998, 0.0))) * 6.0);
			iceEnvTop = vec3(0.36, 0.56, 0.78) * topHoriz * iceHorizonLit + vec3(0.038, 0.048, 0.072) * topGalactic + vec3(0.005, 0.008, 0.014);
			if (iceQual >= 3) {
				float innerHoriz = exp(-max(dot(iceReflDirInner, V), 0.0) * 4.5);
				float innerGalactic = exp(-abs(dot(iceReflDirInner, vec3(0.052, 0.998, 0.0))) * 6.0);
				iceEnvInner = (vec3(0.36, 0.56, 0.78) * innerHoriz * iceHorizonLit + vec3(0.038, 0.048, 0.072) * innerGalactic + vec3(0.005, 0.008, 0.014)) * vec3(0.28, 0.72, 0.98);
			} else {
				iceEnvInner = vec3(0.0);
			}
			vec3 litIceDiff = diff.rgb * 2.0;
#endif
			vec3 orbIceBody = scene.ambient.rgb * beachSand + beachSand * litIceDiff;
			float crackWrapLit = smoothstep(-0.18, 0.55, maxSunElev) * (0.35 + 0.65 * clamp(dot(diff.rgb, vec3(0.3333)), 0.0, 1.0));
			vec3 volIceBody = subsurfaceCrackLinear * (crackWrapLit * (1.0 - cloudShade * 0.35) + skyHemiLit * 0.30 + 0.04);
			vec3 clearIceBody = mix(orbIceBody, volIceBody, midFade * 0.92);
			vec3 iceWithInner = clearIceBody + iceEnvInner * iceTransmit * 0.60;
			iceFinal = mix(iceWithInner, iceEnvTop, clamp(iceFresnelTop * 0.94, 0.08, 0.96));
		}

		if (waterMask > 0.005) {
			float NdotVWater = clamp(dot(surfNorm, -eyenorm), 0.0, 1.0);
			float omw = 1.0 - NdotVWater;
			float omw2 = omw * omw;
			float waterFresnel = 0.03 + 0.97 * (omw2 * omw2);
			vec3 waterReflDir = reflect(eyenorm, surfNorm);
			vec3 skyReflDir = normalize(waterReflDir + V * max(0.018 - dot(waterReflDir, V), 0.0));

			vec3 deepOcean = mix(
				mix(vec3(0.014, 0.068, 0.21), vec3(0.026, 0.125, 0.27), clamp(0.5 + (waterTurb - 0.5) * mix(0.65, 1.85, waveBlend), 0.0, 1.0)),
				vec3(0.012, 0.042, 0.072),
				clamp(cloudShade * 0.72 + stormShade * 0.28, 0.0, 1.0));
			float waterDepthM = max(-perturbedDistM, 0.0);
			float shelfBand = exp(-waterDepthM / 11000.0) * (1.0 - waveBlend * 0.72);
			vec3 shallowWater = mix(deepOcean, vec3(0.032, 0.23, 0.33), shelfBand * 0.58 * (1.0 - cloudShade * 0.65));

#ifdef ATMOSPHERE
			vec3 surfPos = eyeposScaled - geosphereCenter;
			vec2 rView = raySphereIntersect(-surfPos, skyReflDir, geosphereAtmosTopRad);
			float rAtmosDist = max(rView.y, 0.0) * geosphereRadius;
			vec3 rA = surfPos;
			vec3 rB = surfPos + skyReflDir * max(rView.y, 0.0);
			float rLdprod = AtmosLengthDensityProduct(rA, rB, atmosColor.a * geosphereAtmosFogDensity, rAtmosDist, geosphereAtmosInvScaleHeight);
			float rFog = 1.0 / exp(rLdprod);
			vec4 rAtmosDiff = vec4(0.0);
			float rSkySpec = 0.0;
			vec3 duskSunAccent = vec3(0.0);
			if (rView.y > 0.001) {
				for (int j = 0; j < NUM_LIGHTS; ++j) {
					vec3 L = normalize(uLight[j].position.xyz);
					float unecl = clamp(calcUneclipsedSky(eclipse, NumShadows, rA, rB, L), 0.0, 1.0);
					CalcPlanetDiffuse(rAtmosDiff, toLinear(uLight[j].diffuse), L, V, unecl);
					rSkySpec += pow(max(dot(L, skyReflDir), 0.0), 64.0) * unecl * INV_NUM_LIGHTS;
					float sElev = dot(V, L);
					float tw = exp(-pow((sElev - 0.015) * 9.0, 2.0)) * smoothstep(-0.08, 0.02, sElev);
					float sAlign = pow(max(dot(skyReflDir, L), 0.0), 3.0);
					duskSunAccent += vec3(0.95, 0.42, 0.14) * uLight[j].diffuse.rgb * tw * sAlign * unecl * 0.45;
				}
			}
			rAtmosDiff = toSRGB(rAtmosDiff);
			rAtmosDiff = 1.0 - exp(-rAtmosDiff);
			float rAtmPower = (rAtmosDiff.r + rAtmosDiff.g + rAtmosDiff.b) / 3.0;
			vec4 rSunset = vec4(0.8, clamp(pow(rAtmPower, 0.8), 0.0, 1.0), clamp(pow(rAtmPower, 1.2), 0.0, 1.0), 1.0);
			vec3 trueSkyRefl = ((1.0 - rFog) * (rAtmosDiff * vec4(atmosColor.rgb, 1.0))
				+ (0.02 - clamp(rFog, 0.0, 0.01)) * rAtmosDiff * rLdprod * rSunset
				+ atmosColor * rSkySpec * (1.0 - rFog) * rSunset).rgb;
			float duskReflFade = smoothstep(-0.14, 0.24, maxSunElev);
			trueSkyRefl = trueSkyRefl * mix(0.08, 1.0, duskReflFade) * smoothstep(-0.20, -0.04, maxSunElev) + duskSunAccent * (1.0 - rFog);
#else
			vec3 trueSkyRefl = vec3(0.0);
#endif
			float cDay = smoothstep(-0.06, 0.24, maxSunElev) * (0.14 + 0.86 * pow(max(maxSunElev, 0.0), 0.80));
			vec3 overcastCloudRefl = mix(vec3(0.20, 0.24, 0.29), vec3(0.11, 0.14, 0.18), stormShade) * cDay;
			vec3 waterSkyRefl = mix(
				max(trueSkyRefl, vec3(0.004, 0.006, 0.010)),
				max(overcastCloudRefl, vec3(0.003, 0.004, 0.007)),
				clamp(cloudShade * (0.82 + 0.14 * stormShade), 0.0, 0.95));
			vec3 lCol = (dot(LightningColor, LightningColor) > 0.001) ? LightningColor : vec3(0.76, 0.88, 1.0);
			waterSkyRefl += lCol * 0.78 * lightningPulse * 0.22;

			float oceanBodyLit = pow(smoothstep(-0.005, 0.42, maxSunElev), 1.85) * (1.0 - cloudShade * (0.62 + 0.18 * stormShade));
			float skyLum = dot(waterSkyRefl, vec3(0.2126, 0.7152, 0.0722));
			vec3 oceanBase = shallowWater * (oceanBodyLit + skyLum * 0.12 + 0.004);
			float depthOpacity = 1.0 - exp(-waterDepthM * 0.95);
			vec3 litWetSand = beachSand * (scene.ambient.rgb + diff.rgb);
			vec3 seabedThroughWater = litWetSand * mix(vec3(0.92, 0.95, 0.96), vec3(0.45, 0.68, 0.75), depthOpacity);
			vec3 waterBodyColor = mix(seabedThroughWater, oceanBase, depthOpacity);
			float filmTaper = smoothstep(0.0, 0.35, waterDepthM);
			oceanFinal = mix(waterBodyColor, waterSkyRefl, clamp(waterFresnel * (0.28 + 0.72 * filmTaper) * 0.94, 0.03, 0.96));
			vec3 foamCol = vec3(0.88, 0.93, 0.97) * clamp(oceanBodyLit * 0.92 + skyLum * 0.32 + 0.006, 0.006, 1.0);
			oceanFinal = mix(oceanFinal, foamCol, surfFoam * 0.82);
			oceanFinal += lCol * 0.80 * lightningPulse * (0.04 + 0.22 * waterFresnel + 0.10 * surfFoam);
		}
	}

	// Use the detail value to multiply the final colour before lighting in Classic mode; Enhanced uses world-locked tri-planar detail
	vec4 ambient = scene.ambient * surfAlbedo;
	vec4 final = enhanced ? (surfAlbedo * diff) : (surfAlbedo * detailMul * diff);

#ifdef TERRAIN_WITH_LAVA
	if (enhanced) {
		final.rgb += lavaGlow;
	}
#endif

#ifdef ATMOSPHERE
	float ldprod=0.0;
	float fogFactor=0.0;
	CalcPlanetFogFactor(ldprod, fogFactor, eyenorm, eyeposScaled - geosphereCenter, surfaceDist);

	//calculate sunset tone red when passing through more atmosphere, clamp everything.
	float atmpower = (diff.r+diff.g+diff.b)/3.0;
	vec4 sunset = vec4(0.8,clamp(pow(atmpower,0.8),0.0,1.0),clamp(pow(atmpower,1.2),0.0,1.0),1.0);

	final = fogFactor * (ambient + final);
	if (enhanced && waterMask > 0.005) {
		final.rgb = mix(final.rgb, fogFactor * oceanFinal, waterMask);
	}
	if (enhanced && iceBlend > 0.005) {
		final.rgb = mix(final.rgb, fogFactor * iceFinal, iceBlend);
	}
#else
	// add extra brightness to atmosphere-less planetoids and dim stars
	final = ambient + final * 2.0;
	if (enhanced && waterMask > 0.005) {
		final.rgb = mix(final.rgb, oceanFinal, waterMask);
	}
	if (enhanced && iceBlend > 0.005) {
		final.rgb = mix(final.rgb, iceFinal, iceBlend);
	}
#endif

	if (enhanced) {
		final.rgb += enhancedSpec * 1.15;
	}

	vec3 fragPosM = varyingEyepos * metersPerViewUnit;
	vec3 spotAlbedo = enhanced ? surfAlbedo.rgb : (surfAlbedo.rgb * detailMul.rgb);
	vec3 spotContrib = EvalShipSpotLights(fragPosM, surfNorm, -eyenorm, spotAlbedo, matRoughness, waterMask);
	if (enhanced) {
		spotContrib *= (1.0 + subsurfaceCrackLinear * clearIceMask * 1.4);
	}

	frag_color =
		material.emission +
#ifdef TERRAIN_WITH_LAVA
		(enhanced ? vec4(0.0) : varyingEmission) +
#endif
		final +
		vec4(1.0 - exp(-spotContrib * 0.85), 0.0);

#ifdef ATMOSPHERE
	float atmoVisMask = 1.0;
	if (AtmoScanParams.z >= 1.5) {
		float effLat = enhanced
			? scanOverlayLat
			: asin(clamp(dot(V, varyingObjY), -1.0, 1.0)) * 0.63661977;
		if (AtmoScanParams.z >= 2.5) {
			atmoVisMask = 1.0 - smoothstep(AtmoScanParams.y - 0.006, AtmoScanParams.y + 0.006, effLat);
		} else {
			atmoVisMask = smoothstep(AtmoScanParams.y - 0.006, AtmoScanParams.y + 0.006, effLat);
		}
	}
	float landFogAtten = 1.0 - cloudShade * (0.58 + 0.22 * stormShade);
	float fogCloudAtten = enhanced
		? mix(landFogAtten, (1.0 - cloudShade * 0.65) * mix(0.18, 1.0, smoothstep(-0.12, 0.18, maxSunElev)), waterMask)
		: 1.0;
	frag_color +=
		(((1.0-fogFactor) * (diff*atmosColor) +
#ifdef TERRAIN_WITH_WATER
		  diff * specularReflection * sunset +
#endif
		  (0.02-clamp(fogFactor,0.0,0.01))*diff*ldprod*sunset +	      //increase fog scatter
		  (pow((1.0-pow(fogFactor,0.75)),256.0)*0.4*diff*atmosColor)*sunset) * fogCloudAtten) * atmoVisMask;  //distant fog.

	if (enhanced && geosphereAtmosFogDensity > 0.0001) {
		// Atmospheric Fresnel limb halo strictly gated to orbital/space views (eliminates milky wash at low altitude)
		float camAltRad = max(length(geosphereCenter) - 1.0, 0.0);
		float orbitLimbFade = smoothstep(0.05, 0.25, camAltRad);
		float NdotV = clamp(dot(tnorm, -eyenorm), 0.0, 1.0);
		float limb = pow(max(1.0 - NdotV, 0.0), 3.1);
		vec3 atmoTint = mix(atmosColor.rgb, vec3(0.65, 0.85, 1.0), 0.35 + 0.25 * iceMask);
		float litFactor = smoothstep(0.0, 0.16, maxSunLit) * pow(max(maxSunLit, 0.0), 0.55);
		frag_color.rgb += atmoTint * limb * litFactor * 0.72 * orbitLimbFade * atmoVisMask;
	}
#endif //ATMOSPHERE

#else // NUM_LIGHTS > 0 -- unlit rendering - stars
	//emission is used to boost colour of stars, which is a bit odd
	frag_color = material.emission + vertexColor;
#endif
	if (spectralScanMode >= 1.5) {
		float luma = dot(frag_color.rgb, vec3(0.2126, 0.7152, 0.0722));
		vec3 chroma = frag_color.rgb - vec3(luma);
		frag_color.rgb = clamp(vec3(luma) + chroma * 1.45, 0.0, 1.0);
	} else if (spectralScanMode >= 0.5) {
		float luma = dot(frag_color.rgb, vec3(0.2126, 0.7152, 0.0722));
		vec3 falseCol = vec3(
			frag_color.r * 0.85 + frag_color.g * 0.35,
			frag_color.b * 0.95 + frag_color.g * 0.30,
			frag_color.r * 0.40 + frag_color.b * 0.75);
		frag_color.rgb = clamp(mix(vec3(luma), falseCol * 1.15, 0.75), 0.0, 1.0);
	}
	if (enhanced && DemScanParams.z > 0.5) {
		float latDeg = scanOverlayLat * 90.0;
		float scanLatDeg = DemScanParams.y * 90.0;
		float dBehindDeg = latDeg - scanLatDeg;
		if (dBehindDeg > -0.35 && dBehindDeg < 22.5) {
			float lonDeg = scanOverlayLon * 57.2957795;
			float cosLat = max(cos(radians(latDeg)), 0.12);
			float degPerPxLat = max(scanOverlayFootprint * 57.2957795, 0.03);
			float degPerPxLon = max(degPerPxLat / cosLat, 0.03);
			float contour = scanOverlayContour;

			float leadEdge = exp(-pow(dBehindDeg / 0.24, 2.0));
			vec3 leadCol = mix(vec3(0.58, 1.00, 0.76), vec3(0.96, 1.00, 0.94), contour);

			float ribbonFade = (dBehindDeg >= 0.0 && dBehindDeg <= 6.2)
				? pow(clamp(1.0 - dBehindDeg / 6.2, 0.0, 1.0), 1.85)
				: 0.0;
			vec3 ribbonCol = mix(vec3(0.16, 0.96, 0.50), vec3(0.72, 1.00, 0.84), contour);

			float wakeGrid = (dBehindDeg >= 0.0 && dBehindDeg <= 22.0)
				? pow(clamp(1.0 - dBehindDeg / 22.0, 0.0, 1.0), 1.65)
				: 0.0;
			float dLat1 = abs(fract(latDeg + 0.5) - 0.5);
			float dLat5 = abs(fract(latDeg * 0.2 + 0.5) - 0.5) * 5.0;
			float dLon1 = abs(fract(lonDeg + 0.5) - 0.5);
			float dLon5 = abs(fract(lonDeg * 0.2 + 0.5) - 0.5) * 5.0;
			float poleMeridianFade = smoothstep(85.0, 74.0, abs(latDeg));
			float latLine1 = 1.0 - smoothstep(0.0, max(degPerPxLat * 1.4, 0.055), dLat1);
			float latLine5 = 1.0 - smoothstep(0.0, max(degPerPxLat * 1.7, 0.085), dLat5);
			float lonLine1 = (1.0 - smoothstep(0.0, max(degPerPxLon * 1.4, 0.055), dLon1)) * poleMeridianFade;
			float lonLine5 = (1.0 - smoothstep(0.0, max(degPerPxLon * 1.7, 0.085), dLon5)) * poleMeridianFade;
			float minorGrid = max(latLine1, lonLine1);
			float majorGrid = max(latLine5, lonLine5);
			float gridIntensity = max(minorGrid * 0.42, majorGrid * 0.82) * wakeGrid * (0.65 + 0.85 * contour);
			vec3 gridCol = mix(vec3(0.12, 0.88, 0.45), vec3(0.65, 1.00, 0.82), contour);

			vec3 surveyHolo = leadCol * leadEdge * 1.15
				+ ribbonCol * ribbonFade * (0.34 + 0.26 * contour)
				+ gridCol * gridIntensity;
			frag_color.rgb = clamp(frag_color.rgb + surveyHolo * 0.75, 0.0, 1.0);
		}
	}
	if (enhanced && AtmoScanParams.z > 0.5) {
		float latDeg = scanOverlayLat * 90.0;
		float scanLatDeg = AtmoScanParams.y * 90.0;
		float dBehindDeg = latDeg - scanLatDeg;
		if (dBehindDeg > -0.35 && dBehindDeg < 22.5) {
			float lonDeg = scanOverlayLon * 57.2957795;
			float cosLat = max(cos(radians(latDeg)), 0.12);
			float degPerPxLat = max(scanOverlayFootprint * 57.2957795, 0.03);
			float degPerPxLon = max(degPerPxLat / cosLat, 0.03);
			float contour = scanOverlayContour;

			float leadEdge = exp(-pow(dBehindDeg / 0.24, 2.0));
			vec3 leadCol = mix(vec3(0.58, 0.94, 1.00), vec3(0.94, 0.99, 1.00), contour);

			float ribbonFade = (dBehindDeg >= 0.0 && dBehindDeg <= 6.2)
				? pow(clamp(1.0 - dBehindDeg / 6.2, 0.0, 1.0), 1.85)
				: 0.0;
			vec3 ribbonCol = mix(vec3(0.16, 0.78, 1.00), vec3(0.70, 0.96, 1.00), contour);

			float wakeGrid = (dBehindDeg >= 0.0 && dBehindDeg <= 22.0)
				? pow(clamp(1.0 - dBehindDeg / 22.0, 0.0, 1.0), 1.65)
				: 0.0;
			float dLat1 = abs(fract(latDeg + 0.5) - 0.5);
			float dLat5 = abs(fract(latDeg * 0.2 + 0.5) - 0.5) * 5.0;
			float dLon1 = abs(fract(lonDeg + 0.5) - 0.5);
			float dLon5 = abs(fract(lonDeg * 0.2 + 0.5) - 0.5) * 5.0;
			float poleMeridianFade = smoothstep(85.0, 74.0, abs(latDeg));
			float latLine1 = 1.0 - smoothstep(0.0, max(degPerPxLat * 1.4, 0.055), dLat1);
			float latLine5 = 1.0 - smoothstep(0.0, max(degPerPxLat * 1.7, 0.085), dLat5);
			float lonLine1 = (1.0 - smoothstep(0.0, max(degPerPxLon * 1.4, 0.055), dLon1)) * poleMeridianFade;
			float lonLine5 = (1.0 - smoothstep(0.0, max(degPerPxLon * 1.7, 0.085), dLon5)) * poleMeridianFade;
			float minorGrid = max(latLine1, lonLine1);
			float majorGrid = max(latLine5, lonLine5);
			float gridIntensity = max(minorGrid * 0.42, majorGrid * 0.82) * wakeGrid * (0.65 + 0.85 * contour);
			vec3 gridCol = mix(vec3(0.12, 0.68, 0.96), vec3(0.62, 0.92, 1.00), contour);

			vec3 atmoHolo = leadCol * leadEdge * 1.15
				+ ribbonCol * ribbonFade * (0.34 + 0.26 * contour)
				+ gridCol * gridIntensity;
			frag_color.rgb = clamp(frag_color.rgb + atmoHolo * 0.72, 0.0, 1.0);
		}
	}
	if (LightFlashParams.w > 0.002) {
		float flashNdotV = clamp(dot(normalize(varyingNormal), -normalize(varyingEyepos)), 0.0, 1.0);
		float flashFresnel = 0.28 + 0.95 * pow(1.0 - flashNdotV, 2.0);
		frag_color.rgb = clamp(frag_color.rgb + LightFlashParams.rgb * LightFlashParams.w * flashFresnel * 0.65, 0.0, 1.0);
	}
	if (abs(sceneExposure - 1.0) > 0.001) {
		vec3 lin = toLinear(clamp(frag_color.rgb, 0.0, 4.0)) * max(sceneExposure, 0.01);
		frag_color.rgb = toSRGB(lin / (vec3(1.0) + lin * 0.35));
	}
}
