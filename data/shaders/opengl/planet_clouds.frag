// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "attributes.glsl"
#include "lib.glsl"

in vec3 eyePos;
flat in vec3 objAxisX;
flat in vec3 objAxisY;
flat in vec3 objAxisZ;

// cloudParams: x = coverage [0..1], y = seed offset, z = camera radial distance (planet radii), w = cloud shell radius
uniform vec4 cloudParams;
// cloudTint: rgb = atmospheric/cloud color tint, a = opacity scale
uniform vec4 cloudTint;
// weatherParams: x = stormIntensity [0..1], y = planetary wind drift scale, z = lightningVioletTint [0..1], w = dustFactor [0..1]
uniform vec4 weatherParams;
// cloudScale: x = planetRadKm, y = cloudAltKm, z = camAltKm, w = atmoDense [0..1]
uniform vec4 cloudScale;
// cloudGeom: x = cloudRad^2 - camLen^2, y = planetRadM, z = projC (m[10]), w = projD (m[14])
uniform vec4 cloudGeom;
// cloudCenter: planet center in view space (in planet radii)
uniform vec3 cloudCenter;
// layerParams: x = layerType (0=lower cumulus/storm, 1=upper cirrus/anvil), y = localCover [0..1], z = camLocalWeight [0..1], w = layerOpacity
uniform vec4 layerParams;
// flashCell: xyz = lightning cell unit dir in planet object space, w = flash intensity [0..1]
uniform vec4 flashCell;
uniform vec3 flashColor;
// camDirObj: camera unit radial direction in planet object space
uniform vec3 camDirObj;
uniform float uTime;
uniform float cloudQuality;

out vec4 frag_color;

float clHash31(vec3 p)
{
	p = fract(p * 0.1031);
	p += dot(p, p.yzx + 33.33);
	return fract((p.x + p.y) * p.z);
}

float clNoise3D(vec3 p)
{
	vec3 i = floor(p);
	vec3 f = fract(p);
	f = f * f * (3.0 - 2.0 * f);

	float n000 = clHash31(i + vec3(0.0, 0.0, 0.0));
	float n100 = clHash31(i + vec3(1.0, 0.0, 0.0));
	float n010 = clHash31(i + vec3(0.0, 1.0, 0.0));
	float n110 = clHash31(i + vec3(1.0, 1.0, 0.0));
	float n001 = clHash31(i + vec3(0.0, 0.0, 1.0));
	float n101 = clHash31(i + vec3(1.0, 0.0, 1.0));
	float n011 = clHash31(i + vec3(0.0, 1.0, 1.0));
	float n111 = clHash31(i + vec3(1.0, 1.0, 1.0));

	float nx00 = mix(n000, n100, f.x);
	float nx10 = mix(n010, n110, f.x);
	float nx01 = mix(n001, n101, f.x);
	float nx11 = mix(n011, n111, f.x);

	return mix(mix(nx00, nx10, f.y), mix(nx01, nx11, f.y), f.z);
}

float clFbm3D(vec3 p)
{
	float sum = 0.0;
	float amp = 0.5;
	for (int i = 0; i < 5; ++i) {
		sum += amp * clNoise3D(p);
		p = p * 2.08 + vec3(11.7, 5.3, 9.1);
		amp *= 0.5;
	}
	return sum * (1.0 / 0.96875);
}

float clFbm3D_3(vec3 p)
{
	float sum = 0.0;
	float amp = 0.5;
	for (int i = 0; i < 3; ++i) {
		sum += amp * clNoise3D(p);
		p = p * 2.08 + vec3(11.7, 5.3, 9.1);
		amp *= 0.5;
	}
	return sum * (1.0 / 0.875);
}

float clFbm3D_2(vec3 p)
{
	float sum = 0.5 * clNoise3D(p);
	p = p * 2.08 + vec3(11.7, 5.3, 9.1);
	sum += 0.25 * clNoise3D(p);
	return sum * (1.0 / 0.75);
}

vec3 clRotateY(vec3 v, float ang)
{
	float c = cos(ang);
	float s = sin(ang);
	return vec3(c * v.x + s * v.z, v.y, -s * v.x + c * v.z);
}

void main(void)
{
	float stormIntensity = clamp(weatherParams.x, 0.0, 1.0);
	float windDriftScale = max(weatherParams.y, 0.01);
	float dustFactor = clamp(weatherParams.w, 0.0, 1.0);
	float layerType = layerParams.x;
	float isUpperLayer = step(0.5, layerType);

	float baseCoverage = clamp(cloudParams.x, 0.0, 0.96);
	if (baseCoverage <= 0.01 && layerParams.y <= 0.01)
		discard;

	// Analytical finite-thickness spherical-shell cloud slab [rBot, rTop] (zero raymarching loops)
	float planetRadKm = max(cloudScale.x, 100.0);
	float cloudAltKm = max(cloudScale.y, 0.5);
	float camAltKm = cloudScale.z;
	float atmoDense = clamp(cloudScale.w, 0.0, 1.0);

	float halfThickKm = mix(mix(0.55, 1.15, stormIntensity), mix(0.35, 0.65, stormIntensity), isUpperLayer);
	halfThickKm = min(halfThickKm, cloudAltKm * 0.45);
	float altBotKm = cloudAltKm - halfThickKm;
	float altTopKm = cloudAltKm + halfThickKm;
	float halfThickRad = halfThickKm / planetRadKm;

	vec3 eyenorm = normalize(eyePos);
	float camLen = cloudParams.z;
	float cloudRad = cloudParams.w;
	float rBot = cloudRad - halfThickRad;
	float rTop = cloudRad + halfThickRad;
	float viewRad = max(cloudGeom.y, 1.0);
	float projC = cloudGeom.z;
	float projD = cloudGeom.w;

	float b = dot(cloudCenter, eyenorm);
	// Cancellation-free perpendicular distance discriminant prevents 32-bit float jitter at orbital limbs
	vec3 perp = cloudCenter - eyenorm * b;
	float perpSq = dot(perp, perp);

	float detTop = rTop * rTop - perpSq;
	if (detTop <= 0.0)
		discard;
	float sTop = sqrt(detTop);

	float detBot = rBot * rBot - perpSq;
	bool hitBot = (detBot > 0.0);
	float sBot = hitBot ? sqrt(detBot) : 0.0;

	float tEnter = 0.0;
	float tExit = 0.0;
	float pathKm = 0.0;
	if (camAltKm < altBotKm) {
		// Below slab: discard rays plunging into the solid planet body
		if (b > 0.0 && perpSq < 0.9992)
			discard;
		tEnter = (b >= 0.0)
			? (b + sBot)
			: (((altBotKm - camAltKm) / planetRadKm) * (rBot + camLen) / max(sBot - b, 1e-6));
		tExit = (b >= 0.0)
			? (b + sTop)
			: (((altTopKm - camAltKm) / planetRadKm) * (rTop + camLen) / max(sTop - b, 1e-6));
		pathKm = (2.0 * halfThickKm) * (rTop + rBot) / max(sTop + sBot, 1e-6);
	} else if (camAltKm > altTopKm) {
		// Above slab: discard rays looking upward away from the cloud deck
		if (b <= 0.0)
			discard;
		tEnter = ((camAltKm - altTopKm) / planetRadKm) * (camLen + rTop) / max(b + sTop, 1e-6);
		if (hitBot) {
			tExit = ((camAltKm - altBotKm) / planetRadKm) * (camLen + rBot) / max(b + sBot, 1e-6);
			pathKm = (2.0 * halfThickKm) * (rTop + rBot) / max(sTop + sBot, 1e-6);
		} else {
			tExit = b + sTop;
			pathKm = 2.0 * sTop * planetRadKm;
		}
	} else {
		// Inside slab: ray starts at the camera (tEnter = 0)
		tEnter = 0.0;
		if (hitBot && b > 0.0) {
			tExit = ((camAltKm - altBotKm) / planetRadKm) * (camLen + rBot) / max(b + sBot, 1e-6);
		} else {
			tExit = (b >= 0.0)
				? (b + sTop)
				: (((altTopKm - camAltKm) / planetRadKm) * (rTop + camLen) / max(sTop - b, 1e-6));
		}
		pathKm = tExit * planetRadKm;
	}
	if (tExit <= tEnter)
		discard;

	float slabThickKm = max(halfThickKm * 2.0, 0.2);
	float slabOptical = clamp(pathKm / slabThickKm, 0.0, 3.0);
	float isInsideSlab = step(tEnter, 0.000001);
	float maxStepKm = mix(slabThickKm * 1.35, slabThickKm * 3.2, isInsideSlab);
	float stepInRad = min((tExit - tEnter) * mix(0.42, 0.55, isInsideSlab), maxStepKm / planetRadKm);
	float tSample = tEnter + stepInRad;

	if (camAltKm < altBotKm) {
		float distZ = -eyenorm.z * tEnter * viewRad;
		if (distZ <= 0.0)
			discard;
		gl_FragDepth = clamp(projD / distZ - projC, 0.0, 1.0);
	} else {
		gl_FragDepth = 1.0;
	}

	vec3 hitFromCenterView = eyenorm * tSample - cloudCenter;
	vec3 N = normalize(hitFromCenterView);
	vec3 dir = normalize(vec3(dot(N, objAxisX), dot(N, objAxisY), dot(N, objAxisZ)));
	vec3 V = -eyenorm;

	// Blend physical km-scale cumulus/cirrus structure + local WeatherSystem coverage overhead before FBM
	float surfaceBlend = 1.0 - smoothstep(max(cloudAltKm * 2.5, 12.0), max(cloudAltKm * 10.0, 60.0), max(camAltKm, 0.0));
	float orbitFade = 1.0 - smoothstep(80.0, 240.0, max(camAltKm, 0.0));
	float underCloud = 1.0 - smoothstep(altBotKm, altTopKm, camAltKm);
	float inCloud = 1.0 - smoothstep(halfThickKm * 0.55, halfThickKm * 1.15, abs(camAltKm - cloudAltKm));
	float camDistKm = length(dir - camDirObj) * planetRadKm;
	float localZone = (1.0 - smoothstep(140.0, 480.0, camDistKm)) * orbitFade * clamp(layerParams.z, 0.0, 1.0);
	float localStorm = stormIntensity * localZone;
	float localDust = dustFactor * localZone;
	float effCoverage = clamp(mix(baseCoverage, layerParams.y, localZone), 0.0, 0.98);
	if (effCoverage <= 0.01)
		discard;

	float seed = cloudParams.y;
	// Zero-shear rigid-body drift + bounded time-independent Coriolis bend (never multiply lat * uTime!)
	float driftAngle = uTime * 0.0000075 * windDriftScale;
	float lat = clamp(dir.y, -1.0, 1.0);
	float coriolisBend = mix(0.16, 0.26, isUpperLayer) * sin(lat * 3.14159);
	vec3 windDir = clRotateY(dir, driftAngle + coriolisBend + seed);
	float tMorph = uTime * 0.000045 * max(windDriftScale, 0.15);

	// Domain-warped swirling weather fronts & wispy cumulus/cirrus formations
	float q = clamp(cloudQuality, 1.0, 4.0);
	vec3 pScale = mix(vec3(4.2, 5.4, 4.2), vec3(2.8, 7.6, 2.8), isUpperLayer);
	vec3 p = windDir * pScale + vec3(seed * 3.1, seed * 1.7, -seed * 2.3);
	vec3 warp = vec3(0.0);
	float fronts = 0.0;
	float wisps = 0.0;
	float detail = 0.0;

	if (q < 1.5) {
		// Low quality: zero domain warp, 2-octave FBM
		fronts = clFbm3D_2(p);
		wisps = clFbm3D_2(p * mix(2.4, 3.0, isUpperLayer) + vec3(tMorph * 0.8, 0.0, 0.0));
	} else if (q < 2.5) {
		// Medium quality: single-sample lightweight warp + 3-octave FBM
		float w = clFbm3D_2(p * 0.75 + vec3(tMorph * 0.4, 0.0, -tMorph * 0.3));
		warp = vec3(w, w * 0.85, w * 0.7);
		fronts = clFbm3D_3(p + warp * 1.65);
		wisps = clFbm3D_3(p * mix(2.6, 3.2, isUpperLayer) - warp + vec3(tMorph * 0.8, 0.0, 0.0));
	} else if (q < 3.5) {
		// High quality: full 3-axis 3-octave warp + rich fronts/wisps
		warp = vec3(
			clFbm3D_3(p * 0.75 + vec3(tMorph * 0.4, 0.0, -tMorph * 0.3)),
			clFbm3D_3(p * 0.75 + vec3(4.2, tMorph * 0.25, 1.9)),
			clFbm3D_3(p * 0.75 + vec3(-2.7, 3.1, tMorph * 0.35))
		);
		fronts = clFbm3D(p + warp * 1.85);
		wisps = clFbm3D_3(p * mix(2.8, 3.4, isUpperLayer) - warp * 1.1 + vec3(tMorph * 0.8, 0.0, 0.0));
		detail = clNoise3D(windDir * 28.0 + warp * 2.2);
	} else {
		// Extreme quality: full 5-octave 3-axis warp + full fronts/wisps/detail
		warp = vec3(
			clFbm3D(p * 0.75 + vec3(tMorph * 0.4, 0.0, -tMorph * 0.3)),
			clFbm3D(p * 0.75 + vec3(4.2, tMorph * 0.25, 1.9)),
			clFbm3D(p * 0.75 + vec3(-2.7, 3.1, tMorph * 0.35))
		);
		fronts = clFbm3D(p + warp * 1.85);
		wisps = clFbm3D(p * mix(2.8, 3.4, isUpperLayer) - warp * 1.1 + vec3(tMorph * 0.8, 0.0, 0.0));
		detail = clNoise3D(windDir * 28.0 + warp * 2.2);
	}

	float rawCloud = mix(fronts * 0.64 + wisps * 0.26 + detail * 0.10, fronts * 0.35 + wisps * 0.52 + detail * 0.13, isUpperLayer);

	float combinedRaw = rawCloud;
	float localRelief = wisps;
	if (surfaceBlend > 0.005 && q >= 1.5) {
		float localScale1 = clamp(planetRadKm / mix(55.0, 42.0, isUpperLayer), 22.0, 260.0);
		float localScale2 = localScale1 * mix(2.8, 3.3, isUpperLayer);
		vec3 localDrift = vec3(tMorph * 1.1, tMorph * 0.2, -tMorph * 0.8);
		vec3 vertOff = vec3(0.0, (camAltKm - cloudAltKm) * 0.25 * inCloud, 0.0);
		float localDecks = (q < 2.5)
			? clFbm3D_2(windDir * localScale1 + localDrift + vertOff + vec3(seed * 7.3, -seed * 3.1, seed * 5.1))
			: clFbm3D_3(windDir * localScale1 + localDrift + vertOff + vec3(seed * 7.3, -seed * 3.1, seed * 5.1));
		float localPuffs = (q < 3.5)
			? clFbm3D_2(windDir * localScale2 + localDrift * 1.4 + vertOff * 1.5 + vec3(-seed * 4.1, seed * 2.9, 1.7))
			: clFbm3D_3(windDir * localScale2 + localDrift * 1.4 + vertOff * 1.5 + vec3(-seed * 4.1, seed * 2.9, 1.7));
		float localClouds = mix(localDecks * 0.62 + localPuffs * 0.38, localDecks * 0.44 + localPuffs * 0.56, isUpperLayer);
		float rawSurface = localClouds * 0.68 + rawCloud * 0.32;
		combinedRaw = mix(rawCloud, rawSurface, surfaceBlend);
		localRelief = mix(wisps, localPuffs, surfaceBlend);
	}

	// Expand contrast around 0.5 so scattered arid/low-coverage clouds remain crisp from high altitude
	combinedRaw = clamp((combinedRaw - 0.5) * 1.45 + 0.5, 0.0, 1.0);

	// Threshold according to layer coverage: thick heavy overcast in storms, translucent lacy wisps in high cirrus
	float lowCut = mix(mix(0.64, 0.24, effCoverage), mix(0.66, 0.34, effCoverage), isUpperLayer);
	float highCut = lowCut + mix(mix(0.24, 0.16, localStorm), 0.30, isUpperLayer);
	float density = smoothstep(lowCut, highCut, combinedRaw);
	if (density <= 0.005)
		discard;

	// Lighting: sunlit crests with dark brooding storm-core valleys from above, self-shadowed slate undersides from below, night side dark
	vec3 litColor = vec3(0.0);
	vec3 silverAccum = vec3(0.0);
	vec3 sunsetGlowAccum = vec3(0.0);
	float maxDayLit = 0.0;
	float heightInSlab = clamp((camAltKm - altBotKm) / slabThickKm, 0.0, 1.0);
	float thickness = smoothstep(0.15, 0.85, density);
	float overcastCore = smoothstep(0.50, 0.90, effCoverage) * thickness;
	float stormTopFactor = clamp(localStorm * 0.85 + overcastCore * 0.58, 0.0, 1.0) * (1.0 - 0.65 * isUpperLayer);
#if (NUM_LIGHTS > 0)
	float darkCore = mix(0.46, 0.22, clamp(localStorm * 0.72 + atmoDense * 0.28, 0.0, 1.0));
	darkCore = mix(darkCore, 0.76, isUpperLayer * 0.65);
	float underBase = mix(0.95, darkCore, thickness * (0.65 + 0.35 * (1.0 - localRelief)));
	vec3 underTint = mix(vec3(0.98, 0.99, 1.0), vec3(0.60, 0.69, 0.82), thickness * (0.55 + 0.45 * underCloud) * (1.0 - 0.55 * isUpperLayer));
	float edgeRim = smoothstep(0.03, 0.26, density) * (1.0 - smoothstep(0.38, 0.86, density));
	float thinWisp = (1.0 - thickness) * smoothstep(0.02, 0.30, density);
	float rimProfile = clamp(edgeRim * (0.72 + 0.55 * localRelief) + thinWisp * 0.35, 0.0, 1.25);

	for (int i = 0; i < NUM_LIGHTS; ++i) {
		vec3 L = normalize(uLight[i].position.xyz);
		float ndotl = dot(N, L);
		float effNdotl = ndotl + 0.032 * isUpperLayer;

		// Soft atmospheric wrap across the terminator, dropping strictly to 0 on the night side
		float dayLit = smoothstep(-0.08, 0.22, ndotl) * (0.28 + 0.72 * max(ndotl, 0.0));
		maxDayLit = max(maxDayLit, dayLit);

		// Multi-band golden-hour, sunset, and alpenglow envelopes (strictly 0.0 on the night side below -0.13)
		float goldenArg = (effNdotl - 0.11) * 5.8;
		float goldenBand = exp(-(goldenArg * goldenArg)) * smoothstep(-0.04, 0.06, effNdotl);
		float sunsetArg = (effNdotl - 0.018) * 8.2;
		float sunsetBand = exp(-(sunsetArg * sunsetArg)) * smoothstep(-0.11, -0.005, effNdotl);
		float alpenArg = (effNdotl + 0.035) * 11.5;
		float alpenBand = exp(-(alpenArg * alpenArg)) * smoothstep(-0.13, -0.04, effNdotl);
		float lowSunWarm = clamp(goldenBand * 0.55 + sunsetBand * 0.95 + alpenBand * 0.60, 0.0, 1.0);

		vec3 sunCol = uLight[i].diffuse.rgb;
		float lMax = max(max(sunCol.r, sunCol.g), sunCol.b);
		float lMin = min(min(sunCol.r, sunCol.g), sunCol.b);
		float lSat = (lMax > 0.001) ? (lMax - lMin) / lMax : 0.0;
		float lLum = dot(sunCol, vec3(0.2126, 0.7152, 0.0722));
		float wbStrength = smoothstep(0.45, 0.88, lSat) * 0.38;
		sunCol = mix(sunCol, vec3(max(lLum, 0.26)), wbStrength);
		float sunPeak = max(max(sunCol.r, sunCol.g), sunCol.b);

		vec3 cloudBase = mix(vec3(0.95, 0.97, 1.0), cloudTint.rgb, mix(0.22, 0.14, isUpperLayer));
		cloudBase = mix(cloudBase, cloudBase * underTint, underCloud);
		float duskShadowMask = clamp(sunsetBand * 0.7 + alpenBand, 0.0, 1.0) * thickness * (1.0 - localRelief * 0.65);
		cloudBase = mix(cloudBase, cloudBase * vec3(0.58, 0.50, 0.74), duskShadowMask * 0.65);
		vec3 warmDirectSun = mix(sunCol, sunCol * vec3(1.18, 0.76, 0.44), lowSunWarm * 0.78);

		// Multi-tone sunset & alpenglow color ramp
		vec3 goldenCol = mix(vec3(1.0, 0.74, 0.36), sunCol, 0.22) * sunPeak;
		vec3 fieryCol = mix(vec3(1.0, 0.38, 0.14), vec3(0.98, 0.30, 0.40), 0.35 + 0.35 * isUpperLayer) * sunPeak;
		vec3 alpenCol = mix(vec3(0.86, 0.26, 0.44), vec3(0.56, 0.28, 0.62), thickness * (1.0 - isUpperLayer * 0.5)) * sunPeak;
		float fs = max(dot(-V, L), 0.0);
		float sunSide = 0.42 + 0.58 * fs;
		float reliefCatch = mix(0.32, 1.15, clamp(localRelief * 0.65 + rimProfile * 0.55, 0.0, 1.0));
		float cirrusBoost = mix(1.0, 1.28, isUpperLayer);
		vec3 sunsetLight = (goldenCol * goldenBand * 0.34 + fieryCol * sunsetBand * 0.68 + alpenCol * alpenBand * 0.46) * reliefCatch * sunSide * cirrusBoost;

		// Dual-lobe Mie forward-scattering silver lining along translucent cloud rims
		float fs2 = fs * fs;
		float fs4 = fs2 * fs2;
		float fs8 = fs4 * fs4;
		float mieTight = fs8 * fs8;
		float mieBroad = fs4 * fs2;
		float sunVis = smoothstep(-0.09, 0.10, effNdotl);
		vec3 daySilverCol = mix(vec3(0.97, 0.99, 1.0), sunCol, 0.32) * max(sunPeak, 0.35);
		vec3 sunsetSilverCol = mix(vec3(1.0, 0.84, 0.48), vec3(1.0, 0.48, 0.20), clamp(sunsetBand + alpenBand * 0.7, 0.0, 1.0)) * max(sunPeak, 0.35);
		vec3 silverCol = mix(daySilverCol, sunsetSilverCol, lowSunWarm);
		float rimHighlight = (mieTight * 1.45 + mieBroad * 0.52) * rimProfile + mieBroad * 0.14 * (1.0 - thickness * 0.75);

		// Self-shadowing thickness contrast (sculpted storm tops from above, shaded slate-grey undersides from below, luminous mist inside)
		float stormTopDark = mix(1.0, mix(0.28, 0.68, localRelief), stormTopFactor);
		float topRelief = (0.86 + 0.24 * localRelief) * stormTopDark;
		float inCloudScatter = mix(0.68, 0.96, heightInSlab) * mix(1.0, 0.78, localStorm);
		float litWeight = mix(topRelief, topRelief * 0.36 + underBase * 0.72, underCloud);
		litWeight = mix(litWeight, inCloudScatter, inCloud * 0.82);
		litColor += cloudBase * warmDirectSun * dayLit * litWeight;
		sunsetGlowAccum += sunsetLight;
		silverAccum += silverCol * rimHighlight * sunVis * mix(1.0, 1.18, isUpperLayer);
	}
#else
	litColor = cloudTint.rgb * 0.5;
	maxDayLit = 0.5;
#endif

	// Soft horizon fade when viewed near grazing edge from high orbit; keep cloud sea visible to horizon from above; bypass inside slab
	float ndotv = abs(dot(N, V));
	float highOrbit = smoothstep(80.0, 260.0, max(camAltKm, 0.0));
	float horizonMin = mix(0.008, 0.035, highOrbit);
	float horizonMax = mix(0.055, 0.14, highOrbit);
	float horizonFade = mix(smoothstep(horizonMin, horizonMax, ndotv), 1.0, inCloud);

	float stormDarkMask = mix(0.56, 0.74, underCloud) * (1.0 - inCloud * 0.35);
	float stormCoreShade = clamp(localStorm * 0.85 + overcastCore * 0.42, 0.0, 1.0);
	float stormCoreMod = 0.55 + 0.45 * (1.0 - localRelief * 0.65);
	litColor = mix(litColor, litColor * vec3(0.36, 0.42, 0.50), stormCoreShade * stormCoreMod * density * mix(stormDarkMask, stormDarkMask * 0.35, isUpperLayer));
	litColor = mix(litColor, litColor * vec3(1.12, 0.90, 0.68), localDust * density * 0.45);
	float horizonHaze = (1.0 - smoothstep(0.04, 0.20, ndotv)) * underCloud * 0.45;
	litColor = mix(litColor, cloudTint.rgb * maxDayLit, horizonHaze);
#if (NUM_LIGHTS > 0)
	litColor += sunsetGlowAccum * (1.0 - stormCoreShade * thickness * 0.45 * (1.0 - rimProfile * 0.65));
	litColor += silverAccum * (1.0 - inCloud * 0.65);
	litColor = litColor / (1.0 + max(litColor - vec3(0.85), vec3(0.0)) * 0.55);
#endif

	float slabGain = mix(0.96, 1.12, smoothstep(0.8, 2.6, slabOptical));
	float inCloudVeil = clamp(1.0 - exp(-density * slabOptical * 1.85), 0.0, 0.96);
	float effDensity = mix(clamp(density * slabGain, 0.0, 1.0), max(density, inCloudVeil), inCloud);

	// Localized storm-cell lightning glow inside thick clouds (with violet pre-shock & internal billow contrast)
	float strikeIntensity = clamp(flashCell.w, 0.0, 1.0);
	if (strikeIntensity > 0.005) {
		float strikeViolet = clamp(weatherParams.z, 0.0, 1.0);
		float strikeDistKm = length(dir - flashCell.xyz) * planetRadKm;
		float cellCore = exp(-strikeDistKm / mix(5.5, 9.5, stormIntensity));
		float cellFalloff = exp(-strikeDistKm / mix(16.0, 28.0, stormIntensity));
		float cellGlow = cellCore * 0.58 + cellFalloff * 0.62;
		float thickMask = smoothstep(0.36, 0.86, effDensity) * (1.0 - 0.50 * isUpperLayer);
		float billowContrast = mix(0.70, 1.35, 1.0 - localRelief * 0.65);
		vec3 strikeCol = (dot(flashColor, flashColor) > 0.001)
			? flashColor
			: mix(vec3(0.76, 0.88, 1.0), vec3(0.74, 0.46, 1.0), strikeViolet);
		litColor += strikeCol * strikeIntensity * cellGlow * thickMask * billowContrast * 1.25;
	}

	float layerOpacity = clamp(layerParams.w, 0.05, 1.0);
	float maxAlpha = mix(0.94, 0.996, smoothstep(0.55, 0.90, effDensity) * smoothstep(0.45, 0.85, effCoverage) * (1.0 - isUpperLayer));
	float alpha = clamp(effDensity * cloudTint.a * layerOpacity * horizonFade, 0.0, maxAlpha);
	frag_color = vec4(clamp(litColor, 0.0, 1.0), alpha);
}
