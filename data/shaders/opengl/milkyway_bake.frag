// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "attributes.glsl"
#include "lib.glsl"

uniform sampler2D texture0; // r=d (sector density), g=dArm, b=dBroad, a=kPeak
uniform vec4 uGalPos;       // xyz = observer position relative to galactic core (ly), w = galRad
uniform vec4 uFaceInfo;     // x = cubemap face index [0..5]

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

float fbm3(vec3 p)
{
	float sum = 0.0;
	float amp = 0.5;
	for (int i = 0; i < 3; ++i) {
		sum += amp * noise3(p);
		p = p * 2.05 + vec3(9.7, 4.3, 12.1);
		amp *= 0.5;
	}
	return sum * (1.0 / 0.875);
}

vec3 cubeFaceDir(int face, vec2 uv)
{
	float u = uv.x;
	float v = uv.y;
	if (face == 0) return normalize(vec3( 1.0, -v, -u));
	if (face == 1) return normalize(vec3(-1.0, -v,  u));
	if (face == 2) return normalize(vec3( u,  1.0,  v));
	if (face == 3) return normalize(vec3( u, -1.0, -v));
	if (face == 4) return normalize(vec3( u, -v,  1.0));
	return normalize(vec3(-u, -v, -1.0));
}

void main(void)
{
	int face = int(uFaceInfo.x + 0.5);
	vec3 skyDir = cubeFaceDir(face, vNDC);

	// Convert OpenGL cubemap skyDir to Pioneer galactic/sector space (inverse of Zup_to_Yup)
	vec3 rayDir = normalize(vec3(skyDir.z, skyDir.x, skyDir.y));
	vec3 ro = uGalPos.xyz;
	float galRad = uGalPos.w;
	float boundRad = galRad * 1.04;
	const float ZMAX = 4600.0;

	// Analytical intersection with 3D galactic bounding cylinder (r <= boundRad)
	float a = dot(rayDir.xy, rayDir.xy);
	float b = dot(ro.xy, rayDir.xy);
	float c = dot(ro.xy, ro.xy) - boundRad * boundRad;

	float tCyl0 = -1e9;
	float tCyl1 = 1e9;
	if (a > 1e-8) {
		float disc = b * b - a * c;
		if (disc < 0.0) {
			frag_color = vec4(0.0, 0.0, 0.0, 1.0);
			return;
		}
		float sq = sqrt(disc);
		tCyl0 = (-b - sq) / a;
		tCyl1 = (-b + sq) / a;
	} else if (c > 0.0) {
		frag_color = vec4(0.0, 0.0, 0.0, 1.0);
		return;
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
		frag_color = vec4(0.0, 0.0, 0.0, 1.0);
		return;
	}

	float tNear = max(max(tCyl0, tSlab0), 0.0);
	float tFar = min(tCyl1, tSlab1);
	if (tNear >= tFar) {
		frag_color = vec4(0.0, 0.0, 0.0, 1.0);
		return;
	}

	const int STEPS = 64;
	const float fSteps = 64.0;
	const float MAX_SPAN = 95000.0;
	float coreDist = length(ro);
	float nearMin = mix(1050.0, 1400.0, smoothstep(1000.0, 8000.0, coreDist));
	float outOfPlane = smoothstep(450.0, 2200.0, abs(ro.z));

	float tPrev = tNear;
	vec3 accumCol = vec3(0.0);
	vec3 transmittance = vec3(1.0);
	float dustOptical = 0.0;

	for (int i = 0; i < STEPS; ++i) {
		if (tPrev >= tFar)
			break;

		float sNext = float(i + 1) / fSteps;
		float tNext = tNear + MAX_SPAN * (0.18 * sNext + 0.82 * sNext * sNext);
		float tEnd = min(tNext, tFar);
		float t = 0.5 * (tPrev + tEnd);
		float stepLen = max(tEnd - tPrev, 1.0);
		tPrev = tEnd;

		vec3 p = ro + rayDir * t;
		float rXY = length(p.xy);
		if (rXY > boundRad || (abs(p.z) > 2600.0 && rXY > 15000.0))
			continue;

		vec2 uv = (p.xy / galRad) * 0.5 + 0.5;
		vec4 gal = texture(texture0, uv);
		float d = gal.r;
		float dArm = gal.g;
		float dBroad = gal.b;

		if (dBroad < 0.010 && d < 0.010)
			continue;

		// Vertical disc scale height matching DensityMapGalaxy::GetSectorDensity
		float dropoffScale = max(1.0, 3.6 - d * 2.4);
		float hZ = 1400.0 / dropoffScale;
		float discZ = exp(-abs(p.z) / hZ);

		// 3D ellipsoidal galactic bulge
		float bulge3D = exp(-(dot(p.xy, p.xy) / (8500.0 * 8500.0) + (p.z * p.z) / (1550.0 * 1550.0)));

		if (discZ < 0.025 && bulge3D < 0.015)
			continue;

		// Smooth 3D macro dust column (tracks midplane & spiral arm dust troughs)
		float dustZ = exp(-(p.z * p.z) / (380.0 * 380.0));
		float trough = clamp((dArm - d) * 3.5, 0.0, 1.0);
		float macroDust = dustZ * smoothstep(0.05, 0.30, dBroad) * (0.45 + 0.85 * trough + 0.35 * bulge3D) * smoothstep(600.0, 3000.0, t);
		dustOptical += macroDust * 0.00018 * stepLen;
		vec3 stepTrans = exp(-macroDust * 0.00014 * stepLen * vec3(0.84, 1.00, 1.22));

		// Near-field suppression so galactic poles remain pitch black
		float farField = smoothstep(nearMin, nearMin + 5400.0, t);

		// Smooth 3D macro starlight emission
		float innerWarm = exp(-rXY / 18000.0);
		vec3 outerArmCol = vec3(0.64, 0.68, 0.78);
		vec3 innerArmCol = vec3(0.88, 0.78, 0.68);
		vec3 armCol = mix(outerArmCol, innerArmCol, innerWarm) * smoothstep(0.05, 0.55, d) * discZ;
		vec3 bulgeCol = vec3(0.95, 0.84, 0.68) * bulge3D * (0.55 + 0.45 * d);
		vec3 broadWash = mix(vec3(0.46, 0.50, 0.60), vec3(0.72, 0.62, 0.52), innerWarm) * smoothstep(0.05, 0.45, dBroad) * discZ;

		vec3 emis = (armCol * 0.000095 + bulgeCol * 0.000185 + broadWash * 0.000028) * farField * stepLen;
		accumCol += transmittance * emis;
		transmittance *= stepTrans;

		if (max(transmittance.r, max(transmittance.g, transmittance.b)) < 0.02)
			break;
	}

	// Gaussian closest-approach core halo bloom (strictly zero at galactic poles, faded inside core)
	float coreDistFade = smoothstep(2500.0, 9000.0, coreDist);
	float tClosest = max(-dot(ro, rayDir), 0.0);
	float rCore = length(ro + rayDir * tClosest);
	float coreSil = mix(0.45, 1.0, clamp(dot(transmittance, vec3(0.3333)), 0.0, 1.0));
	vec3 coreBloom = (vec3(1.00, 0.90, 0.74) * exp(-(rCore * rCore) / (3600.0 * 3600.0)) * 0.19
		+ vec3(0.86, 0.72, 0.54) * exp(-(rCore * rCore) / (9000.0 * 9000.0)) * 0.095) * coreSil * coreDistFade;

	// Out-of-plane & core exposure adaptation + dark-adapted filmic tone mapping
	float inCore = 1.0 - smoothstep(1500.0, 11000.0, coreDist);
	float exposure = mix(1.0, 2.1, outOfPlane) * mix(1.0, 0.50, inCore);
	vec3 hdr = (accumCol + coreBloom) * exposure;
	float L = max(dot(hdr, vec3(0.299, 0.587, 0.114)), 1e-6);
	float L_mapped = (L * 0.96) / (1.0 + 1.48 * L);
	float L_out = pow(clamp(L_mapped, 0.0, 0.56), 1.12);
	vec3 finalCol = clamp(hdr * (L_out / L), 0.0, 1.0);
	float dustCol = clamp(1.0 - exp(-dustOptical), 0.0, 1.0);

	frag_color = vec4(finalCol, dustCol);
}
