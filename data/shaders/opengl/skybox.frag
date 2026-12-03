// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "attributes.glsl"
#include "lib.glsl"

uniform samplerCube texture0;
uniform vec4 skyParams;

in vec3 v_texCoord;

out vec4 frag_color;

float skyHash31(vec3 p)
{
	p = fract(p * 0.1031);
	p += dot(p, p.yzx + 33.33);
	return fract((p.x + p.y) * p.z);
}

float skyNoise3D(vec3 p)
{
	vec3 i = floor(p);
	vec3 f = fract(p);
	f = f * f * (3.0 - 2.0 * f);

	float n000 = skyHash31(i + vec3(0.0, 0.0, 0.0));
	float n100 = skyHash31(i + vec3(1.0, 0.0, 0.0));
	float n010 = skyHash31(i + vec3(0.0, 1.0, 0.0));
	float n110 = skyHash31(i + vec3(1.0, 1.0, 0.0));
	float n001 = skyHash31(i + vec3(0.0, 0.0, 1.0));
	float n101 = skyHash31(i + vec3(1.0, 0.0, 1.0));
	float n011 = skyHash31(i + vec3(0.0, 1.0, 1.0));
	float n111 = skyHash31(i + vec3(1.0, 1.0, 1.0));

	float nx00 = mix(n000, n100, f.x);
	float nx10 = mix(n010, n110, f.x);
	float nx01 = mix(n001, n101, f.x);
	float nx11 = mix(n011, n111, f.x);

	return mix(mix(nx00, nx10, f.y), mix(nx01, nx11, f.y), f.z);
}

float skyFbm3D(vec3 p)
{
	float sum = 0.0;
	float amp = 0.5;
	for (int i = 0; i < 4; ++i) {
		sum += amp * skyNoise3D(p);
		p = p * 2.08 + vec3(7.1, 13.3, 5.7);
		amp *= 0.5;
	}
	return sum * (1.0 / 0.9375);
}

const mat3 kOctRot = mat3(
	 0.00,  0.80,  0.60,
	-0.80,  0.36, -0.48,
	-0.60, -0.48,  0.64
);

float skyFbmRot(vec3 p, int octaves)
{
	float sum = 0.0;
	float amp = 0.5;
	float norm = 0.0;
	for (int i = 0; i < 6; ++i) {
		if (i >= octaves)
			break;
		sum += amp * skyNoise3D(p);
		norm += amp;
		p = (kOctRot * p) * 2.07 + vec3(5.3, 11.7, 3.1);
		amp *= 0.5;
	}
	return sum / norm;
}

void main( void )
{
	vec3 dir = normalize(v_texCoord);
	if (skyParams.x >= 0.5) {
		vec4 baked = texture(texture0, dir);
		if (max(baked.r, max(baked.g, baked.b)) < 0.002) {
			frag_color = vec4(0.0, 0.0, 0.0, 1.0);
			return;
		}

		vec3 cloudShift = skyParams.yzw;
		vec3 p = dir * 3.4 + cloudShift;
		float q1 = skyFbmRot(p, 4);
		float q2 = skyFbmRot(p + vec3(5.2, 1.3, -3.7), 3);
		vec3 warp = vec3(q1 - 0.5, q2 - 0.5, (q1 + q2) * 0.5 - 0.5);

		// Crisp billowing luminous star clouds (6 octaves -> sharp even when zoomed in)
		float starCloud = skyFbmRot(p * 1.45 + warp * 1.65, 6);
		float cloudMod = mix(0.45, 1.30, smoothstep(0.22, 0.76, starCloud));

		// Craggy, lacy foreground dark molecular dust nebulae (Great Rift / Coal Sack)
		float dBase = skyFbmRot(dir * 5.0 + warp * 2.1 + cloudShift * 1.2, 6);
		float dFine = skyFbmRot(dir * 14.0 + warp * 1.35 + vec3(-4.1, 7.3, 2.9), 4);
		float dRidge = 1.0 - abs(2.0 * dFine - 1.0);
		float dustShape = smoothstep(0.46, 0.80, dBase * 0.65 + dFine * 0.35)
						+ smoothstep(0.72, 0.96, dRidge) * 0.30 * smoothstep(0.38, 0.68, dBase);
		float rift = clamp(dustShape * baked.a * 1.05, 0.0, 0.90);

		// Wavelength-dependent dark-nebula absorption (crisp dark patches + warm sepia edges)
		vec3 dustTrans = exp(-rift * vec3(1.85, 2.35, 3.05));
		vec3 cloudTint = mix(vec3(0.86, 0.91, 1.04), vec3(1.06, 0.95, 0.87), smoothstep(0.28, 0.74, q2));

		vec3 sky = baked.rgb * cloudMod * cloudTint * dustTrans;
		float lum = dot(sky, vec3(0.299, 0.587, 0.114));
		sky *= mix(0.10, 1.0, smoothstep(0.004, 0.042, lum)) * 0.84;
		frag_color = vec4(sky * material.emission.xyz, 1.0);
		return;
	}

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
		rift = smoothstep(0.42, 0.72, skyFbm3D(dir * 5.5 + vec3(1.7, 0.0, -2.3))) * exp(-lat * 11.0) * smoothstep(0.55, 0.45, lat);
	}

	float nebWarm = 0.0;
	float nebCool = 0.0;
	if (lat < 0.95) {
		float nebEdge = smoothstep(0.95, 0.85, lat);
		nebWarm = smoothstep(0.56, 0.84, skyFbm3D(dir * 3.8 + vec3(4.1, 1.3, -2.7))) * exp(-lat * 5.2) * nebEdge;
		nebCool = smoothstep(0.58, 0.85, skyFbm3D(dir * 4.6 + vec3(-3.2, 2.4, 5.1))) * exp(-lat * 4.2) * nebEdge;
	}

	vec3 baseCol = texture(texture0, v_texCoord).xyz * (0.24 + 0.76 * bandWide);
	vec3 discGlow = vec3(0.055, 0.048, 0.052) * bandTight + vec3(0.11, 0.082, 0.048) * coreBulge;
	vec3 nebGlow = vec3(0.14, 0.055, 0.05) * nebWarm + vec3(0.04, 0.075, 0.13) * nebCool;

	vec3 sky = (baseCol + (discGlow + nebGlow) * (1.0 - rift * 0.72));
	frag_color = vec4(sky * material.emission.xyz * vec3(0.85), 1.0);
}
