// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "attributes.glsl"
#include "lib.glsl"
#include "basesphere_uniforms.glsl"
#include "rayleigh-lib.glsl"
#include "spotlights.glsl"

#define WATER_SHINE 16.0

uniform sampler2D texture0;
uniform sampler2D texture1;
uniform sampler2D densityLUT;
uniform sampler2D scatterLUT;
uniform sampler2D oceanTexA;
uniform sampler2D oceanTexB;
uniform sampler2D terrainRegolithTex;
uniform sampler2D terrainCliffTex;
uniform sampler2D terrainIceTex;
uniform int NumShadows;
in vec2 texCoord0;

in float dist;

in vec3 varyingEyepos;
in vec3 varyingNormal;
in vec3 objNormal;
in vec3 patchLocalPos;
in vec3 varyingObjX;
in vec3 varyingObjY;
in vec3 varyingObjZ;
in vec3 rawAlbedo;
in vec3 varyingInscatter;
in vec4 vertexColor;
in float vShoreDistM;

out vec4 frag_color;

uniform float PatchDetailFrequency;
uniform vec3 PatchTileOffset;
uniform vec3 PatchMacroOffset;
uniform vec4 WaterParams;
uniform float enhancedGraphics;
uniform float uTime;
uniform vec4 CloudWeather;
uniform vec3 LightningColor;
uniform vec4 IceParams;

#define detailScaleHi (PatchDetailFrequency * 4.0)
#define detailScaleLo (PatchDetailFrequency * 0.5)

float rgeoHash31(vec3 p)
{
	p = fract(p * 0.1031);
	p += dot(p, p.yzx + 33.33);
	return fract((p.x + p.y) * p.z);
}

float rgeoNoise3D(vec3 p)
{
	vec3 i = floor(p);
	vec3 f = fract(p);
	f = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);

	float n000 = rgeoHash31(i + vec3(0.0, 0.0, 0.0));
	float n100 = rgeoHash31(i + vec3(1.0, 0.0, 0.0));
	float n010 = rgeoHash31(i + vec3(0.0, 1.0, 0.0));
	float n110 = rgeoHash31(i + vec3(1.0, 1.0, 0.0));
	float n001 = rgeoHash31(i + vec3(0.0, 0.0, 1.0));
	float n101 = rgeoHash31(i + vec3(1.0, 0.0, 1.0));
	float n011 = rgeoHash31(i + vec3(0.0, 1.0, 1.0));
	float n111 = rgeoHash31(i + vec3(1.0, 1.0, 1.0));

	float nx00 = mix(n000, n100, f.x);
	float nx10 = mix(n010, n110, f.x);
	float nx01 = mix(n001, n101, f.x);
	float nx11 = mix(n011, n111, f.x);

	return mix(mix(nx00, nx10, f.y), mix(nx01, nx11, f.y), f.z);
}

float rgeoFbm3D(vec3 p)
{
	float sum = 0.0;
	float amp = 0.5;
	for (int i = 0; i < 3; ++i) {
		sum += amp * rgeoNoise3D(p);
		p = p * 2.12 + vec3(7.3, 13.7, 5.1);
		amp *= 0.5;
	}
	return sum * (1.0 / 0.875);
}

float rgeoPeriodicNoise3D(vec3 p, float period)
{
	vec3 fp = floor(p);
	vec3 f = p - fp;
	f = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);

	vec3 i0 = mod(fp, period);
	vec3 i1 = mod(i0 + 1.0, period);

	float n000 = rgeoHash31(vec3(i0.x, i0.y, i0.z));
	float n100 = rgeoHash31(vec3(i1.x, i0.y, i0.z));
	float n010 = rgeoHash31(vec3(i0.x, i1.y, i0.z));
	float n110 = rgeoHash31(vec3(i1.x, i1.y, i0.z));
	float n001 = rgeoHash31(vec3(i0.x, i0.y, i1.z));
	float n101 = rgeoHash31(vec3(i1.x, i0.y, i1.z));
	float n011 = rgeoHash31(vec3(i0.x, i1.y, i1.z));
	float n111 = rgeoHash31(vec3(i1.x, i1.y, i1.z));

	float nx00 = mix(n000, n100, f.x);
	float nx10 = mix(n010, n110, f.x);
	float nx01 = mix(n001, n101, f.x);
	float nx11 = mix(n011, n111, f.x);

	return mix(mix(nx00, nx10, f.y), mix(nx01, nx11, f.y), f.z);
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

	vec2 nAcc = vec2(0.0);
	vec2 baAcc = vec2(0.0);

	for (int k = 0; k < 3; ++k) {
		float wk = (k == 0) ? w.x : ((k == 1) ? w.y : w.z);
		if (wk < 0.025)
			continue;
		vec2 vk = (k == 0) ? v0 : ((k == 1) ? v1 : v2);
		vec2 vid = mod(vk, tilePeriod);
		float h0 = rgeoHash31(vec3(vid, 17.3));
		float h1 = rgeoHash31(vec3(vid, 53.7));
		float h2 = rgeoHash31(vec3(vid, 91.1));
		float ang = h0 * 6.2831853;
		float c = cos(ang);
		float s = sin(ang);
		mat2 rot = mat2(c, -s, s, c);

		vec2 ruv = rot * (uv - vk) + vec2(h1, h2);
		vec4 smp = textureGrad(tex, ruv, rot * duvdx, rot * duvdy);
		vec2 nTex = smp.rg * 2.0 - 1.0;
		vec2 nWorld = vec2(c * nTex.x - s * nTex.y, s * nTex.x + c * nTex.y);

		nAcc += nWorld * wk;
		baAcc += smp.ba * wk;
	}

	return vec4(nAcc * 0.5 + 0.5, baAcc);
}

vec4 sampleTriPlanarNoTile(sampler2D tex, vec3 wPos, vec3 dWdx, vec3 dWdy, vec3 tw, float invScale, float tilePeriod)
{
	vec4 acc = vec4(0.0);
	float wSum = 0.0;
	if (tw.x > 0.06) {
		acc += sampleTexNoTile(tex, wPos.yz * invScale, dWdx.yz * invScale, dWdy.yz * invScale, tilePeriod) * tw.x;
		wSum += tw.x;
	}
	if (tw.y > 0.06) {
		acc += sampleTexNoTile(tex, wPos.xz * invScale, dWdx.xz * invScale, dWdy.xz * invScale, tilePeriod) * tw.y;
		wSum += tw.y;
	}
	if (tw.z > 0.06) {
		acc += sampleTexNoTile(tex, wPos.xy * invScale, dWdx.xy * invScale, dWdy.xy * invScale, tilePeriod) * tw.z;
		wSum += tw.z;
	}
	return (wSum > 0.0) ? (acc / wSum) : vec4(0.5, 0.5, 0.5, 0.65);
}

vec4 evalIceSubsurfaceVolume(
	vec3 worldM, vec3 dWdx, vec3 dWdy, vec3 tw, vec3 parallaxStep,
	float strataWave, int iceQual, float nearFade, out vec2 midSubN)
{
	midSubN = vec2(0.0);

	vec2 uvBase, dPlane, duvdx, duvdy;
	const float invScale = 1.0 / 16.0;
	const float tilePeriod = 256.0;
	if (tw.x >= tw.y && tw.x >= tw.z) {
		uvBase = worldM.yz * invScale;
		dPlane = parallaxStep.yz * invScale;
		duvdx = dWdx.yz * invScale;
		duvdy = dWdy.yz * invScale;
	} else if (tw.y >= tw.z) {
		uvBase = worldM.xz * invScale;
		dPlane = parallaxStep.xz * invScale;
		duvdx = dWdx.xz * invScale;
		duvdy = dWdy.xz * invScale;
	} else {
		uvBase = worldM.xy * invScale;
		dPlane = parallaxStep.xy * invScale;
		duvdx = dWdx.xy * invScale;
		duvdy = dWdy.xy * invScale;
	}

	vec2 i = floor(uvBase);
	vec2 f = uvBase - i;
	vec2 v0 = i;
	vec2 v1 = i + vec2(1.0, 1.0);
	vec2 v2 = (f.x >= f.y) ? (i + vec2(1.0, 0.0)) : (i + vec2(0.0, 1.0));

	vec3 w = vec3(1.0 - max(f.x, f.y), min(f.x, f.y), abs(f.x - f.y));
	w = w * w * w;
	w /= max(w.x + w.y + w.z, 1e-5);

	// Cache up to 2 dominant simplex tile transforms once before marching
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
	float angA = rgeoHash31(vec3(vidA, 17.3)) * 6.2831853;
	float cA = cos(angA), sA = sin(angA);
	mat2 rotA = mat2(cA, -sA, sA, cA);
	vec2 offA = vec2(rgeoHash31(vec3(vidA, 53.7)), rgeoHash31(vec3(vidA, 91.1)));
	vec2 rdxA = rotA * duvdx;
	vec2 rdyA = rotA * duvdy;

	mat2 rotB = rotA;
	vec2 offB = offA;
	vec2 rdxB = rdxA;
	vec2 rdyB = rdyA;
	float cB = cA, sB = sA;
	if (activeCount > 1) {
		vec2 vidB = mod(vkB, tilePeriod);
		float angB = rgeoHash31(vec3(vidB, 17.3)) * 6.2831853;
		cB = cos(angB);
		sB = sin(angB);
		rotB = mat2(cB, -sB, sB, cB);
		offB = vec2(rgeoHash31(vec3(vidB, 53.7)), rgeoHash31(vec3(vidB, 91.1)));
		rdxB = rotB * duvdx;
		rdyB = rotB * duvdy;
	}

	int steps = (iceQual >= 4) ? 16 : ((iceQual == 3) ? 10 : 6);
	float zMax = (iceQual >= 4) ? 0.72 : ((iceQual == 3) ? 0.68 : 0.56);
	bool useSecondSimplex = (activeCount > 1) && ((iceQual >= 4) || (iceQual == 3 && wB > 0.08));
	float dz = zMax / float(steps);
	float stepUV = length(dPlane) * dz;
	float wallW = clamp(max(0.085, stepUV * 95.0), 0.085, 0.55);

	vec3 T = vec3(1.0);
	vec3 volCol = vec3(0.0);
	float crackAccum = 0.0;
	vec3 iceAbsorb = exp(-vec3(3.4, 1.05, 0.38) * dz);

	for (int s = 0; s < 16; ++s) {
		if (s >= steps)
			break;
		float depthT = (float(s) + 0.5) / float(steps);
		float z = depthT * zMax;

		// Subtle annual thermal banding without duplicating or shifting crack geometry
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

		// Invert crack SDF per simplex before blending -> solid continuous curtain wall with no boundary pinching
		wallHit *= nearFade;
		float stria = (iceQual >= 3 && wallHit > 0.02)
			? (0.78 + 0.44 * rgeoNoise3D(vec3((uvBase + dPlane * z) * 18.0, z * 4.5)))
			: 1.0;
		float cloudDens = smoothstep(0.32, 0.88, cloudVal) * nearFade;

		vec3 wallCol = (s == 0)
			? vec3(0.95, 0.98, 1.00)
			: mix(vec3(0.60, 0.90, 1.00), vec3(0.10, 0.54, 0.86), depthT);
		wallCol *= stria * (1.0 + 0.40 * strataPulse);

		vec3 cloudCol = mix(vec3(0.28, 0.68, 0.88), vec3(0.06, 0.34, 0.58), depthT);
		float cloudAmt = clamp(cloudDens * (0.28 + 0.28 * strataPulse + 0.36 * wallHit) + strataPulse * 0.10, 0.0, 0.75);

		float wallAlpha = wallHit * mix(0.76, 0.38, depthT);
		float stepAlpha = clamp(wallAlpha + cloudAmt * 0.48, 0.0, 0.94);
		vec3 stepScatter = wallCol * wallAlpha + cloudCol * (cloudAmt * 0.52);

		volCol += T * stepScatter;
		crackAccum += wallHit * (1.0 - depthT * 0.55) * (T.g * 0.75 + 0.25);
		T *= (1.0 - stepAlpha * 0.72) * iceAbsorb;
	}

	// Independent deep cobalt-blue frozen basal layer (.a cloud/clarity only, never .b cracks)
	vec2 pBasalA = (uvBase + dPlane * 0.85 - vkA) * 0.42;
	float basalCloud = textureGrad(terrainIceTex, rotA * pBasalA + offA + vec2(0.37, 0.61), rdxA * 0.42, rdyA * 0.42).a;
	vec3 basalCol = mix(vec3(0.010, 0.052, 0.145), vec3(0.025, 0.115, 0.245), smoothstep(0.25, 0.85, basalCloud));
	volCol += T * basalCol;
	return vec4(volCol, clamp(crackAccum * 0.28, 0.0, 1.8));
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

	// In Classic mode preserve legacy detailMul + pre-baked atmospheric inscattering.
	// In Enhanced mode apply crisp world-locked surface detail & micro-shading before adding varyingInscatter.
	vec4 baseColor = enhanced ? vertexColor : (vertexColor + vec4(varyingInscatter, 0.0));
	vec4 ambient = scene.ambient * baseColor * 0.f;
	vec4 final = enhanced ? baseColor : (detailMul * baseColor);

#ifdef ATMOSPHERE
	final = ambient + final;
#else
	// add extra brightness to atmosphere-less planetoids and dim stars
	final = ambient + final * 2.0;
#endif

	if (enhanced) {
		vec3 tnorm = normalize(varyingNormal);
		vec3 eyenorm = normalize(varyingEyepos);
		vec3 sDir = normalize(objNormal);
		vec3 eyeposScaled = varyingEyepos * geosphereInvRadius;
		vec3 radialUp = normalize(eyeposScaled - geosphereCenter);

		float metersPerViewUnit = geosphereRadius * geosphereInvRadius;
		float distMeters = dist * metersPerViewUnit;

		vec3 worldM = patchLocalPos * geosphereRadius + PatchTileOffset;
		vec3 worldMacroM = patchLocalPos * geosphereRadius + PatchMacroOffset;
		vec3 dWdx = dFdx(worldM);
		vec3 dWdy = dFdy(worldM);
		vec3 aDir = sDir * sDir;
		vec3 triW = aDir * aDir;
		triW /= max(triW.x + triW.y + triW.z, 1e-5);

		float macroFade = exp(-0.000018 * distMeters);
		float midFade = exp(-0.00008 * distMeters);
		float closeFade = exp(-0.00045 * distMeters);
		float microFade = exp(-0.0022 * distMeters);
		float fineFade = exp(-0.012 * distMeters);

		float waterMask = 0.0;
		float perturbedDistM = vShoreDistM;
		bool pureDeepOcean = false;
		float surfFoam = 0.0;
		float whitecap = 0.0;
		float waterTurb = 0.5;
		float slopeTaper = 1.0;
#ifdef TERRAIN_WITH_WATER
		pureDeepOcean = (vShoreDistM < -45.0);
		if (pureDeepOcean) {
			waterMask = 1.0;
		}
#endif

		float macroGrad = 0.5;
		float microDetail = 0.5;
		float triMacro = 0.0;
		float triMid = 0.0;
		float triClose = 0.0;
		float triMicro = 0.0;
		float triFine = 0.0;
		float cliffMask = 0.0;
		float screeMask = 0.0;
		float bumpMeters = 0.0;
		float triAlbedoMod = 1.0;
		vec3 triTint = vec3(1.0);
		vec2 texLandN = vec2(0.0);
		float texCavity = 0.65;
		float texMidB = 0.5;
		float lavaMask = 0.0;
		float charredRim = 0.0;
		float lavaTemp = 0.0;
		float lavaFine = 0.5;
		float lavaCrust = 0.5;
		float iceMask = 0.0;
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
		int iceQual = int(IceParams.w + 0.5);
		float iceSupport = (iceQual > 0) ? clamp(IceParams.x, 0.0, 1.0) : 0.0;
		float iceWorldBias = clamp(IceParams.y, 0.0, 1.0);
		float snowBias = clamp(IceParams.z, 0.0, 1.0);

		// Skip expensive 3D FBM & tri-planar land lookups on pure open-ocean pixels
		if (!pureDeepOcean) {
			macroGrad = rgeoFbm3D(sDir * 9.0);
			microDetail = rgeoFbm3D(sDir * 36.0 + vec3(macroGrad * 1.4));

			// Distance-gated 5-scale 3D quintic FBM geological detail
			triMacro = (macroFade > 0.001) ? (rgeoFbm3D(worldM * (1.0 / 680.0)) * 2.0 - 1.0) : 0.0;
			if (midFade > 0.001)
				triMid = rgeoFbm3D(worldM * (1.0 / 160.0) + vec3(triMacro * 0.65)) * 2.0 - 1.0;
			if (closeFade > 0.001)
				triClose = rgeoFbm3D(worldM * (1.0 / 28.0) + vec3(triMid * 0.65)) * 2.0 - 1.0;
			if (microFade > 0.001)
				triMicro = rgeoFbm3D(worldM * (1.0 / 5.5) + vec3(triClose * 0.75)) * 2.0 - 1.0;
			if (fineFade > 0.001)
				triFine = rgeoFbm3D(worldM * (1.0 / 1.15) + vec3(triMicro * 0.85)) * 2.0 - 1.0;

			// Physical surface slope & tri-planar multi-splat weights (cliffs, scree/talus, flat regolith)
			float slope = 1.0 - clamp(dot(tnorm, radialUp), 0.0, 1.0);
#ifdef TERRAIN_WITH_WATER
			slopeTaper = 1.0 - smoothstep(0.06, 0.24, slope);
			if (vShoreDistM < 65.0) {
				float shoreMacroM = (rgeoNoise3D(worldM * (1.0 / 320.0)) - 0.5) * 18.0;
				float shoreMidM = (rgeoNoise3D(worldM * (1.0 / 85.0) + vec3(11.3, 5.7, 3.1)) - 0.5) * 4.2;
				float shoreRangeFade = exp(-abs(vShoreDistM) * 0.025);
				perturbedDistM = vShoreDistM + (shoreMacroM * (0.35 + 0.65 * macroFade) + shoreMidM * midFade) * slopeTaper * shoreRangeFade;
			}
			float aaWidth = max(fwidth(perturbedDistM) * 1.35, 0.32);
			waterMask = 1.0 - smoothstep(-aaWidth, aaWidth, perturbedDistM);
#endif
			cliffMask = smoothstep(0.10, 0.34, slope) * (1.0 - waterMask);
			screeMask = smoothstep(0.03, 0.14, slope) * (1.0 - cliffMask) * (1.0 - waterMask);

			// Detect icy / snowy terrain from raw vertex albedo (gated by IceParams.x so hot/dry rocks stay matte)
			float cMax = max(max(rawAlbedo.r, rawAlbedo.g), rawAlbedo.b);
			float cMin = min(min(rawAlbedo.r, rawAlbedo.g), rawAlbedo.b);
			float sat = (cMax > 0.001) ? (cMax - cMin) / cMax : 0.0;
			float lum = dot(rawAlbedo, vec3(0.2126, 0.7152, 0.0722));
			float coolBias = clamp((rawAlbedo.b - rawAlbedo.r) * 2.5 + 0.5, 0.0, 1.0);
			float lumLo = mix(0.46, 0.28, iceWorldBias);
			float lumHi = mix(0.76, 0.62, iceWorldBias);
			float satHi = mix(0.36, 0.48, iceWorldBias);
			iceMask = smoothstep(lumLo, lumHi, lum) * (1.0 - smoothstep(0.16, satHi, sat)) * (0.80 + 0.20 * coolBias) * iceSupport * (1.0 - waterMask);

			float strata = clamp(0.5 + triMacro * 0.25 + triMid * 0.25 + (macroGrad - 0.5) * 0.35, 0.0, 1.0);
			float rockRidge = 1.0 - abs(triClose) * 1.4;
			float microRidge = 1.0 - abs(triMicro) * 1.3;
			float rockBias = clamp(cliffMask + screeMask * 0.65, 0.0, 1.0);

			const vec4 kDefaultTriTex = vec4(0.5, 0.5, 0.5, 0.65);
			vec4 texMacro = kDefaultTriTex;
			vec4 texMid = kDefaultTriTex;
			vec4 texNear = kDefaultTriTex;
			bool doRock = (rockBias > 0.02);
			bool doRegolith = (iceMask < 0.95);
			if (doRegolith && midFade > 0.001) {
				vec4 regMacro = sampleTriPlanarNoTile(terrainRegolithTex, worldM, dWdx, dWdy, triW, 1.0 / 64.0, 64.0);
				texMacro = doRock ? mix(regMacro, sampleTriPlanarNoTile(terrainCliffTex, worldM, dWdx, dWdy, triW, 1.0 / 64.0, 64.0), rockBias) : regMacro;
			}
			if (doRegolith && closeFade > 0.001) {
				vec4 regMid = sampleTriPlanarNoTile(terrainRegolithTex, worldM, dWdx, dWdy, triW, 1.0 / 16.0, 256.0);
				texMid = doRock ? mix(regMid, sampleTriPlanarNoTile(terrainCliffTex, worldM, dWdx, dWdy, triW, 1.0 / 16.0, 256.0), rockBias) : regMid;
			}
			if (doRegolith && microFade > 0.001) {
				vec4 regNear = sampleTriPlanarNoTile(terrainRegolithTex, worldM, dWdx, dWdy, triW, 1.0 / 4.0, 1024.0);
				texNear = doRock ? mix(regNear, sampleTriPlanarNoTile(terrainCliffTex, worldM, dWdx, dWdy, triW, 1.0 / 4.0, 1024.0), rockBias) : regNear;
			}
			texMidB = texMid.b;
			texLandN = (texMacro.rg * 2.0 - 1.0) * 0.22 * midFade
				+ (texMid.rg * 2.0 - 1.0) * 0.72 * closeFade
				+ (texNear.rg * 2.0 - 1.0) * 0.85 * microFade;
			float texDetail = (texMacro.b - 0.5) * 0.30 * midFade
				+ (texMid.b - 0.5) * 0.78 * closeFade
				+ (texNear.b - 0.5) * 0.65 * microFade;
			texCavity = mix(0.65, mix(mix(texMacro.a, texMid.a, closeFade * 0.65), texNear.a, microFade * 0.55), midFade);

			bumpMeters = (triMacro * 12.0 * macroFade + triMid * 3.6 * midFade + triClose * 1.10 * closeFade + triMicro * 0.32 * microFade + triFine * 0.09 * fineFade) *
				(0.82 + 0.55 * screeMask + 0.85 * cliffMask) +
				(rockRidge * 0.55 * closeFade + microRidge * 0.18 * microFade) * rockBias +
				(strata - 0.5) * 0.9 * cliffMask * midFade;

			float detailSigned = triMacro * 0.12 * macroFade + triMid * 0.15 * midFade + triClose * 0.16 * closeFade +
				triMicro * 0.11 * microFade + triFine * 0.08 * fineFade * (1.0 - rockBias * 0.35) +
				texDetail +
				(rockRidge * 0.09 * closeFade + microRidge * 0.07 * microFade) * rockBias;
			float cliffStrataDelta = (strata - 0.5) * 0.18 * cliffMask * midFade;
			float creviceAO = mix(1.0, 0.84, smoothstep(0.10, 0.85, -triMid) * midFade) * mix(0.70, 1.12, texCavity);
			triAlbedoMod = clamp((1.0 + detailSigned + cliffStrataDelta) * creviceAO, 0.38, 1.62);

			vec3 cliffBedrockTint = mix(vec3(0.68, 0.69, 0.74), vec3(1.02, 0.92, 0.82), strata);
			vec3 hollowSoilTint = mix(vec3(0.88, 0.86, 0.78), vec3(1.08, 1.02, 0.92), clamp(triClose * 0.5 + 0.5, 0.0, 1.0));
			triTint = mix(hollowSoilTint, cliffBedrockTint, clamp(cliffMask * 0.88 + screeMask * 0.48, 0.0, 1.0) * midFade);

			if (iceMask > 0.015) {
				const vec4 kDefaultIceTex = vec4(0.5, 0.5, 1.0, 0.5);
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
					0.5 + (iceTexMacro.a - 0.5) * 0.50 * midFade + (iceTexMid.a - 0.5) * 0.55 * closeFade + (iceTexNear.a - 0.5) * 0.25 * microFade,
					0.0, 1.0);
				float cMacro = (1.0 - smoothstep(0.02, 0.14, iceTexMacro.b)) * midFade;
				float cMid = (1.0 - smoothstep(0.02, 0.11, iceTexMid.b)) * closeFade;
				float cNear = (1.0 - smoothstep(0.015, 0.08, iceTexNear.b)) * microFade;
				crackSurf = clamp(cMacro * 0.25 + cMid * 0.72 + cNear * 0.55, 0.0, 1.0);

				// 131 km macro-periodic + 4096 m detail snow distribution (eliminates 2 km altitude grid repetition)
				float snowContinent = rgeoPeriodicNoise3D(worldMacroM * (16.0 / 131072.0), 16.0) * 0.54
					+ rgeoPeriodicNoise3D(worldMacroM * (47.0 / 131072.0), 47.0) * 0.46;
				float snowMacroMid = (iceQual >= 2 && macroFade > 0.001)
					? (rgeoPeriodicNoise3D(worldMacroM * (139.0 / 131072.0), 139.0) * 0.56 + rgeoPeriodicNoise3D(worldMacroM * (409.0 / 131072.0), 409.0) * 0.44)
					: 0.5;
				float snowMid = (midFade > 0.001)
					? (rgeoPeriodicNoise3D(worldM * (37.0 / 4096.0), 37.0) * 0.58 + rgeoPeriodicNoise3D(worldM * (113.0 / 4096.0), 113.0) * 0.42)
					: 0.5;
				float snowFine = (iceQual >= 2 && closeFade > 0.001)
					? (rgeoPeriodicNoise3D(worldM * (353.0 / 4096.0), 353.0) * 0.58 + rgeoPeriodicNoise3D(worldM * (1024.0 / 4096.0), 1024.0) * 0.42)
					: 0.5;
				float snowPowder = (iceQual >= 3 && microFade > 0.001)
					? (rgeoPeriodicNoise3D(worldM * (1024.0 / 4096.0), 1024.0) * 0.55 + rgeoPeriodicNoise3D(worldM * (2048.0 / 4096.0), 2048.0) * 0.45)
					: 0.5;
				strataWave = (snowFine - 0.5) * 0.35;

				snowFieldNoise = 0.5
					+ 0.22 * (macroGrad * 2.0 - 1.0)
					+ 0.34 * (snowContinent * 2.0 - 1.0)
					+ 0.22 * (snowMacroMid * 2.0 - 1.0) * macroFade
					+ 0.18 * (snowMid * 2.0 - 1.0) * midFade
					+ 0.14 * (snowFine * 2.0 - 1.0) * closeFade
					+ 0.09 * (snowPowder * 2.0 - 1.0) * microFade;
				float slopeShed = cliffMask * 0.32 + screeMask * 0.10;
				float snowThreshold = 1.0 - snowBias + slopeShed;
				snowCover = smoothstep(snowThreshold - 0.14, snowThreshold + 0.14, snowFieldNoise);
				frostEdge = smoothstep(snowThreshold - 0.24, snowThreshold - 0.04, snowFieldNoise) * (1.0 - snowCover);
				snowMask = iceMask * snowCover;
				clearIceMask = iceMask * (1.0 - snowCover);

				iceTopTexN = (iceTexMacro.rg * 2.0 - 1.0) * 0.26 * midFade
					+ (iceTexMid.rg * 2.0 - 1.0) * 0.48 * closeFade
					+ (iceTexNear.rg * 2.0 - 1.0) * 0.32 * microFade;
				snowTexN = (iceTexMacro.rg * 2.0 - 1.0) * 0.22 * midFade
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
				float rawLava = smoothstep(0.38, 0.72, rawAlbedo.r)
					* (1.0 - smoothstep(0.06, 0.18, rawAlbedo.g))
					* (1.0 - smoothstep(0.06, 0.18, rawAlbedo.b))
					* (1.0 - waterMask);
				if (rawLava > 0.01) {
					float lavaEdgeFade = exp(-0.00004 * distMeters);
					float lavaDetailFade = exp(-0.00012 * distMeters);
					float edgeN = (lavaEdgeFade > 0.02)
						? (rgeoFbm3D(worldM * 0.0085) * 0.58 + rgeoFbm3D(worldM * 0.036) * 0.42)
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
							float orbPlates = rgeoFbm3D(sDir * 24.0 + vec3(macroGrad * 1.2));
							float orbRifts = rgeoFbm3D(sDir * 58.0 + vec3(orbPlates * 1.4));
							float orbFissures = pow(1.0 - abs(orbRifts * 2.0 - 1.0), 2.8) * 0.85
								+ pow(1.0 - abs(orbPlates * 2.0 - 1.0), 2.4) * 0.35;
							orbBaseTemp = clamp(orbFissures * (0.55 + 0.45 * interior) + interior * 0.28 - smoothstep(0.50, 0.82, orbPlates) * 0.38, 0.0, 0.95);
						}
						float detailedTemp = orbBaseTemp;
						if (lavaDetailFade > 0.02) {
							vec3 flowP = worldM * 0.016 + vec3(uTime * 0.020, 0.0, -uTime * 0.014);
							float warp = rgeoFbm3D(flowP * 0.65) * 1.5;
							lavaCrust = rgeoFbm3D(flowP + vec3(warp, -warp * 0.7, warp * 0.5));
							lavaFine = rgeoFbm3D(worldM * 0.088 + vec3(uTime * 0.032, 0.0, -uTime * 0.024));
							float cracks = pow(1.0 - abs(lavaCrust * 2.0 - 1.0), 3.0) * 0.85 + pow(1.0 - abs(lavaFine * 2.0 - 1.0), 3.8) * 0.45;
							float pulse = 0.90 + 0.10 * sin(uTime * 0.65 + lavaCrust * 6.2831);
							detailedTemp = clamp((cracks * (0.80 + 0.45 * interior) + interior * 0.48 - smoothstep(0.54, 0.84, lavaCrust) * 0.44) * pulse, 0.0, 1.0);

							float plateBump = (smoothstep(0.35, 0.72, lavaCrust) * 1.4 - cracks * 0.8) * closeFade;
							bumpMeters = mix(bumpMeters, plateBump, lavaMask * 0.85 * lavaDetailFade);
						} else {
							lavaCrust = 0.5;
							lavaFine = 0.5;
						}
						lavaTemp = mix(orbBaseTemp, detailedTemp, lavaDetailFade);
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

				float waveBlend = exp(-0.000035 * distMeters);
				float nearBlend = exp(-0.003 * distMeters);

				vec3 wavePerturb = vec3(0.0);
				float texH = 0.0;
				float foamField = 0.0;
				float wSum = 0.0;

				if (triW.x > 0.02) {
					vec2 pN;
					float pH, pFoam;
					sampleOceanPlane(worldM.yz, dWdx.yz, dWdy.yz, wt, nearBlend, waterQual, pN, pH, pFoam);
					wavePerturb += (varyingObjY * pN.x + varyingObjZ * pN.y) * triW.x;
					texH += pH * triW.x;
					foamField += pFoam * triW.x;
					wSum += triW.x;
				}
				if (triW.y > 0.02) {
					vec2 pN;
					float pH, pFoam;
					sampleOceanPlane(worldM.xz, dWdx.xz, dWdy.xz, wt, nearBlend, waterQual, pN, pH, pFoam);
					wavePerturb += (varyingObjX * pN.x + varyingObjZ * pN.y) * triW.y;
					texH += pH * triW.y;
					foamField += pFoam * triW.y;
					wSum += triW.y;
				}
				if (triW.z > 0.02) {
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

				if (!pureDeepOcean && vShoreDistM < 65.0) {
					perturbedDistM += (texH - 0.5) * 0.55 * midFade * slopeTaper;
					float aaSwash = max(fwidth(perturbedDistM) * 1.35, 0.32);
					waterMask = 1.0 - smoothstep(-aaSwash, aaSwash, perturbedDistM);
				}

				float waterDepthM = max(-perturbedDistM, 0.0);
				float shallowWaveTaper = smoothstep(0.0, 0.50, waterDepthM);
				wavePerturb -= tnorm * dot(wavePerturb, tnorm);
				float normalStrength = (0.78 + 0.32 * nearBlend) * clamp(0.55 + 0.55 * wTurb, 0.35, 1.85) * waveBlend * shallowWaveTaper;
				waterSurfNorm = normalize(tnorm + wavePerturb * normalStrength);

				float wOrbital = (waterQual >= 2 && waveBlend < 0.92)
					? rgeoNoise3D(sDir * 160.0 + vec3(uTime * 0.07, -uTime * 0.05, uTime * 0.04))
					: texH;
				waterTurb = mix(wOrbital, clamp(0.5 + (texH - 0.5) * clamp(0.75 + 0.45 * wTurb, 0.5, 1.6), 0.0, 1.0), waveBlend);

				whitecap = clamp((foamField - 0.12) * 1.45 * clamp(wCapScale, 0.0, 1.85), 0.0, 1.0) * waveBlend * waterMask;

				// Soft organic coastal foam on breaking swells (fades to zero right at the water's edge)
				float shoreBand = smoothstep(0.08, 0.55, waterDepthM) * (1.0 - smoothstep(1.1, 4.2, waterDepthM)) * slopeTaper;
				float surfDetail = smoothstep(0.46, 0.76, texH * 0.65 + (rgeoNoise3D(worldM * (1.0 / 18.0)) - 0.5) * 0.35 + 0.18);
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
		vec3 lTan = vec3(1.0, 0.0, 0.0);
		vec3 lBitan = vec3(0.0, 1.0, 0.0);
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

		vec3 iceTopNorm = landNorm;
		vec3 iceInnerNorm = landNorm;
		vec3 snowNorm = landNorm;
		if (iceMask > 0.015) {
			iceTopNorm = normalize(tnorm - surfGrad * (0.03 * surfGradFade) + (lTan * iceTopTexN.x + lBitan * iceTopTexN.y) * (0.10 * texNormFade));
			iceInnerNorm = iceTopNorm;
			snowNorm = normalize(tnorm - surfGrad * (0.42 * surfGradFade) + (lTan * snowTexN.x + lBitan * snowTexN.y) * (0.68 * texNormFade));
			landNorm = normalize(mix(landNorm, mix(iceTopNorm, snowNorm, snowCover), iceMask));
		}
		vec3 surfNorm = normalize(mix(landNorm, waterSurfNorm, waterMask));

		// Volumetric front-to-back subsurface ray-march: 3D fracture walls, internal frost clouds & annual freeze-thaw strata
		vec3 subsurfaceCrackLinear = vec3(0.0);
		float crackDensity = 0.0;
		if (iceMask > 0.015 && (clearIceMask + frostEdge * 0.65) > 0.01) {
			vec3 refrDir = refract(eyenorm, iceTopNorm, 1.0 / 1.31);
			vec3 refrObj = vec3(dot(refrDir, varyingObjX), dot(refrDir, varyingObjY), dot(refrDir, varyingObjZ));
			vec3 parallaxStep = refrObj / max(-dot(refrDir, iceTopNorm), 0.30);

			float crackNearFade = (iceQual >= 4)
				? exp(-0.0028 * distMeters)
				: ((iceQual == 3) ? exp(-0.0048 * distMeters) : ((iceQual == 2) ? exp(-0.0095 * distMeters) : 0.0));
			vec2 midSubN = vec2(0.0);
			vec3 distIceFallback = vec3(0.008, 0.046, 0.135) + vec3(0.28, 0.58, 0.80) * crackSurf * 0.42;
			vec4 volRes = vec4(distIceFallback, crackSurf * 0.45);
			if (iceQual >= 2 && crackNearFade > 0.015) {
				volRes = evalIceSubsurfaceVolume(worldM, dWdx, dWdy, triW, parallaxStep, strataWave, iceQual, crackNearFade, midSubN);
				volRes.rgb = mix(distIceFallback, volRes.rgb, smoothstep(0.015, 0.14, crackNearFade));
				iceInnerNorm = normalize(tnorm - surfGrad * (0.16 * surfGradFade) + (lTan * midSubN.x + lBitan * midSubN.y) * (0.68 * texNormFade));
			}
			float macroVein = pow(1.0 - abs(snowFieldNoise * 2.0 - 1.0), 5.5) * 0.35 * (1.0 - closeFade * 0.6)
				+ pow(1.0 - abs(microDetail * 2.0 - 1.0), 6.0) * (1.0 - macroFade) * (0.20 + 0.30 * iceWorldBias);

			float iceClarity = (1.0 - frostEdge * 0.45) * clamp(clearIceMask + frostEdge * 0.55, 0.0, 1.0);
			subsurfaceCrackLinear = (volRes.rgb + vec3(0.18, 0.50, 0.82) * macroVein * 0.25) * iceClarity;
			crackDensity = clamp((volRes.a + crackSurf * 0.55 + macroVein * 0.25) * iceClarity, 0.0, 1.8);
		}

		// Enrich surface contrast & tri-planar mineral color gradients on land; deep turbulent ocean on water
		float orbitalContrast = mix(0.86, 1.16, clamp(macroGrad * 0.55 + microDetail * 0.45, 0.0, 1.0));
		float contrastMod = mix(1.0, orbitalContrast, mix(0.35, 1.0, 1.0 - macroFade)) * triAlbedoMod;
		vec3 mineralTint = mix(vec3(0.94, 0.97, 1.03), vec3(1.04, 0.98, 0.93), macroGrad) * triTint;
		vec3 icyLift = mix(vec3(1.0), vec3(0.90, 0.98, 1.12), iceMask * 0.55);
		vec3 landColor = final.rgb * contrastMod * mineralTint * icyLift;
		// Multi-tone natural soil, gravel pebbles, and weathered stone breakup (eliminates flat monochrome plains)
		float earthLum = dot(landColor, vec3(0.32, 0.48, 0.20));
		float dryCrevice = clamp((1.0 - texCavity) * 0.75 + smoothstep(0.20, 0.80, -triClose * 0.5 + 0.5) * 0.30, 0.0, 0.72);
		float gravelFleck = smoothstep(0.54, 0.86, texMidB) * closeFade * 0.52;
		vec3 dustyEarth = vec3(earthLum * 1.12, earthLum * 0.90, earthLum * 0.64);
		vec3 weatheredStone = vec3(earthLum * 0.96, earthLum * 0.94, earthLum * 0.88);
		float coverFade = (1.0 - iceMask) * (1.0 - waterMask) * midFade;
		landColor = mix(landColor, dustyEarth, dryCrevice * coverFade * 0.72);
		landColor = mix(landColor, weatheredStone, gravelFleck * coverFade * 0.65);

#if (NUM_LIGHTS > 0)
		// Per-pixel directional micro-relief shading on sunlit land
		vec3 L0 = normalize(uLight[0].position.xyz);
		float nBase = max(dot(tnorm, L0), 0.0);
		float nSurf = max(dot(landNorm, L0), 0.0);
		float microShade = mix(1.0, clamp((nSurf + 0.04) / (nBase + 0.04), 0.35, 1.68), smoothstep(0.005, 0.06, nBase) * (1.0 - waterMask));
		landColor *= microShade;
#endif
		float cavityShade = mix(1.0,
			clamp(0.78 + 0.22 * dot(landNorm, radialUp) + (triClose * 0.10 + triMicro * 0.11 + triFine * 0.10) * closeFade, 0.62, 1.24),
			(1.0 - waterMask) * midFade);
		landColor *= cavityShade;

#ifdef TERRAIN_WITH_LAVA
		// Suppress bright vertex-yellow diffuse inside molten basins & charred shorelines in favor of dark cooled basalt
		float landLum = dot(landColor, vec3(0.2126, 0.7152, 0.0722));
		vec3 cooledBasalt = vec3(max(landLum * 0.075, 0.003), max(landLum * 0.070, 0.003), max(landLum * 0.072, 0.0035)) * triAlbedoMod;
		landColor = mix(landColor, cooledBasalt, clamp(lavaMask + charredRim * 0.82, 0.0, 1.0));
#endif

#ifdef ATMOSPHERE
		float cloudShade = clamp(CloudWeather.x * CloudWeather.z, 0.0, 1.0);
		float stormShade = clamp(CloudWeather.y * CloudWeather.z, 0.0, 1.0);
		float lightningPulse = clamp(CloudWeather.w, 0.0, 1.0);
#else
		float cloudShade = 0.0;
		float stormShade = 0.0;
		float lightningPulse = 0.0;
#endif
		float landCloudAtten = 1.0 - cloudShade * (0.52 + 0.24 * stormShade);
		landColor *= landCloudAtten;
		vec3 lCol = (dot(LightningColor, LightningColor) > 0.001) ? LightningColor : vec3(0.76, 0.88, 1.0);
		landColor += lCol * 0.30 * lightningPulse * (0.04 + 0.08 * clamp(dot(landNorm, radialUp), 0.0, 1.0));

		// Soft wet-sand transition along the physical-meter shoreline (used both on beach & shallow seabed)
		float dampFactor = 0.0;
#ifdef TERRAIN_WITH_WATER
		if (!pureDeepOcean) {
			dampFactor = smoothstep(3.0, -0.25, perturbedDistM) * slopeTaper;
			landColor = mix(landColor, landColor * vec3(0.58, 0.56, 0.52), dampFactor);
		}
#endif

		// Deep ocean color + true reflected sky-dome colors via Rayleigh+Mie LUT along reflect(eyenorm, surfNorm)
		vec3 oceanColor = vec3(0.0);
		if (waterMask > 0.005) {
			float NdotVWater = clamp(dot(surfNorm, -eyenorm), 0.0, 1.0);
			float omw = 1.0 - NdotVWater;
			float omw2 = omw * omw;
			float waterFresnel = 0.03 + 0.97 * (omw2 * omw2);
			vec3 waterReflDir = reflect(eyenorm, surfNorm);
			// Lift grazing wave-trough reflections slightly above local tangent plane so rays never plunge underground
			vec3 skyReflDir = normalize(waterReflDir + radialUp * max(0.018 - dot(waterReflDir, radialUp), 0.0));
			vec3 P = eyeposScaled - geosphereCenter;
			vec3 pSurf = radialUp * max(length(P), 1.0001);

			vec3 skyReflCol = vec3(0.0);
			vec3 oceanBodyLight = vec3(0.0);
			vec3 cloudReflLit = vec3(0.0);
#if (NUM_LIGHTS > 0)
			const float kAU = 149598000000.0;
			for (int i = 0; i < NUM_LIGHTS; ++i) {
				vec3 L = normalize(uLight[i].position.xyz);
				float sunElev = dot(radialUp, L);
				float uneclipsed = clamp(calcUneclipsed(eclipse, NumShadows, radialUp, L), 0.0, 1.0);
				vec3 lightPosAU = uLight[i].position.xyz / kAU;
				float skyIntensity = 1.0 / max(dot(lightPosAU, lightPosAU), 1e-6);
				float surfIntensity = 1.0 / max(length(lightPosAU), 1e-4);

				vec3 linearStarCol = toLinear(uLight[i].diffuse.rgb);
#ifdef ATMOSPHERE
				skyReflCol += calculateReflectedSkyColor(pSurf, skyReflDir, L, linearStarCol, densityLUT, scatterLUT) * skyIntensity * 20.0 * uneclipsed;
				vec3 surfTrans = calculateRayTransmittance(pSurf, L, scatterLUT);
				float bodyElev = pow(smoothstep(-0.005, 0.42, sunElev), 1.85);
				oceanBodyLight += linearStarCol * surfTrans * bodyElev * surfIntensity * uneclipsed;
				float cDay = smoothstep(-0.06, 0.24, sunElev) * (0.12 + 0.88 * pow(max(sunElev, 0.0), 0.80));
				float cTw = exp(-pow((sunElev - 0.015) * 9.5, 2.0)) * smoothstep(-0.08, 0.02, sunElev);
				cloudReflLit += (linearStarCol * cDay + vec3(0.85, 0.34, 0.12) * max(max(linearStarCol.r, linearStarCol.g), linearStarCol.b) * cTw * 0.22) * uneclipsed;
#else
				oceanBodyLight += linearStarCol * pow(smoothstep(-0.01, 0.40, sunElev), 1.75) * surfIntensity * uneclipsed;
#endif
			}
#else
			skyReflCol = toLinear(atmosColor.rgb) * 0.20;
			oceanBodyLight = vec3(0.20);
			cloudReflLit = vec3(0.20);
#endif
			vec3 nightSkyFloor = vec3(0.0008, 0.0014, 0.0026);
			vec3 finalSkyRefl = max(skyReflCol, nightSkyFloor);
			vec3 overcastCloudRefl = max(
				mix(vec3(0.055, 0.068, 0.088), vec3(0.024, 0.030, 0.042), stormShade) * cloudReflLit,
				nightSkyFloor * 0.65);
			finalSkyRefl = mix(finalSkyRefl, overcastCloudRefl, clamp(cloudShade * (0.82 + 0.14 * stormShade), 0.0, 0.95));
			finalSkyRefl += lCol * 0.78 * lightningPulse * 0.22;

			vec3 deepOcean = mix(vec3(0.006, 0.036, 0.110), vec3(0.003, 0.018, 0.042), clamp(cloudShade * 0.72 + stormShade * 0.28, 0.0, 1.0));
			vec3 crestOcean = mix(vec3(0.018, 0.095, 0.175), vec3(0.009, 0.038, 0.065), clamp(cloudShade * 0.72 + stormShade * 0.28, 0.0, 1.0));
			float turbidity = clamp((waterTurb - 0.28) * 1.9, 0.0, 1.0);
			float overcastAtten = 1.0 - cloudShade * (0.62 + 0.18 * stormShade);
			vec3 oceanBase = mix(deepOcean, crestOcean, turbidity) * (oceanBodyLight * overcastAtten + finalSkyRefl * 0.08 + vec3(0.0008));

			// Beer-Lambert shallow-water seabed translucency (0..3.5 m) & smooth swash-film Fresnel taper
			float waterDepthM = max(-perturbedDistM, 0.0);
			float depthOpacity = 1.0 - exp(-waterDepthM * 0.95);
			vec3 seabedThroughWater = landColor * mix(vec3(0.92, 0.95, 0.96), vec3(0.45, 0.68, 0.75), depthOpacity);
			vec3 waterBodyColor = mix(seabedThroughWater, oceanBase, depthOpacity);
			float filmTaper = smoothstep(0.0, 0.35, waterDepthM);
			float reflMix = clamp(waterFresnel * (0.28 + 0.72 * filmTaper) * 0.94, 0.03, 0.96);

			oceanColor = mix(waterBodyColor, finalSkyRefl, reflMix);
			vec3 foamLit = oceanBodyLight * overcastAtten * 0.95 + finalSkyRefl * 0.30 + vec3(0.0012);
			vec3 foamBase = vec3(0.86, 0.91, 0.95) * foamLit;
			oceanColor = mix(oceanColor, foamBase, surfFoam * 0.82);
			oceanColor += lCol * 0.80 * lightningPulse * (0.04 + 0.22 * waterFresnel + 0.10 * surfFoam);
		}

		// Hemispherical sky-dome diffuse bounce so snow stays crisp white under overcast skies while staying dark at night
		vec3 skyHemiLit = vec3(0.0);
#if (NUM_LIGHTS > 0)
		for (int i = 0; i < NUM_LIGHTS; ++i) {
			vec3 L = normalize(uLight[i].position.xyz);
			float sunElev = dot(radialUp, L);
			float unecl = clamp(calcUneclipsed(eclipse, NumShadows, radialUp, L), 0.0, 1.0);
			float dayGate = smoothstep(-0.10, 0.22, sunElev) * (0.18 + 0.82 * pow(max(sunElev, 0.0), 0.70));
			vec3 lightPosAU = uLight[i].position.xyz / 149598000000.0;
			float surfInt = 1.0 / max(length(lightPosAU), 1e-4);
			skyHemiLit += toLinear(uLight[i].diffuse.rgb) * dayGate * surfInt * unecl;
		}
#else
		skyHemiLit = vec3(0.18);
#endif

		// Snow surface polish: crisp clean white snow (direct + hemispherical sky diffuse), cool blue hollow shadows & frost rim
		if (snowMask > 0.01) {
			float snowHollow = clamp(0.5 + (iceDriftMask - 0.5) * 0.65 + (icePlateTone - 0.5) * 0.25, 0.0, 1.0);
			vec3 snowShadowTint = mix(vec3(0.74, 0.86, 1.00), vec3(1.04, 1.06, 1.08), snowHollow);
			vec3 rawLin = max(toLinear(clamp(rawAlbedo, 0.0, 1.0)), vec3(0.02));
			vec3 directRatio = clamp(landColor / rawLin, vec3(0.0), vec3(2.2));
			vec3 cleanSnow = vec3(0.88, 0.94, 1.00) * (directRatio + skyHemiLit * (0.30 - 0.08 * cloudShade));
			vec3 snowBase = mix(landColor, cleanSnow, 0.88 * closeFade + 0.55 * (1.0 - closeFade));
			float NdotVSnow = clamp(dot(snowNorm, -eyenorm), 0.0, 1.0);
			float snowRim = pow(1.0 - NdotVSnow, 3.2) * 0.14;
			vec3 snowPolished = snowBase * snowShadowTint + vec3(0.78, 0.88, 1.0) * snowRim * clamp(dot(snowNorm, radialUp) * 0.5 + 0.5, 0.2, 1.0);
			landColor = mix(landColor, snowPolished, snowMask);
		}

		// Crisp white snow dusting on snowy rocky flats & hollows (ice worlds)
		if (iceQual > 0 && iceWorldBias > 0.45 && (1.0 - iceMask) > 0.02 && (1.0 - waterMask) > 0.02) {
			float rockSnowN = rgeoPeriodicNoise3D(worldMacroM * (139.0 / 131072.0), 139.0) * 0.55
				+ rgeoPeriodicNoise3D(worldM * (113.0 / 4096.0), 113.0) * 0.45;
			float rockySnow = smoothstep(0.46, 0.72, rockSnowN + (macroGrad - 0.5) * 0.30 - cliffMask * 0.42)
				* clamp((iceWorldBias - 0.45) / 0.35, 0.0, 1.0) * (1.0 - waterMask) * (1.0 - iceMask);
			if (rockySnow > 0.01) {
				vec3 rawLin = max(toLinear(clamp(rawAlbedo, 0.0, 1.0)), vec3(0.02));
				vec3 directRatio = clamp(landColor / rawLin, vec3(0.0), vec3(2.2));
				vec3 cleanRockSnow = vec3(0.86, 0.92, 1.00) * (directRatio + skyHemiLit * (0.26 - 0.07 * cloudShade));
				landColor = mix(landColor, cleanRockSnow, rockySnow * 0.85);
			}
		}

		// Clear-ice translucent body, volumetric 3D fracture walls & dual-layer reflections (crisp sky/cloud mirror + airless cryo-horizon)
		float iceFresnelTop = 0.0;
		float iceTransmit = 0.0;
		if (iceMask > 0.015 && (clearIceMask + frostEdge * 0.45) > 0.01) {
			float NdotVIce = clamp(dot(iceTopNorm, -eyenorm), 0.0, 1.0);
			float omIce = 1.0 - NdotVIce;
			float omIce2 = omIce * omIce;
			float schlick = omIce2 * omIce2 * omIce;
			iceFresnelTop = mix(0.18, 0.98, schlick) * (1.0 - crackSurf * 0.20) * clamp(clearIceMask + frostEdge * 0.42, 0.0, 1.0);
			iceTransmit = (1.0 - clamp(iceFresnelTop * 0.65, 0.0, 0.82)) * clearIceMask;

			vec3 rTopRaw = reflect(eyenorm, iceTopNorm);
			vec3 iceReflDirTop = normalize(rTopRaw + radialUp * max(0.016 - dot(rTopRaw, radialUp), 0.0));
			vec3 rInnerRaw = reflect(eyenorm, iceInnerNorm);
			vec3 iceReflDirInner = normalize(rInnerRaw + radialUp * max(0.025 - dot(rInnerRaw, radialUp), 0.0));

			vec3 iceEnvTop = vec3(0.0);
			vec3 iceEnvInner = vec3(0.0);
			vec3 iceBodyLit = vec3(0.0);
#if (NUM_LIGHTS > 0)
			const float kIceAU = 149598000000.0;
			vec3 Pice = eyeposScaled - geosphereCenter;
			vec3 pSurfIce = radialUp * max(length(Pice), 1.0001);
			vec3 iceCloudLit = vec3(0.0);
			float iceHorizonLit = 0.0;
			for (int i = 0; i < NUM_LIGHTS; ++i) {
				vec3 L = normalize(uLight[i].position.xyz);
				float sunElev = dot(radialUp, L);
				float uneclipsed = clamp(calcUneclipsed(eclipse, NumShadows, radialUp, L), 0.0, 1.0);
				vec3 lightPosAU = uLight[i].position.xyz / kIceAU;
				float skyIntensity = 1.0 / max(dot(lightPosAU, lightPosAU), 1e-6);
				float surfIntensity = 1.0 / max(length(lightPosAU), 1e-4);
				vec3 linearStarCol = toLinear(uLight[i].diffuse.rgb);
				float wrapSun = smoothstep(-0.18, 0.55, sunElev) * (0.28 + 0.72 * max(dot(iceTopNorm, L), 0.0));
				iceHorizonLit = max(iceHorizonLit, smoothstep(-0.08, 0.35, sunElev) * uneclipsed);
#ifdef ATMOSPHERE
				if (iceQual >= 2) {
					iceEnvTop += calculateReflectedSkyColor(pSurfIce, iceReflDirTop, L, linearStarCol, densityLUT, scatterLUT) * skyIntensity * 20.0 * uneclipsed;
				}
				vec3 surfTrans = calculateRayTransmittance(pSurfIce, L, scatterLUT);
				iceBodyLit += linearStarCol * surfTrans * wrapSun * surfIntensity * uneclipsed;
				float cDay = smoothstep(-0.06, 0.24, sunElev) * (0.12 + 0.88 * pow(max(sunElev, 0.0), 0.80));
				float cTw = exp(-pow((sunElev - 0.015) * 9.5, 2.0)) * smoothstep(-0.08, 0.02, sunElev);
				iceCloudLit += (linearStarCol * cDay + vec3(0.85, 0.34, 0.12) * max(max(linearStarCol.r, linearStarCol.g), linearStarCol.b) * cTw * 0.22) * uneclipsed;
#else
				iceBodyLit += linearStarCol * wrapSun * surfIntensity * uneclipsed;
#endif
			}
#ifdef ATMOSPHERE
			vec3 nightIceSky = vec3(0.0012, 0.0020, 0.0038);
			float horizSilver = exp(-max(dot(iceReflDirTop, radialUp), 0.0) * 6.5);
			if (iceQual == 1) {
				iceEnvTop = mix(toLinear(atmosColor.rgb) * 0.26, vec3(0.45, 0.55, 0.68), horizSilver * 0.55) * iceCloudLit;
				iceEnvTop = max(iceEnvTop, nightIceSky);
			} else {
				iceEnvTop = max(iceEnvTop, nightIceSky);
				if (cloudShade > 0.01) {
					// Crisp flat-plane projected cloud breaks + horizon silver-lining band for mirror-sharp ice reflections
					vec2 cloudReflUV = vec2(dot(iceReflDirTop, lTan), dot(iceReflDirTop, lBitan)) / max(dot(iceReflDirTop, radialUp) + 0.14, 0.14);
					float cloudPat = smoothstep(0.34, 0.68, rgeoFbm3D(vec3(cloudReflUV * 0.42 + vec2(uTime * 0.004), 1.3)));
					vec3 cloudUnder = mix(vec3(0.10, 0.13, 0.18), vec3(0.05, 0.07, 0.10), stormShade);
					vec3 cloudBright = mix(vec3(0.58, 0.68, 0.80), vec3(0.28, 0.34, 0.42), stormShade);
					vec3 iceOvercast = max(mix(cloudUnder, cloudBright, clamp(cloudPat * 0.80 + horizSilver * 0.45, 0.0, 1.0)) * iceCloudLit, nightIceSky * 0.75);
					iceEnvTop = mix(iceEnvTop, iceOvercast, clamp(cloudShade * (0.82 + 0.14 * stormShade), 0.0, 0.95));
				}
				iceEnvTop += lCol * 0.78 * lightningPulse * 0.24;
			}
			if (iceQual >= 3) {
				float innerElevShift = clamp(0.78 + 0.35 * (1.0 - max(dot(iceReflDirInner, radialUp), 0.0)), 0.68, 1.18);
				iceEnvInner = iceEnvTop * innerElevShift * vec3(0.28, 0.72, 0.98);
			} else {
				iceEnvInner = vec3(0.0);
			}
#else
			// Airless icy moons: sunlit cryo-horizon scatter + galactic Milky Way band sheen
			float topHoriz = exp(-max(dot(iceReflDirTop, radialUp), 0.0) * 5.0);
			float topGalactic = exp(-abs(dot(iceReflDirTop, vec3(0.052, 0.998, 0.0))) * 6.0);
			iceEnvTop = vec3(0.36, 0.56, 0.78) * topHoriz * iceHorizonLit + vec3(0.025, 0.032, 0.048) * topGalactic + vec3(0.0018, 0.0028, 0.0052);
			if (iceQual >= 3) {
				float innerHoriz = exp(-max(dot(iceReflDirInner, radialUp), 0.0) * 4.5);
				float innerGalactic = exp(-abs(dot(iceReflDirInner, vec3(0.052, 0.998, 0.0))) * 6.0);
				iceEnvInner = (vec3(0.36, 0.56, 0.78) * innerHoriz * iceHorizonLit + vec3(0.025, 0.032, 0.048) * innerGalactic + vec3(0.0018, 0.0028, 0.0052)) * vec3(0.28, 0.72, 0.98);
			} else {
				iceEnvInner = vec3(0.0);
			}
#endif
#else
			iceEnvTop = toLinear(atmosColor.rgb) * 0.18 + vec3(0.003, 0.005, 0.010);
			iceEnvInner = (iceQual >= 3) ? (iceEnvTop * vec3(0.28, 0.72, 0.98)) : vec3(0.0);
			iceBodyLit = vec3(0.20);
#endif
			vec3 volIceBody = subsurfaceCrackLinear * (iceBodyLit * (1.0 - cloudShade * 0.35) + skyHemiLit * 0.28 + vec3(0.016, 0.030, 0.050));
			vec3 clearIceBody = mix(landColor, volIceBody, midFade * 0.92);
			vec3 iceWithInner = clearIceBody + iceEnvInner * iceTransmit * 0.60;
			vec3 iceLayered = mix(iceWithInner, iceEnvTop, clamp(iceFresnelTop * 0.94, 0.08, 0.96));
			landColor = mix(landColor, iceLayered, clamp(clearIceMask + frostEdge * 0.45, 0.0, 1.0));
		}

		final.rgb = (waterMask > 0.005) ? mix(landColor, oceanColor, waterMask) : landColor;

		// Matte soil/grass roughness (0.96), damp swash sand (0.18), scree (0.90), exposed cliff rock (0.68), clear ice (0.06), frost (0.26), snow (0.82), water (0.08)
		float rockRough = mix(0.96, 0.68, cliffMask) - 0.06 * screeMask;
		rockRough = mix(rockRough, 0.18, dampFactor * smoothstep(-0.6, 0.15, perturbedDistM));
		float iceSnowRough = mix(mix(0.06, 0.26, frostEdge), 0.82, snowCover);
		float matRoughness = mix(mix(rockRough, iceSnowRough, iceMask), 0.08, waterMask);
#ifdef TERRAIN_WITH_LAVA
		matRoughness = mix(matRoughness, mix(0.42, 0.68, lavaCrust), lavaMask * 0.85);
#endif

#if (NUM_LIGHTS > 0)
		vec3 viewDir = -eyenorm;
		float maxSunLit = 0.0;
		vec3 specAccum = vec3(0.0);

		for (int i = 0; i < NUM_LIGHTS; ++i) {
			vec3 L = normalize(uLight[i].position.xyz);
			float NdotL = max(dot(surfNorm, L), 0.0);
			maxSunLit = max(maxSunLit, NdotL);
			if (NdotL <= 0.0)
				continue;

			vec3 lightCol = toLinear(uLight[i].diffuse.rgb);
			float lMax = max(max(lightCol.r, lightCol.g), lightCol.b);
			float lMin = min(min(lightCol.r, lightCol.g), lightCol.b);
			float lSat = (lMax > 0.001) ? (lMax - lMin) / lMax : 0.0;
			float lLum = dot(lightCol, vec3(0.2126, 0.7152, 0.0722));
			float wbStrength = smoothstep(0.45, 0.88, lSat) * 0.24;
			lightCol = mix(lightCol, vec3(max(lLum, 0.24)), wbStrength);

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
			vec3 rockSpecCol = mix(lightCol, vec3(1.0, 0.95, 0.88), 0.28);
			float rockSpec = ggxSpec * (cliffMask * 0.24 + screeMask * 0.06 + dampFactor * 0.35) * (0.65 + 0.35 * clamp(triMid * 0.5 + 0.5, 0.0, 1.0));

			vec3 iceSpecTotal = vec3(0.0);
			if (iceMask > 0.015) {
				float roughTop = mix(0.014, 0.075, frostEdge + crackSurf * 0.30);
				float aTop = max(roughTop * roughTop, 0.00020);
				float aTop2 = aTop * aTop;
				float NdotH_top = max(dot(iceTopNorm, H), 0.0);
				float denomTop = NdotH_top * NdotH_top * (aTop2 - 1.0) + 1.0;
				float D_top = aTop2 / (3.14159 * denomTop * denomTop + 1e-4);
				float F_top = 0.08 + 0.92 * pow(1.0 - VdotH, 5.0);
				float topGlazeSpec = (clamp(D_top * F_top * 0.55, 0.0, 5.5) + pow(NdotH_top, 650.0) * 6.5 + pow(NdotH_top, 110.0) * 0.90) * clamp(clearIceMask + frostEdge * 0.40, 0.0, 1.0);

				float NdotH_inner = max(dot(iceInnerNorm, H), 0.0);
				float aIn2 = 0.0008;
				float denomIn = NdotH_inner * NdotH_inner * (aIn2 - 1.0) + 1.0;
				float D_in = aIn2 / (3.14159 * denomIn * denomIn + 1e-4);
				float innerSpec = clamp(D_in * 0.08 * 0.45, 0.0, 1.6) * iceTransmit;
				float crackTir = crackDensity * (pow(NdotH_inner, 32.0) * 1.65 + pow(NdotH_top, 96.0) * 1.35) * iceTransmit;

				// Razor-sharp ~1px pinpoint diamond-dust crystal glints (snow, frost edges & crack lips)
				float snowSparkle = 0.0;
				float glintMask = clamp(snowMask + frostEdge * 0.85 + crackSurf * 0.70, 0.0, 1.0);
				float sparkleNear = exp(-0.14 * distMeters);
				float sparkleMid = (iceQual >= 3) ? (exp(-0.026 * distMeters) * smoothstep(3.5, 11.0, distMeters)) : 0.0;
				if (iceQual >= 2 && (sparkleNear + sparkleMid) > 0.01 && glintMask > 0.02) {
					vec2 gUV = (triW.x >= triW.y && triW.x >= triW.z) ? worldM.yz : ((triW.y >= triW.z) ? worldM.xz : worldM.xy);
					float alignGate = smoothstep(0.25, 0.90, NdotH);

					float g1 = 0.0;
					if (sparkleMid > 0.01) {
						vec2 sp1 = gUV * 32.0;
						vec2 c1 = mod(floor(sp1), 4096.0);
						vec2 f1 = fract(sp1);
						vec2 j1 = vec2(rgeoHash31(vec3(c1, 1.7)), rgeoHash31(vec3(c1, 11.3)));
						float d1 = length(f1 - (0.20 + 0.60 * j1));
						float tw1 = pow(0.5 + 0.5 * sin(dot(viewDir, normalize(vec3(j1 - 0.5, 0.65))) * 32.0 + j1.x * 62.83), 24.0);
						g1 = smoothstep(0.11, 0.02, d1) * tw1 * step(0.62, j1.y) * sparkleMid;
					}

					float g2 = 0.0;
					if (sparkleNear > 0.01) {
						vec2 sp2 = gUV * 128.0;
						vec2 c2 = mod(floor(sp2), 4096.0);
						vec2 f2 = fract(sp2);
						vec2 j2 = vec2(rgeoHash31(vec3(c2, 23.1)), rgeoHash31(vec3(c2, 41.7)));
						float d2 = length(f2 - (0.20 + 0.60 * j2));
						float tw2 = pow(0.5 + 0.5 * sin(dot(viewDir, normalize(vec3(j2 - 0.5, 0.65))) * 36.0 + j2.y * 62.83), 24.0);
						g2 = smoothstep(0.085, 0.015, d2) * tw2 * step(0.58, j2.x) * sparkleNear;
					}
					snowSparkle = (g1 * 1.15 + g2 * 1.85) * alignGate * glintMask * 5.5;
				}

				vec3 topSpecCol = mix(lightCol, vec3(0.95, 0.98, 1.0), 0.25);
				vec3 innerSpecCol = mix(lightCol, vec3(0.36, 0.80, 1.0), 0.72);
				vec3 crackGlintCol = mix(lightCol, vec3(0.50, 0.88, 1.0), 0.78);
				iceSpecTotal = topSpecCol * topGlazeSpec + innerSpecCol * innerSpec + crackGlintCol * crackTir + lightCol * snowSparkle;
			}

			// Crisp glittering ocean sun sparkle + whitecap illumination (attenuated under overcast clouds and sunset transmittance)
			float sunAboveHoriz = smoothstep(-0.005, 0.08, dot(radialUp, L));
#ifdef ATMOSPHERE
			vec3 pSpecSurf = radialUp * max(length(eyeposScaled - geosphereCenter), 1.0001);
			vec3 specAtmosTrans = calculateRayTransmittance(pSpecSurf, L, scatterLUT);
#else
			vec3 specAtmosTrans = vec3(1.0);
#endif
			float directCloudTrans = clamp(1.0 - cloudShade * 0.92 - stormShade * 0.08, 0.04, 1.0);
			float iceCloudSpec = clamp(1.0 - cloudShade * 0.55 - stormShade * 0.25, 0.28, 1.0);
			float waterSpec = (pow(NdotH, 240.0) * 2.4 + pow(NdotH, 42.0) * 0.16) * waterMask * (1.0 - surfFoam * 0.85) * directCloudTrans * directCloudTrans * sunAboveHoriz;
			float specDistFade = mix(exp(-0.000045 * distMeters), 0.35 + 0.65 * exp(-0.000025 * distMeters), iceMask);
			vec3 landSpec = (iceSpecTotal * iceCloudSpec + rockSpecCol * rockSpec * (1.0 - iceMask * 0.75) * directCloudTrans) *
				(1.0 - waterMask) * specDistFade;
			vec3 foamLight = lightCol * vec3(0.92, 0.95, 0.98) * surfFoam * 0.68 * mix(1.0, 0.40, cloudShade) * sunAboveHoriz;
			specAccum += (landSpec + lightCol * specAtmosTrans * waterSpec + foamLight) * NdotL;
		}

		final.rgb += specAccum;

#ifdef TERRAIN_WITH_LAVA
		if (lavaMask > 0.002 || charredRim > 0.002) {
			vec3 fissureCol = mix(
				vec3(0.02, 0.015, 0.016),
				mix(vec3(1.8, 0.10, 0.01),
					mix(vec3(5.8, 1.25, 0.06), vec3(12.5, 6.5, 1.2), smoothstep(0.76, 1.0, lavaTemp)),
					smoothstep(0.46, 0.76, lavaTemp)),
				smoothstep(0.16, 0.46, lavaTemp)
			);
			vec3 rimBounce = vec3(1.35, 0.24, 0.02) * charredRim * (0.45 + 0.55 * lavaFine);
			float lavaDistAtten = 0.72 + 0.28 * exp(-0.000018 * distMeters);
			vec3 lavaGlow = (fissureCol * lavaMask + rimBounce) * lavaDistAtten;
#ifdef ATMOSPHERE
			float smokeFade = exp(-0.00014 * distMeters) * smoothstep(0.05, 0.35, lavaMask + charredRim * 0.6);
			if (smokeFade > 0.01) {
				vec3 smokeP = worldM * 0.022 + vec3(uTime * 0.065, uTime * 0.035, -uTime * 0.048);
				float sFbm = rgeoFbm3D(smokeP);
				float smokeDensity = smoothstep(0.42, 0.80, sFbm) * smokeFade * 0.48;
				vec3 smokeTint = mix(vec3(0.04, 0.038, 0.042), vec3(0.75, 0.22, 0.04), clamp(lavaTemp * 1.15, 0.0, 1.0));
				lavaGlow = mix(lavaGlow, smokeTint, smokeDensity);
			}
#endif
			final.rgb += lavaGlow;
		}
#endif

#ifdef ATMOSPHERE
		// Add atmospheric Rayleigh aerial perspective after surface detail and micro-shading (attenuated & muted under cloud cover)
		float hazeAtten = 1.0 - cloudShade * (0.58 + 0.22 * stormShade);
		float hazeLum = dot(varyingInscatter, vec3(0.2126, 0.7152, 0.0722));
		vec3 mutedHaze = mix(varyingInscatter, vec3(hazeLum * 0.96, hazeLum * 0.98, hazeLum * 1.04), cloudShade * (0.45 + 0.25 * stormShade));
		final.rgb += mutedHaze * hazeAtten;

		// Atmospheric Fresnel limb halo strictly gated to orbital/space views (eliminates milky wash at low altitude)
		float camAltRad = max(length(geosphereCenter) - 1.0, 0.0);
		float orbitLimbFade = smoothstep(0.05, 0.25, camAltRad);
		float NdotV = clamp(dot(tnorm, viewDir), 0.0, 1.0);
		float limb = pow(1.0 - NdotV, 3.2);
		vec3 atmoTint = toLinear(mix(atmosColor.rgb, vec3(0.62, 0.86, 1.0), 0.35 + 0.30 * iceMask));
		float litFactor = smoothstep(0.0, 0.16, maxSunLit) * pow(maxSunLit, 0.55);
		final.rgb += atmoTint * limb * litFactor * 0.82 * orbitLimbFade;
#endif
#endif // NUM_LIGHTS > 0
		vec3 fragPosM = varyingEyepos * metersPerViewUnit;
		vec3 spotLandAlbedo = clamp(toLinear(clamp(rawAlbedo, 0.0, 1.0)) * contrastMod * mineralTint * icyLift, 0.0, 1.25);
		vec3 spotAlbedo = mix(spotLandAlbedo, vec3(0.015, 0.055, 0.14), waterMask);
		vec3 spotLit = EvalShipSpotLights(fragPosM, surfNorm, -eyenorm, spotAlbedo, matRoughness, waterMask);
		final.rgb += spotLit * (1.0 + subsurfaceCrackLinear * clearIceMask * 1.4);
	} else {
		float metersPerViewUnit = geosphereRadius * geosphereInvRadius;
		vec3 fragPosM = varyingEyepos * metersPerViewUnit;
		vec3 spotAlbedo = toLinear(clamp(rawAlbedo, 0.0, 1.0)) * detailMul.rgb;
		final.rgb += EvalShipSpotLights(fragPosM, normalize(varyingNormal), -normalize(varyingEyepos), spotAlbedo, 0.85, 0.0);
	}

	frag_color = final;
#ifdef TERRAIN_WITH_LAVA
	if (!enhanced) {
		frag_color += vertexColor;
	}
#endif

	frag_color = toSRGB(1 - exp(-frag_color));
}
