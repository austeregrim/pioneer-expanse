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
// cloudMotion: x = driftAngleRad, y = morphPhase, z = halfThickKm, w = fogBlend [0..1]
uniform vec4 cloudMotion;
uniform float uTime;
uniform float cloudQuality;
uniform float sceneExposure;
uniform float starWhiteBalance;
uniform vec4 AtmoScanParams;
uniform vec4 LightFlashParams;
uniform sampler2D cloudNoiseTex;

out vec4 frag_color;

vec3 clRotateY(vec3 v, float ang)
{
	float c = cos(ang);
	float s = sin(ang);
	return vec3(c * v.x + s * v.z, v.y, -s * v.x + c * v.z);
}

// Seam-free 3-axis tri-planar gradient sampling of the seamless 256x256 Perlin-Worley/Cirrus atlas
vec4 sampleCloudAtlasGrad(vec3 d, float scale, vec2 uvOff, vec3 dDdx, vec3 dDdy)
{
	vec3 a = d * d;
	vec3 tw = a * a * a; // smooth power-6 tri-planar weights (1 tap at face centers, 2 at edges, 3 only at corners)
	tw /= max(tw.x + tw.y + tw.z, 1e-5);
	vec3 gX = dDdx * scale;
	vec3 gY = dDdy * scale;
	vec4 smp = vec4(0.0);
	float wSum = 0.0;
	if (tw.x > 0.02) {
		smp += textureGrad(cloudNoiseTex, d.yz * scale + uvOff, gX.yz, gY.yz) * tw.x;
		wSum += tw.x;
	}
	if (tw.y > 0.02) {
		smp += textureGrad(cloudNoiseTex, d.xz * scale + uvOff, gX.xz, gY.xz) * tw.y;
		wSum += tw.y;
	}
	if (tw.z > 0.02) {
		smp += textureGrad(cloudNoiseTex, d.xy * scale + uvOff, gX.xy, gY.xy) * tw.z;
		wSum += tw.z;
	}
	return smp / max(wSum, 1e-5);
}

float evalCloudDensity(
	vec3 wDir, vec3 dWdx, vec3 dWdy, float scaleMacro, float scaleLocal, float surfBlend,
	float isUpper, float effCov, float locStorm, float fogBlend, float q,
	vec2 driftA, vec2 driftB, out float billowOut)
{
	vec4 mac = sampleCloudAtlasGrad(wDir, scaleMacro, driftA, dWdx, dWdy);
	float macroShape = clamp(mac.r * 0.72 + mac.g * 0.28, 0.0, 1.0);
	float combinedShape = macroShape;
	float billow = mac.g;
	float erosion = mac.b;

	if (isUpper < 0.5) {
		if (surfBlend > 0.005 && q >= 1.5) {
			vec4 loc = sampleCloudAtlasGrad(wDir, scaleLocal, driftB, dWdx, dWdy);
			float locShape = clamp(loc.r * 0.66 + loc.g * 0.34, 0.0, 1.0);
			combinedShape = mix(macroShape, locShape * 0.76 + macroShape * 0.24, surfBlend);
			billow = mix(mac.g, loc.g, surfBlend);
			if (q >= 2.5) {
				vec4 fine = sampleCloudAtlasGrad(wDir, scaleLocal * 2.7, driftB * 1.6, dWdx, dWdy);
				erosion = mix(mac.b, fine.b * 0.70 + loc.b * 0.30, surfBlend);
			} else {
				erosion = mix(mac.b, loc.b, surfBlend);
			}
		}

		// Nubis-style threshold + high-frequency edge carving for fluffy cumulus domes (softer & mistier in low fog)
		float covLow = mix(0.68, 0.16, effCov) - fogBlend * 0.08;
		float covHigh = covLow + mix(0.24, 0.14, locStorm) + fogBlend * 0.12;
		float baseDens = smoothstep(covLow, covHigh, combinedShape);
		float edgeErode = (1.0 - erosion) * (1.0 - smoothstep(0.18, 0.85, baseDens)) * 0.42 * (1.0 - fogBlend * 0.72);
		float dens = clamp((baseDens - edgeErode) / max(1.0 - edgeErode, 0.25), 0.0, 1.0);
		billowOut = clamp(billow * 0.72 + dens * 0.28, 0.0, 1.0);
		return dens;
	} else {
		// Upper deck: anisotropic fibrous cirrus streaks & stretched storm anvils
		float cirrusMacro = clamp(mac.a * 0.72 + mac.b * 0.28, 0.0, 1.0);
		float cirrusShape = cirrusMacro;
		if (surfBlend > 0.005 && q >= 1.5) {
			vec4 loc = sampleCloudAtlasGrad(wDir, scaleLocal * 1.15, driftB, dWdx, dWdy);
			float cirrusLoc = clamp(loc.a * 0.74 + loc.b * 0.26, 0.0, 1.0);
			cirrusShape = mix(cirrusMacro, cirrusLoc * 0.72 + cirrusMacro * 0.28, surfBlend);
			billow = mix(mac.a, loc.a, surfBlend);
		} else {
			billow = mac.a;
		}
		float covLow = mix(0.66, 0.26, effCov);
		float covHigh = covLow + 0.26;
		float dens = smoothstep(covLow, covHigh, cirrusShape);
		billowOut = clamp(billow * 0.65 + dens * 0.35, 0.0, 1.0);
		return dens;
	}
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
	float cloudAltKm = max(cloudScale.y, 0.02);
	float camAltKm = cloudScale.z;
	float atmoDense = clamp(cloudScale.w, 0.0, 1.0);

	float halfThickKm = max(cloudMotion.z, 0.04);
	float fogBlend = clamp(cloudMotion.w, 0.0, 1.0) * (1.0 - isUpperLayer);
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
		if (b > 0.0 && perpSq < 0.99985)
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

	float slabThickKm = max(halfThickKm * 2.0, 0.08);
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
	vec3 dirRaw = dir;
	float rawLatNorm = asin(clamp(dirRaw.y, -1.0, 1.0)) * 0.63661977;
	float atmoVisMask = 1.0;
	bool atmoSweepActive = (AtmoScanParams.z > 0.5);
	if (AtmoScanParams.z >= 2.5) {
		atmoVisMask = 1.0 - smoothstep(AtmoScanParams.y - 0.006, AtmoScanParams.y + 0.006, rawLatNorm);
	} else if (AtmoScanParams.z >= 1.5) {
		atmoVisMask = smoothstep(AtmoScanParams.y - 0.006, AtmoScanParams.y + 0.006, rawLatNorm);
	}
	if (atmoVisMask <= 0.002 && (!atmoSweepActive || rawLatNorm < AtmoScanParams.y - 0.006 || rawLatNorm > AtmoScanParams.y + 0.08)) {
		discard;
	}
	bool cloudPixActive = (AtmoScanParams.x > 0.5) && ((AtmoScanParams.z < 0.5) || (AtmoScanParams.z < 1.5 && rawLatNorm <= AtmoScanParams.y));
	if (cloudPixActive) {
		float pixSteps = AtmoScanParams.x;
		float uRaw = (atan(dirRaw.x, dirRaw.z) + 3.14159265) / 6.28318530;
		float vRaw = (-asin(clamp(dirRaw.y, -1.0, 1.0)) + 1.57079632) / 3.14159265;
		float uPix = (floor(uRaw * (2.0 * pixSteps)) + 0.5) / (2.0 * pixSteps);
		float vPix = (floor(vRaw * pixSteps) + 0.5) / pixSteps;
		float lonPix = uPix * 6.28318530 - 3.14159265;
		float latPix = 1.57079632 - vPix * 3.14159265;
		float cLatPix = cos(latPix);
		dir = vec3(cLatPix * sin(lonPix), sin(latPix), cLatPix * cos(lonPix));
		N = normalize(objAxisX * dir.x + objAxisY * dir.y + objAxisZ * dir.z);
	}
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
	// Zero-shear CPU-integrated planetary circulation: 3-cell belts, ITCZ convergence, N/S storm tracks & jetstream swirling
	float driftAngle = cloudMotion.x;
	float lat = clamp(dir.y, -1.0, 1.0);
	float cosLat = sqrt(max(1.0 - lat * lat, 0.0));
	float lon = atan(dir.x, dir.z);
	float rossby = (0.085 * sin(lon * 3.0 + seed * 1.7 + driftAngle * 0.5)
		+ 0.055 * cos(lon * 5.0 - seed * 2.3 - driftAngle * 0.35)) * cosLat;
	float wLat = clamp(lat + rossby, -1.0, 1.0);
	float absWLat = abs(wLat);
	float hemi = (lat >= 0.0) ? 1.0 : -1.0;

	// 3-cell planetary circulation zones:
	// 1) Equatorial Intertropical Convergence Zone (ITCZ)
	float itcz = exp(-pow(wLat / 0.145, 2.0));
	// 2) Subtropical dry/clear descending belts (Horse Latitudes ~20-35 deg)
	float subtropDry = exp(-pow((absWLat - 0.42) / 0.14, 2.0));
	// 3) Northern & Southern mid-latitude frontal storm tracks (~42-68 deg)
	float northStorm = exp(-pow((wLat - 0.75) / 0.17, 2.0));
	float southStorm = exp(-pow((wLat + 0.77) / 0.18, 2.0));
	float stormBelts = max(northStorm, southStorm);
	// 4) Polar dry clearing near very poles
	float polarDry = smoothstep(0.92, 0.995, abs(lat)) * 0.26;
	// 5) High-altitude Northern & Southern jetstream cores (~35-55 deg)
	float jetBand = exp(-pow((absWLat - 0.68) / 0.16, 2.0));

	float globalEnv = (1.0 - localZone * 0.72) * smoothstep(0.05, 0.22, effCoverage) * (1.0 - smoothstep(0.86, 0.98, effCoverage));
	float beltBias = (isUpperLayer < 0.5)
		? ((0.16 * itcz + 0.20 * stormBelts - 0.24 * subtropDry - polarDry) * globalEnv)
		: ((0.22 * jetBand + 0.10 * itcz - 0.18 * subtropDry - polarDry) * globalEnv);
	effCoverage = clamp(effCoverage + beltBias, 0.0, 0.98);
	if (effCoverage <= 0.01)
		discard;

	// 3-cell opposing zonal wind shear (equatorial easterlies vs mid-latitude westerlies/jetstreams)
	float zonalShear = -cos(lat * 4.712389);
	float zonalBend = zonalShear * mix(0.24, 0.46, isUpperLayer) + rossby * mix(0.65, 1.35, isUpperLayer);
	vec3 windDir = clRotateY(dir, driftAngle + zonalBend + seed);
	vec3 windDirRaw = clRotateY(dirRaw, driftAngle + zonalBend + seed);
	vec3 dWindX = dFdx(windDirRaw);
	vec3 dWindY = dFdy(windDirRaw);
	float tMorph = cloudMotion.y;

	// High-altitude jetstream turbulent swirling & mid-latitude cyclonic eddies (opposing N/S Coriolis spin)
	vec3 swirlDir = windDir;
	float poleMask = smoothstep(0.02, 0.18, cosLat);
	if (poleMask > 0.001) {
		vec3 eastT = normalize(vec3(windDir.z, 0.0, -windDir.x));
		vec3 northT = cross(windDir, eastT);
		vec4 sw = sampleCloudAtlasGrad(windDir, mix(2.2, 2.9, isUpperLayer),
			vec2(seed * 0.31, -seed * 0.27) + vec2(tMorph * 0.24, tMorph * 0.08), dWindX, dWindY);
		vec2 curl = sw.rg * 2.0 - 1.0;
		float swirlAng = hemi * (0.65 + 0.95 * jetBand + 0.55 * stormBelts) * (sw.b * 2.0 - 1.0);
		float sc = cos(swirlAng);
		float ss = sin(swirlAng);
		vec2 rotCurl = vec2(curl.x * sc - curl.y * ss, curl.x * ss + curl.y * sc);
		float swirlAmp = mix(
			0.042 + 0.062 * stormBelts + 0.032 * itcz,
			0.065 + 0.135 * jetBand + 0.045 * localStorm,
			isUpperLayer) * poleMask;
		swirlDir = normalize(windDir + (eastT * (rotCurl.x * 1.45) + northT * rotCurl.y) * swirlAmp);
	}

	// Perlin-Worley cumulus billows & anisotropic cirrus via seamless 256x256 texture atlas
	float q = clamp(cloudQuality, 1.0, 4.0);
	float scaleMacro = mix(1.65, 1.25, isUpperLayer);
	float scaleLocal = clamp(planetRadKm / mix(165.0, 125.0, isUpperLayer), 7.5, 85.0);
	vec2 driftA = vec2(seed * 0.137, -seed * 0.091) + vec2(tMorph * 0.18, -tMorph * 0.09);
	vec2 driftB = vec2(-seed * 0.211, seed * 0.173) + vec2(tMorph * 0.42, tMorph * 0.15);

	float localRelief = 0.5;
	float density = evalCloudDensity(
		swirlDir, dWindX, dWindY, scaleMacro, scaleLocal, surfaceBlend,
		isUpperLayer, effCoverage, localStorm, fogBlend, q,
		driftA, driftB, localRelief);
	if (density <= 0.005)
		discard;

	// Directional Beer-Lambert volumetric self-shadowing (1 fast offset tap toward primary star)
	float beerLight = 1.0;
	float powder = mix(0.70, 1.0, 1.0 - exp(-density * 2.8));
#if (NUM_LIGHTS > 0)
	if (q >= 2.0) {
		vec3 L0 = normalize(uLight[0].position.xyz);
		vec3 L0_obj = normalize(vec3(dot(L0, objAxisX), dot(L0, objAxisY), dot(L0, objAxisZ)));
		vec3 tangL = L0_obj - dir * dot(L0_obj, dir);
		float tangLen = length(tangL);
		if (tangLen > 1e-4) {
			float stepAngle = mix(0.016, 0.0045, surfaceBlend);
			vec3 sunStepDir = normalize(swirlDir + (tangL / tangLen) * stepAngle);
			vec4 sMac = sampleCloudAtlasGrad(sunStepDir, mix(scaleMacro, scaleLocal, surfaceBlend), mix(driftA, driftB, surfaceBlend), dWindX, dWindY);
			float sunShape = mix(clamp(sMac.r * 0.72 + sMac.g * 0.28, 0.0, 1.0), clamp(sMac.a * 0.72 + sMac.b * 0.28, 0.0, 1.0), isUpperLayer);
			float sunDens = smoothstep(mix(0.66, 0.18, effCoverage), 0.90, sunShape);
			beerLight = exp(-sunDens * mix(1.35, 2.25, localStorm) * (1.0 - 0.55 * isUpperLayer));
		}
	}
#endif

	// Lighting: sunlit crests with dark brooding storm-core valleys from above, self-shadowed slate undersides from below, night side dark
	vec3 litColor = vec3(0.0);
	vec3 silverAccum = vec3(0.0);
	vec3 sunsetGlowAccum = vec3(0.0);
	float maxDayLit = 0.0;
	float heightInSlab = clamp((camAltKm - altBotKm) / slabThickKm, 0.0, 1.0);
	float thickness = smoothstep(0.15, 0.85, density);
	float overcastCore = smoothstep(0.50, 0.90, effCoverage) * thickness;
	float stormTopFactor = clamp(localStorm * 0.85 + overcastCore * 0.16, 0.0, 1.0) * (1.0 - 0.65 * isUpperLayer);
#if (NUM_LIGHTS > 0)
	float darkCore = mix(0.46, 0.22, clamp(localStorm * 0.72 + atmoDense * 0.28, 0.0, 1.0));
	darkCore = mix(darkCore, 0.76, isUpperLayer * 0.65);
	float underBase = mix(0.95, darkCore, thickness * (0.65 + 0.35 * (1.0 - localRelief)));
	vec3 underTint = mix(vec3(0.98, 0.99, 1.0), vec3(0.60, 0.69, 0.82), thickness * (0.55 + 0.45 * underCloud) * (1.0 - 0.55 * isUpperLayer));
	float edgeRim = smoothstep(0.03, 0.26, density) * (1.0 - smoothstep(0.38, 0.86, density));
	float thinWisp = (1.0 - thickness) * smoothstep(0.02, 0.30, density);
	float rimProfile = clamp(edgeRim * (0.72 + 0.55 * localRelief) + thinWisp * 0.35, 0.0, 1.25);

	for (int i = 0; i < NUM_LIGHTS; ++i) {
		if (i > 0) {
			vec3 lPosAU = uLight[i].position.xyz / 149598000000.0;
			if (dot(lPosAU, lPosAU) > 2000.0)
				continue;
		}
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
		float wbStrength = smoothstep(0.20, 0.78, lSat) * 0.55 * clamp(starWhiteBalance, 0.0, 1.0);
		sunCol = mix(sunCol, vec3(max(lLum, 0.26)), wbStrength);
		float sunPeak = max(max(sunCol.r, sunCol.g), sunCol.b);

		vec3 cloudBase = mix(vec3(0.97, 0.985, 1.0), cloudTint.rgb, mix(0.18, 0.12, isUpperLayer));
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

		// Self-shadowing thickness contrast + Beer-Lambert volumetric shadow & sunlit crest bounce
		float stormTopDark = mix(1.0, mix(0.28, 0.68, localRelief), stormTopFactor);
		float topRelief = mix(0.62, 1.24, clamp(beerLight * 0.72 + localRelief * 0.38, 0.0, 1.15)) * stormTopDark * powder;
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
	litColor *= max(sceneExposure, 0.01);
	litColor = litColor / (1.0 + max(litColor - vec3(0.85), vec3(0.0)) * 0.55);
#endif

	float slabGain = mix(0.96, 1.12, smoothstep(0.8, 2.6, slabOptical));
	float inCloudVeil = clamp(1.0 - exp(-density * slabOptical * mix(1.85, 1.35, fogBlend)), 0.0, mix(0.95, 0.88, fogBlend));
	float effDensity = mix(clamp(density * slabGain, 0.0, 1.0), inCloudVeil, inCloud);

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

	float layerOpacity = clamp(layerParams.w, 0.0, 1.0);
	float maxAlpha = mix(0.94, 0.996, smoothstep(0.55, 0.90, effDensity) * smoothstep(0.45, 0.85, effCoverage) * (1.0 - isUpperLayer));
	float alpha = clamp(effDensity * cloudTint.a * layerOpacity * horizonFade, 0.0, maxAlpha) * atmoVisMask;
	if (LightFlashParams.w > 0.002) {
		litColor += LightFlashParams.rgb * LightFlashParams.w * 0.35 * (0.4 + 0.6 * (1.0 - ndotv));
	}
	if (atmoSweepActive) {
		float dBehindDeg = (rawLatNorm - AtmoScanParams.y) * 90.0;
		if (dBehindDeg > -0.35 && dBehindDeg < 6.5) {
			float leadEdge = exp(-pow(dBehindDeg / 0.24, 2.0));
			float ribbonFade = (dBehindDeg >= 0.0 && dBehindDeg <= 6.2)
				? pow(clamp(1.0 - dBehindDeg / 6.2, 0.0, 1.0), 1.85)
				: 0.0;
			vec3 holoGlow = vec3(0.58, 0.94, 1.0) * leadEdge * 0.75 + vec3(0.16, 0.78, 1.0) * ribbonFade * 0.30;
			litColor += holoGlow;
			alpha = max(alpha, leadEdge * 0.60 + ribbonFade * 0.22);
		}
	}
	frag_color = vec4(clamp(litColor, 0.0, 1.0), alpha);
}
