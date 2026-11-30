// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "attributes.glsl"
#include "lib.glsl"

uniform sampler2D texture0; // r=d (sector density), g=dArm, b=dBroad, a=kPeak

uniform vec4 uCamPos;   // xyz = camOriginLy, w = m_zoom
uniform vec4 uCamRight; // xyz = camRight * aspect * tanHalfFov, w = m_macroAlpha
uniform vec4 uCamUp;    // xyz = camUp * tanHalfFov, w = m_regionalAlpha
uniform vec4 uCamFwd;   // xyz = camFwd, w = galRad
uniform vec4 uCorePos;  // xyz = corePosLy, w = unused

in vec2 vNDC;

out vec4 frag_color;

float hash31(vec3 p)
{
	p = fract(p * 0.1031);
	p += dot(p, p.yzx + 33.33);
	return fract((p.x + p.y) * p.z);
}

float noise3(vec3 x)
{
	vec3 i = floor(x);
	vec3 f = fract(x);
	vec3 u = f * f * (3.0 - 2.0 * f);

	float n000 = hash31(i + vec3(0.0, 0.0, 0.0));
	float n100 = hash31(i + vec3(1.0, 0.0, 0.0));
	float n010 = hash31(i + vec3(0.0, 1.0, 0.0));
	float n110 = hash31(i + vec3(1.0, 1.0, 0.0));
	float n001 = hash31(i + vec3(0.0, 0.0, 1.0));
	float n101 = hash31(i + vec3(1.0, 0.0, 1.0));
	float n011 = hash31(i + vec3(0.0, 1.0, 1.0));
	float n111 = hash31(i + vec3(1.0, 1.0, 1.0));

	float nx00 = mix(n000, n100, u.x);
	float nx10 = mix(n010, n110, u.x);
	float nx01 = mix(n001, n101, u.x);
	float nx11 = mix(n011, n111, u.x);

	float nxy0 = mix(nx00, nx10, u.y);
	float nxy1 = mix(nx01, nx11, u.y);
	return mix(nxy0, nxy1, u.z);
}

float interleavedGradientNoise(vec2 xy)
{
	return fract(52.9829189 * fract(dot(xy, vec2(0.06711056, 0.00583715))));
}

void main(void)
{
	float macroAlpha = uCamRight.w;
	if (macroAlpha <= 0.005)
		discard;

	float galRad = uCamFwd.w;
	float boundRad = galRad * 1.04;
	const float ZMAX = 4200.0;

	vec3 rayDir = normalize(uCamFwd.xyz + vNDC.x * uCamRight.xyz + vNDC.y * uCamUp.xyz);
	vec3 ro = uCamPos.xyz - uCorePos.xyz;

	// Analytical intersection with 3D galactic bounding cylinder (r <= boundRad)
	float a = dot(rayDir.xy, rayDir.xy);
	float b = dot(ro.xy, rayDir.xy);
	float c = dot(ro.xy, ro.xy) - boundRad * boundRad;

	float tCyl0 = -1e9;
	float tCyl1 = 1e9;
	if (a > 1e-8) {
		float disc = b * b - a * c;
		if (disc < 0.0)
			discard;
		float sq = sqrt(disc);
		tCyl0 = (-b - sq) / a;
		tCyl1 = (-b + sq) / a;
	} else if (c > 0.0) {
		discard;
	}

	// Analytical intersection with vertical slab (|z| <= ZMAX)
	float tSlab0 = -1e9;
	float tSlab1 = 1e9;
	if (abs(rayDir.z) > 1e-6) {
		float tz0 = (-ZMAX - ro.z) / rayDir.z;
		float tz1 = (ZMAX - ro.z) / rayDir.z;
		tSlab0 = min(tz0, tz1);
		tSlab1 = max(tz0, tz1);
	} else if (abs(ro.z) > ZMAX) {
		discard;
	}

	float tNear = max(max(tCyl0, tSlab0), 0.0);
	float tFar = min(tCyl1, tSlab1);
	if (tNear >= tFar)
		discard;

	int steps = int(mix(22.0, 34.0, smoothstep(80.0, 1800.0, uCamPos.w)));
	float fSteps = float(steps);
	float dither = interleavedGradientNoise(gl_FragCoord.xy);
	float nearBias = 0.65 * (1.0 - smoothstep(1500.0, 22000.0, length(ro)));

	float tPrev = tNear;

	vec3 accumCol = vec3(0.0);
	vec3 bloomCol = vec3(0.0);
	vec3 transmittance = vec3(1.0);

	for (int i = 0; i < steps; ++i) {
		float sNext = float(i + 1) / fSteps;
		float sMid = (float(i) + dither) / fSteps;

		float warpNext = mix(sNext, sNext * sNext, nearBias);
		float warpMid = mix(sMid, sMid * sMid, nearBias);

		float tNext = mix(tNear, tFar, warpNext);
		float t = mix(tNear, tFar, warpMid);
		float stepLen = max(tNext - tPrev, 1.0);
		tPrev = tNext;

		vec3 p = ro + rayDir * t;
		float rXY = length(p.xy);
		if (rXY > boundRad || (abs(p.z) > 2600.0 && rXY > 14000.0))
			continue;

		vec2 uv = (p.xy / galRad) * 0.5 + 0.5;
		vec4 gal = texture(texture0, uv);
		float d = gal.r;
		float dArm = gal.g;
		float dBroad = gal.b;
		float kPeak = gal.a;

		if (dBroad < 0.008 && d < 0.008)
			continue;

		// Exact Pioneer 3D vertical scale height from DensityMapGalaxy::GetSectorDensity
		float dropoffScale = max(1.0, 3.5 - d * 2.5);
		float hZ = 1950.0 / dropoffScale;
		float discZ = exp(-abs(p.z) / hZ);

		// 3D ellipsoidal galactic bulge
		float bulge3D = exp(-(dot(p.xy, p.xy) / (9200.0 * 9200.0) + (p.z * p.z) / (2400.0 * 2400.0)));

		if (discZ < 0.025 && bulge3D < 0.015)
			continue;

		// Distance-adaptive multi-LOD 3D procedural clouds (2 noise calls standard, 3rd only very close & near midplane)
		float lodMid = smoothstep(48000.0, 6000.0, t);
		float lodFine = smoothstep(6500.0, 1400.0, t);

		float nCoarse = noise3(p * 0.00050);
		float nMid = noise3(p * 0.0019 + vec3(nCoarse * 1.2, -nCoarse * 1.0, 0.4));
		float cloudFbm = mix(nCoarse, nMid, 0.45 + 0.15 * lodMid);

		float dustFil = pow(1.0 - abs(2.0 * nMid - 1.0), 2.3);
		if (t < 6500.0 && abs(p.z) < 850.0 && lodFine > 0.01) {
			float nFine = noise3(p * 0.0062 + vec3(4.2, 1.7, 2.9));
			cloudFbm = mix(cloudFbm, nFine, 0.28 * lodFine);
			float dustFine = pow(1.0 - abs(2.0 * nFine - 1.0), 2.3);
			dustFil = mix(dustFil, dustFine, 0.35 * lodFine);
		}

		// Sculpted Hubble cloud edges (crisp filamentary boundaries instead of uniform haze)
		float cloudEdge = smoothstep(0.24, 0.78, cloudFbm);
		float nurserySharp = smoothstep(0.40, 0.86, cloudFbm);

		// True 3D molecular dust lanes confined near midplane with soft Hubble sepia/taupe scatter
		float dustZ = exp(-(p.z * p.z) / (340.0 * 340.0));
		float interArm = smoothstep(0.04, 0.32, dBroad) * clamp(1.0 - smoothstep(0.18, 0.54, d), 0.18, 1.0);
		float trough = clamp((dArm - d) * 4.5, 0.0, 1.0);
		float barDust = 0.24 * bulge3D * smoothstep(650.0, 3500.0, rXY);
		float dust = (trough * 0.85 + dustFil * (0.35 + 1.05 * trough) * smoothstep(0.04, 0.30, dArm) + dustFil * barDust)
			* dustZ * smoothstep(0.03, 0.22, dBroad);

		// Wavelength-dependent Beer-Lambert extinction (backlit dust turns rusty-mahogany)
		vec3 stepTrans = exp(-dust * 0.00058 * stepLen * vec3(0.68, 1.08, 1.52));

		// Balanced soft sepia-amber inter-arm dust separating the blue-white arms
		vec3 dustWarmCol = mix(vec3(0.48, 0.30, 0.18), vec3(0.70, 0.50, 0.30), clamp(bulge3D * 0.55 + nCoarse * 0.65, 0.0, 1.0));
		float dustGlow = (dust * 0.85 + interArm * (0.35 + 0.85 * dustFil) * dustZ) * clamp(dBroad * 1.4 + dArm * 0.9, 0.12, 1.35);

		// Smooth Population-II older-disc honey-gold wash radiating softly from inner/mid arms
		float warmDisc = smoothstep(0.03, 0.42, dBroad * 0.75 + dArm * 0.25) * exp(-rXY / 26000.0) * discZ;
		vec3 warmWashCol = mix(vec3(0.72, 0.48, 0.26), vec3(0.96, 0.78, 0.46), exp(-rXY / 14000.0));

		// Vibrant Hubble emission palette
		vec3 bulgeCol = vec3(1.00, 0.86, 0.58) * (bulge3D * (0.58 + 0.42 * d) + 0.26 * exp(-(rXY * rXY) / (3000.0 * 3000.0)) * discZ);

		float armMask = smoothstep(0.05, 0.55, d) * discZ;
		vec3 armCol = mix(vec3(0.42, 0.68, 1.00), vec3(0.78, 0.90, 1.00), cloudEdge) * armMask * (0.35 + 1.20 * cloudEdge);

		float nurseryMask = smoothstep(0.06, 0.52, kPeak) * nurserySharp * discZ * smoothstep(5500.0, 9000.0, rXY);
		vec3 obCol = vec3(0.78, 0.94, 1.00) * nurseryMask * 2.40;

		float hiiCore = smoothstep(0.22, 0.72, kPeak) * smoothstep(0.38, 0.82, cloudFbm) * discZ * smoothstep(5500.0, 9000.0, rXY);
		vec3 hiiCol = vec3(1.00, 0.34, 0.46) * hiiCore * 2.25;

		vec3 nurseryEmis = (obCol * 0.00080 + hiiCol * 0.00095) * stepLen;
		vec3 dustEmis = dustWarmCol * dustGlow * 0.00036 * stepLen;
		vec3 warmWashEmis = warmWashCol * warmDisc * 0.00038 * stepLen;
		vec3 brightEmis = (bulgeCol * 0.00036 + armCol * 0.00046) * stepLen + nurseryEmis;

		accumCol += transmittance * (brightEmis + warmWashEmis + dustEmis);
		bloomCol += transmittance * (max(brightEmis - vec3(0.014), vec3(0.0)) * 0.70 + nurseryEmis * 1.35 + warmWashEmis * 0.30);
		transmittance *= stepTrans;

		if (max(transmittance.r, max(transmittance.g, transmittance.b)) < 0.02)
			break;
	}

	// Soft analytical 3D closest-approach core bloom (radiant cream-white nucleus + warm golden-amber halo)
	float tClosest = max(-dot(ro, rayDir), 0.0);
	float rCore = length(ro + rayDir * tClosest);
	float coreSil = mix(0.42, 1.0, clamp(dot(transmittance, vec3(0.3333)), 0.0, 1.0));
	vec3 coreBloom = (vec3(1.00, 0.94, 0.80) * exp(-rCore / 2800.0) * 0.55
		+ vec3(1.00, 0.78, 0.42) * exp(-rCore / 11500.0) * 0.34) * coreSil;

	vec3 hdr = accumCol + bloomCol * 0.70 + coreBloom;

	// Zoom-adaptive brightness boost: bright and vibrant when zoomed out, crisp contrast up close
	float zoomBright = mix(0.95, 1.58, smoothstep(150.0, 2200.0, uCamPos.w));
	hdr *= zoomBright;

	// Hue-preserving filmic tone mapping (asymptotes cleanly below 1.0 so core keeps detail)
	float L = max(dot(hdr, vec3(0.299, 0.587, 0.114)), 1e-5);
	float L_out = pow(clamp((L * 1.38) / (1.0 + 1.40 * L), 0.0, 0.97), 0.90);
	vec3 finalCol = clamp(hdr * (L_out / L), 0.0, 1.0);

	float opacity = clamp(1.0 - dot(transmittance, vec3(0.3333)), 0.0, 1.0);
	float alpha = clamp(max(opacity, L_out * 1.40), 0.0, 1.0) * macroAlpha;
	if (alpha < 0.003)
		discard;

	frag_color = vec4(finalCol, alpha);
}
