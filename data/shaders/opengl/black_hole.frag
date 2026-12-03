// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "attributes.glsl"
#include "lib.glsl"

uniform samplerCube texture0;

in vec2 bhUV;

// bhColor:  rgb = accretion disk tint, a = quad half-extent in BH radii (e.g. 6.5)
// bhBasisX: xyz = BH local X-axis in billboard (cx, cy, cz) space, w = camDist in BH radii
// bhBasisY: xyz = BH local Y-axis (disk normal) in billboard space, w = per-BH seed phase
// bhSkyX:   xyz = BH local X-axis in skybox cubemap space, w = background intensity
// bhSkyY:   xyz = BH local Y-axis in skybox cubemap space, w = 1.0 if skybox cubemap valid
uniform vec4 bhColor;
uniform vec4 bhBasisX;
uniform vec4 bhBasisY;
uniform vec4 bhSkyX;
uniform vec4 bhSkyY;
uniform float uTime;

out vec4 frag_color;

float bhHash31(vec3 p)
{
	p = fract(p * 0.1031);
	p += dot(p, p.yzx + 33.33);
	return fract((p.x + p.y) * p.z);
}

float bhNoise3D(vec3 p)
{
	vec3 i = floor(p);
	vec3 f = fract(p);
	f = f * f * (3.0 - 2.0 * f);

	float n000 = bhHash31(i + vec3(0.0, 0.0, 0.0));
	float n100 = bhHash31(i + vec3(1.0, 0.0, 0.0));
	float n010 = bhHash31(i + vec3(0.0, 1.0, 0.0));
	float n110 = bhHash31(i + vec3(1.0, 1.0, 0.0));
	float n001 = bhHash31(i + vec3(0.0, 0.0, 1.0));
	float n101 = bhHash31(i + vec3(1.0, 0.0, 1.0));
	float n011 = bhHash31(i + vec3(0.0, 1.0, 1.0));
	float n111 = bhHash31(i + vec3(1.0, 1.0, 1.0));

	float nx00 = mix(n000, n100, f.x);
	float nx10 = mix(n010, n110, f.x);
	float nx01 = mix(n001, n101, f.x);
	float nx11 = mix(n011, n111, f.x);

	return mix(mix(nx00, nx10, f.y), mix(nx01, nx11, f.y), f.z);
}

float bhFbm3D(vec3 p)
{
	float sum = 0.0;
	float amp = 0.5;
	for (int i = 0; i < 4; ++i) {
		sum += amp * bhNoise3D(p);
		p = p * 2.04 + vec3(11.3, 5.7, 8.9);
		amp *= 0.5;
	}
	return sum;
}

vec3 evalLensedSkybox(vec3 skyDir, float bgIntensity, float cubeMode)
{
	vec3 dir = normalize(skyDir);

	// Lensed background stars so Einstein arcs streak visibly around the shadow
	float s1 = pow(clamp(bhNoise3D(dir * 145.0), 0.0, 1.0), 22.0);
	float s2 = pow(clamp(bhNoise3D(dir * 270.0 + vec3(17.3, -9.1, 4.7)), 0.0, 1.0), 28.0);
	vec3 starTint = mix(vec3(0.75, 0.86, 1.0), vec3(1.0, 0.88, 0.72), bhHash31(floor(dir * 145.0)));
	vec3 lensedStars = starTint * (s1 * 1.45 + s2 * 1.85);

	if (cubeMode > 1.5) {
		vec4 baked = textureLod(texture0, dir, 0.0);
		float cloudMod = mix(0.45, 1.30, smoothstep(0.22, 0.76, bhFbm3D(dir * 4.8)));
		float rift = clamp(smoothstep(0.46, 0.80, bhFbm3D(dir * 5.2 + vec3(2.1, -1.7, 3.3))) * baked.a * 1.05, 0.0, 0.90);
		vec3 baseCol = baked.rgb * cloudMod * exp(-rift * vec3(1.85, 2.35, 3.05)) * 0.84;
		return (baseCol + lensedStars) * bgIntensity;
	}

	bool hasCube = (cubeMode > 0.5);
	const vec3 planeNormal = vec3(0.051930, 0.998651, 0.0);
	float lat = abs(dot(dir, planeNormal));

	float bandTight = exp(-lat * 9.0);
	float bandWide = exp(-lat * 2.8);

	const vec3 coreDir = vec3(0.986904, 0.0, 0.161306);
	vec3 eqDir = normalize(vec3(dir.x, 0.0, dir.z) + vec3(1e-5, 0.0, 0.0));
	float coreAlignRaw = max(dot(eqDir, coreDir) * 0.5 + 0.5, 0.0);
	float coreAlign = coreAlignRaw * coreAlignRaw * coreAlignRaw;
	float coreBulge = exp(-lat * 4.8) * coreAlign;

	float rift = 0.0;
	if (lat < 0.55) {
		rift = smoothstep(0.42, 0.72, bhFbm3D(dir * 5.5 + vec3(1.7, 0.0, -2.3))) * exp(-lat * 11.0) * smoothstep(0.55, 0.45, lat);
	}

	float nebWarm = 0.0;
	float nebCool = 0.0;
	if (lat < 0.95) {
		float nebEdge = smoothstep(0.95, 0.85, lat);
		nebWarm = smoothstep(0.56, 0.84, bhFbm3D(dir * 3.8 + vec3(4.1, 1.3, -2.7))) * exp(-lat * 5.2) * nebEdge;
		nebCool = smoothstep(0.58, 0.85, bhFbm3D(dir * 4.6 + vec3(-3.2, 2.4, 5.1))) * exp(-lat * 4.2) * nebEdge;
	}

	vec3 baseCol = hasCube
		? textureLod(texture0, dir, 0.0).xyz * (0.24 + 0.76 * bandWide)
		: vec3(0.015, 0.018, 0.025) * bandWide;
	vec3 discGlow = vec3(0.055, 0.048, 0.052) * bandTight + vec3(0.11, 0.082, 0.048) * coreBulge;
	vec3 nebGlow = vec3(0.14, 0.055, 0.05) * nebWarm + vec3(0.04, 0.075, 0.13) * nebCool;

	vec3 sky = baseCol + (discGlow + nebGlow) * (1.0 - rift * 0.72) + lensedStars;
	return sky * (bgIntensity * 0.85);
}

void evalAccretionDisk(vec3 hit, vec3 rayDir, float rHit, float rIn, float rOut, float seedPhase, float t, vec3 diskTint, out vec3 emitCol, out float stepAlpha)
{
	float u = clamp((rHit - rIn) / max(rOut - rIn, 0.001), 0.0, 1.0);

	// Radial structure: crisp ISCO inner rim, turbulent mid-disk, smooth wispy outer tail
	float innerEdge = smoothstep(0.0, 0.06, u);
	float outerEdge = pow(1.0 - smoothstep(0.22, 1.0, u), 1.55);
	float radialProfile = innerEdge * outerEdge * (0.42 + 1.18 * exp(-u * 3.1));

	// Keplerian differential rotation & spiral plasma filaments (seam-free via cos/sin)
	float ang = atan(hit.z, hit.x);
	float omega = 1.55 * pow(max(rHit / rIn, 1.0), -1.35);
	float swirlAng = ang - t * omega - log(max(rHit, 0.2)) * 3.2 + seedPhase * 6.2831;
	float swirlAng2 = ang - t * (omega * 0.72) - log(max(rHit, 0.2)) * 5.8 + seedPhase * 12.566;

	vec3 samplePos = vec3(cos(swirlAng) * (1.2 + u * 2.2), sin(swirlAng) * (1.2 + u * 2.2), rHit * 1.45 + seedPhase * 7.0);
	vec3 samplePosFine = vec3(cos(swirlAng2) * (2.6 + u * 4.5), sin(swirlAng2) * (2.6 + u * 4.5), rHit * 3.6 - t * 0.22);

	float bands = bhFbm3D(samplePos);
	float wisps = bhFbm3D(samplePosFine);
	float rings = 0.5 + 0.5 * sin(rHit * 6.8 + bands * 3.2 - t * 0.45);
	float plasmaDensity = clamp((bands * 0.62 + wisps * 0.38) * (0.68 + 0.42 * rings), 0.0, 1.25);

	// Relativistic Doppler beaming (approaching side brighter & warmer, receding dimmer)
	vec3 tang = normalize(vec3(-hit.z, 0.0, hit.x));
	float dopplerCos = dot(tang, -rayDir);
	float beta = 0.38 * sqrt(rIn / max(rHit, rIn));
	float gamma = inversesqrt(max(1.0 - beta * beta, 0.15));
	float dopplerFactor = 1.0 / (gamma * max(1.0 - beta * dopplerCos, 0.38));
	float beaming = clamp(pow(dopplerFactor, 2.0), 0.34, 2.45);

	// Cooler Sagittarius A* palette: rich golden-yellow/amber inner core fading to ionized blue at outer edges
	float edgeBlueShift = smoothstep(0.26, 0.90, u);
	float temp = clamp((1.0 - u * 0.78) * 0.65 + plasmaDensity * 0.28 + (dopplerFactor - 1.0) * 0.32, 0.0, 1.2);

	vec3 innerAmber = diskTint * vec3(0.72, 0.34, 0.09);
	vec3 innerGold = mix(diskTint * vec3(1.08, 0.84, 0.44), vec3(1.0, 0.88, 0.56), 0.45);
	vec3 innerHot = mix(innerGold, vec3(1.0, 0.95, 0.82), 0.55);

	vec3 warmCol = mix(innerAmber, innerGold, smoothstep(0.18, 0.62, temp));
	warmCol = mix(warmCol, innerHot, smoothstep(0.68, 1.12, temp));

	vec3 outerCyan = vec3(0.42, 0.70, 0.98);
	vec3 outerDeepBlue = vec3(0.20, 0.42, 0.86);
	vec3 outerBlueCol = mix(outerCyan, outerDeepBlue, smoothstep(0.42, 0.95, u)) * (0.65 + 0.55 * plasmaDensity);

	vec3 plasmaCol = mix(warmCol, outerBlueCol, edgeBlueShift);

	// Gravitational redshift near the inner edge
	float gravRedshift = sqrt(max(1.0 - 0.62 / max(rHit, 0.70), 0.15));
	float intensity = radialProfile * (0.28 + 1.05 * plasmaDensity) * beaming * (0.58 + 0.42 * gravRedshift);

	stepAlpha = clamp(radialProfile * (0.44 + 0.56 * plasmaDensity), 0.0, 0.92);
	emitCol = plasmaCol * intensity * stepAlpha * 1.15;
}

void main(void)
{
	float extent = max(bhColor.a, 4.0);
	vec2 p = (bhUV * 2.0 - 1.0) * extent;
	float qR = length(p);

	float quadFade = 1.0 - smoothstep(extent * 0.76, extent * 0.99, qR);
	if (quadFade <= 0.001)
		discard;

	vec3 bX = normalize(bhBasisX.xyz);
	vec3 bY = normalize(bhBasisY.xyz);
	vec3 bZ = normalize(cross(bX, bY));

	float D = max(bhBasisX.w, 1.35);
	vec3 ro_bb = vec3(0.0, 0.0, -D);
	vec3 rd_bb = normalize(vec3(p.x, p.y, D));

	vec3 ro = vec3(dot(ro_bb, bX), dot(ro_bb, bY), dot(ro_bb, bZ));
	vec3 rd = normalize(vec3(dot(rd_bb, bX), dot(rd_bb, bY), dot(rd_bb, bZ)));

	const float rBound = 7.2;
	float bSphere = dot(ro, rd);
	float cSphere = dot(ro, ro) - rBound * rBound;
	if (cSphere > 0.0) {
		float disc = bSphere * bSphere - cSphere;
		if (disc < 0.0)
			discard;
		float tEnter = -bSphere - sqrt(disc);
		if (tEnter > 0.0)
			ro += rd * tEnter;
	}

	// Schwarzschild parameters calibrated for flat-normalized geodesic stepping:
	// r_s = 0.65 -> photon sphere r_ph = 0.975, apparent shadow radius ~ 1.0
	const float rHorizon = 0.65;
	const float rPhoton = 0.975;
	const float rIn = 1.38;
	const float rOut = 5.40;

	float t = mod(uTime * 0.42, 1024.0);
	float seedPhase = bhBasisY.w;
	vec3 diskTint = clamp(bhColor.rgb, vec3(0.25), vec3(1.0));

	vec3 pos = ro;
	vec3 vel = rd;
	vec3 L = cross(pos, vel);
	float h2 = dot(L, L);

	vec3 accumCol = vec3(0.0);
	float transmittance = 1.0;
	bool hitHorizon = false;
	float minR = length(pos);

	for (int i = 0; i < 96; ++i) {
		float r2 = dot(pos, pos);
		float r = sqrt(r2);
		minR = min(minR, r);

		if (r < rHorizon) {
			hitHorizon = true;
			break;
		}
		if (r > rBound + 0.5 && dot(pos, vel) > 0.0)
			break;

		float dt = clamp(r * 0.075, 0.032, 0.34);
		float invR5 = 1.0 / max(r2 * r2 * r, 1e-4);
		vec3 acc = -1.5 * rHorizon * h2 * pos * invR5;

		vec3 nextVel = normalize(vel + acc * dt);
		vec3 nextPos = pos + nextVel * dt;

		// Equatorial plane crossing (thin accretion disk at y = 0)
		if ((pos.y > 0.0 && nextPos.y <= 0.0) || (pos.y < 0.0 && nextPos.y >= 0.0)) {
			float denom = max(abs(pos.y) + abs(nextPos.y), 1e-5);
			float frac = abs(pos.y) / denom;
			vec3 hit = mix(pos, nextPos, frac);
			float rHit = length(hit.xz);

			if (rHit > rIn && rHit < rOut) {
				vec3 stepCol;
				float stepAlpha;
				evalAccretionDisk(hit, nextVel, rHit, rIn, rOut, seedPhase, t, diskTint, stepCol, stepAlpha);
				accumCol += transmittance * stepCol;
				transmittance *= (1.0 - stepAlpha);
				if (transmittance < 0.01)
					break;
			}
		}

		pos = nextPos;
		vel = nextVel;
		minR = min(minR, length(pos));
	}

	// Razor-sharp photon ring right around the shadow boundary + soft gravitational lensing halo
	float ringDist = max(0.0, minR - rPhoton);
	float photonRing = hitHorizon ? 0.0 : exp(-ringDist * 26.0) * 0.85;
	float haloGlow = hitHorizon ? 0.0 : exp(-max(0.0, minR - rPhoton) * 1.45) * 0.10;
	vec3 ringCol = mix(diskTint, vec3(1.0, 0.94, 0.80), 0.55) * photonRing;
	vec3 haloCol = mix(diskTint, vec3(0.45, 0.72, 1.0), 0.35) * haloGlow;

	accumCol += transmittance * (ringCol + haloCol);

	// Soft filmic tone-mapping on HDR accretion plasma/photon ring only
	vec3 diskCol = (1.0 - exp(-accumCol * 1.15)) * quadFade;
	float glowAlpha = clamp((1.0 - transmittance) + (photonRing * 0.75 + haloGlow) * transmittance, 0.0, 1.0);

	// Gravitational lensing of the skybox & Einstein arcs for escaping rays
	float lensWeight = 0.0;
	vec3 lensedSky = vec3(0.0);
	if (!hitHorizon) {
		float bendAngle = acos(clamp(dot(vel, rd), -1.0, 1.0));
		lensWeight = smoothstep(0.014, 0.14, bendAngle) * quadFade;
		if (lensWeight > 0.002) {
			vec3 sX = normalize(bhSkyX.xyz);
			vec3 sY = normalize(bhSkyY.xyz);
			vec3 sZ = normalize(cross(sX, sY));
			vec3 skyDir = normalize(vel.x * sX + vel.y * sY + vel.z * sZ);
			lensedSky = evalLensedSkybox(skyDir, bhSkyX.w, bhSkyY.w);
		}
	}

	vec3 finalCol = diskCol + transmittance * lensedSky * lensWeight;
	float finalAlpha = hitHorizon ? 1.0 : clamp(max(glowAlpha, lensWeight), 0.0, 1.0) * quadFade;

	frag_color = vec4(finalCol, finalAlpha);
}
