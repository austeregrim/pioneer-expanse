// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "attributes.glsl"
#include "lib.glsl"

in vec2 coronaUV;

// starColor:  rgb = spectral star color, a = quad half-extent in stellar radii (e.g. 2.6)
// starBasisX: xyz = billboard +X axis in star-local 3D coordinates, w = projected polar semi-axis ratio bProj in (0, 1]
// starBasisY: xyz = billboard +Y axis in star-local 3D coordinates
uniform vec4 starColor;
uniform vec4 starBasisX;
uniform vec4 starBasisY;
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
	float extent = max(starColor.a, 1.5);
	vec2 p = (coronaUV * 2.0 - 1.0) * extent;
	float r = length(p);

	// Smoothly fade to zero before quad boundary so there is never a hard edge
	float edgeMask = 1.0 - smoothstep(extent * 0.72, extent * 0.99, r);
	if (edgeMask <= 0.001)
		discard;

	// Map 2D billboard radial direction into 3D star-local space so flares and streamers
	// stay locked to the rotating star surface and orbit naturally in 3D, matching oblate star silhouette
	float bProj = (starBasisX.w > 0.05) ? starBasisX.w : 1.0;
	vec2 pEllip = vec2(p.x, p.y / bProj);
	float rEllip = length(pEllip);

	vec2 dir = pEllip / max(rEllip, 0.0001);
	vec3 bX = normalize(starBasisX.xyz);
	vec3 bY = normalize(starBasisY.xyz);
	vec3 limbDir = normalize(dir.x * bX + dir.y * bY);
	float t = mod(uTime * 0.14, 512.0);

	vec3 baseCol = clamp(starColor.rgb, vec3(0.12), vec3(1.0));
	vec3 hotCol = mix(baseCol, vec3(1.0, 0.96, 0.85), 0.65);

	// Distance outside stellar photosphere limb (rEllip = 1.0)
	float h = max(0.0, rEllip - 0.97);

	// 1. Tight boiling chromosphere atmosphere hugging the star's limb (constant angular frequency)
	vec3 chromoAnim = vec3(sin(t * 0.35) * 0.45, cos(t * 0.27) * 0.45, sin(t * 0.21 + 1.3) * 0.45);
	float chromoNoise = fbm3D(limbDir * 4.2 + chromoAnim);
	float chromosphere = exp(-h * (13.5 - 3.5 * chromoNoise)) * smoothstep(0.88, 1.0, rEllip);

	// 2. Animated radial coronal streamers / plasma plumes (constant angular frequency + bounded dual-phase outward flow)
	float flowPhase1 = fract(h * 0.45 - t * 0.12);
	float flowPhase2 = fract(flowPhase1 + 0.5);
	float flowBlend = abs(flowPhase1 * 2.0 - 1.0);
	float s1 = fbm3D(limbDir * 2.4 + limbDir * (flowPhase1 * 1.15));
	float s2 = fbm3D(limbDir * 2.4 + limbDir * (flowPhase2 * 1.15) + vec3(13.7, -9.3, 5.1));
	float streamerNoise = mix(s1, s2, flowBlend);

	float p1 = fbm3D(limbDir * 4.2 + vec3(3.1, -1.7, 2.3) + limbDir * (flowPhase1 * 1.45));
	float p2 = fbm3D(limbDir * 4.2 + vec3(16.8, -11.0, 7.4) + limbDir * (flowPhase2 * 1.45));
	float finePlumes = mix(p1, p2, flowBlend);

	float plumeMask = smoothstep(0.36, 0.76, streamerNoise * 0.72 + finePlumes * 0.28);
	float streamers = exp(-h * 3.1) * plumeMask * smoothstep(0.92, 1.03, rEllip);

	// 3. Soft wide atmospheric corona glow
	float outerCorona = exp(-h * 1.95) * 0.36;

	vec3 col = vec3(0.0);
	col += hotCol * chromosphere * 0.95;
	col += baseCol * (streamers * 0.62 + outerCorona);

	col *= edgeMask;
	frag_color = vec4(col, 1.0);
}
