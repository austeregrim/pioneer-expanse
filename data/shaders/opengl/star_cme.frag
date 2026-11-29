// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "attributes.glsl"
#include "lib.glsl"

in vec2 vUV;
in vec3 vMeta;

// starColor: rgb = spectral star color, a = overall CME intensity
uniform vec4 starColor;
uniform float uTime;

out vec4 frag_color;

float hash31(vec3 p)
{
	p = fract(p * 0.1031);
	p += dot(p, p.yzx + 33.33);
	return fract((p.x + p.y) * p.z);
}

float noise3D(vec3 p)
{
	vec3 i = floor(p);
	vec3 f = fract(p);
	f = f * f * (3.0 - 2.0 * f);

	float n000 = hash31(i + vec3(0.0, 0.0, 0.0));
	float n100 = hash31(i + vec3(1.0, 0.0, 0.0));
	float n010 = hash31(i + vec3(0.0, 1.0, 0.0));
	float n110 = hash31(i + vec3(1.0, 1.0, 0.0));
	float n001 = hash31(i + vec3(0.0, 0.0, 1.0));
	float n101 = hash31(i + vec3(1.0, 0.0, 1.0));
	float n011 = hash31(i + vec3(0.0, 1.0, 1.0));
	float n111 = hash31(i + vec3(1.0, 1.0, 1.0));

	float nx00 = mix(n000, n100, f.x);
	float nx10 = mix(n010, n110, f.x);
	float nx01 = mix(n001, n101, f.x);
	float nx11 = mix(n011, n111, f.x);

	float nxy0 = mix(nx00, nx10, f.y);
	float nxy1 = mix(nx01, nx11, f.y);

	return mix(nxy0, nxy1, f.z);
}

float fbm3D(vec3 p)
{
	float sum = 0.0;
	float amp = 0.5;
	for (int i = 0; i < 4; ++i) {
		sum += amp * noise3D(p);
		p = p * 2.03 + vec3(9.2, 4.7, 6.1);
		amp *= 0.5;
	}
	return sum;
}

void main(void)
{
	float crossDist = abs(vUV.y * 2.0 - 1.0);
	float edgeFade = smoothstep(1.0, 0.15, crossDist);
	if (edgeFade <= 0.001)
		discard;

	float t = mod(uTime * 0.14, 512.0);
	float phase = vMeta.x;
	float speed = vMeta.y;
	float height = vMeta.z;

	float core = exp(-crossDist * crossDist * 3.8) * 0.62;
	float sheath = exp(-crossDist * crossDist * 1.4) * 0.42;
	float ribbon = (core + sheath) * edgeFade;

	// Animated plasma striations streaming along the arch and subtle cross-filament breakup
	float streamNoise = fbm3D(vec3(vUV.x * 6.5 - t * (0.45 * speed), crossDist * 3.2, phase * 11.3));
	float fineFilament = fbm3D(vec3(vUV.x * 13.0 - t * (0.85 * speed), vUV.y * 4.5, phase * 7.1 + t * 0.25));
	float plasma = smoothstep(0.22, 0.82, streamNoise * 0.65 + fineFilament * 0.35);

	// Smooth footpoint fade and slow per-arch eruptive modulation
	float footFade = smoothstep(0.0, 0.14, vUV.x) * smoothstep(1.0, 0.86, vUV.x);
	float pulse = 0.42 + 0.58 * (0.5 + 0.5 * sin(t * speed + phase * 6.2831853));

	vec3 baseCol = clamp(starColor.rgb, vec3(0.12), vec3(1.0));
	vec3 hotCol = mix(baseCol, vec3(1.0, 0.96, 0.85), 0.72);
	vec3 flareCol = mix(baseCol * vec3(1.15, 0.68, 0.45), hotCol, 0.28);

	float hotMix = clamp(core * 0.85 + exp(-height * 9.0) * 0.45, 0.0, 1.0);
	vec3 col = mix(flareCol, hotCol, hotMix);
	col *= ribbon * (0.45 + 0.85 * plasma) * footFade * pulse * starColor.a;

	frag_color = vec4(col, 1.0);
}
