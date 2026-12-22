// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "attributes.glsl"
#include "lib.glsl"
#include "basesphere_uniforms.glsl"
#include "rayleigh-lib.glsl"

uniform int NumShadows;
uniform float sceneExposure;
uniform sampler2D densityLUT;
uniform sampler2D scatterLUT;
uniform vec4 AtmoScanParams;
uniform vec3 AtmoObjAxisX;
uniform vec3 AtmoObjAxisY;
uniform vec3 AtmoObjAxisZ;

in vec4 varyingEyepos;
in vec4 vertexColor;

out vec4 frag_color;

void main(void)
{
	vec3 eyenorm = normalize(varyingEyepos.xyz);
	vec3 specularHighlight = vec3(0.0);

    vec2 atmosDist  = raySphereIntersect(geosphereCenter, eyenorm, geosphereAtmosTopRad);
	// Invalid ray, skip shading this pixel
	// (can improve performance when spatially coherent)
	if (atmosDist.x == 0.0 && atmosDist.y == 0.0) {
		frag_color = vec4(0.0);
		return;
	}

	float atmoVisMask = 1.0;
	float fragLatNorm = 0.0;
	bool atmoSweepActive = (AtmoScanParams.z > 0.5);
	if ((AtmoScanParams.x > 0.5 || atmoSweepActive) && dot(AtmoObjAxisY, AtmoObjAxisY) > 0.25) {
		vec3 a0 = atmosDist.x * eyenorm - geosphereCenter;
		vec3 b0 = atmosDist.y * eyenorm - geosphereCenter;
		vec3 pMid = 0.5 * (a0 + b0);
		float rMid = max(length(pMid), 1e-4);
		vec3 viewN = pMid / rMid;
		vec3 objDir = normalize(vec3(dot(viewN, AtmoObjAxisX), dot(viewN, AtmoObjAxisY), dot(viewN, AtmoObjAxisZ)));
		fragLatNorm = asin(clamp(objDir.y, -1.0, 1.0)) * 0.63661977;

		if (AtmoScanParams.z >= 2.5) {
			atmoVisMask = 1.0 - smoothstep(AtmoScanParams.y - 0.006, AtmoScanParams.y + 0.006, fragLatNorm);
		} else if (AtmoScanParams.z >= 1.5) {
			atmoVisMask = smoothstep(AtmoScanParams.y - 0.006, AtmoScanParams.y + 0.006, fragLatNorm);
		}

		bool atmoPixActive = (AtmoScanParams.x > 0.5) && ((AtmoScanParams.z < 0.5) || (AtmoScanParams.z < 1.5 && fragLatNorm <= AtmoScanParams.y));
		if (atmoPixActive) {
			float pixSteps = AtmoScanParams.x;
			float uRaw = (atan(objDir.x, objDir.z) + 3.14159265) / 6.28318530;
			float vRaw = (-asin(clamp(objDir.y, -1.0, 1.0)) + 1.57079632) / 3.14159265;
			float uPix = (floor(uRaw * (2.0 * pixSteps)) + 0.5) / (2.0 * pixSteps);
			float vPix = (floor(vRaw * pixSteps) + 0.5) / pixSteps;
			float lonPix = uPix * 6.28318530 - 3.14159265;
			float latPix = 1.57079632 - vPix * 3.14159265;
			float cLatPix = cos(latPix);
			vec3 pSpherePix = vec3(cLatPix * sin(lonPix), sin(latPix), cLatPix * cos(lonPix));
			vec3 viewNPix = normalize(AtmoObjAxisX * pSpherePix.x + AtmoObjAxisY * pSpherePix.y + AtmoObjAxisZ * pSpherePix.z);
			float rSpan = max(geosphereAtmosTopRad - 1.0, 0.001);
			float rSteps = max(4.0, floor(pixSteps * 0.14));
			float rMidPix = 1.0 + (floor(clamp((rMid - 1.0) / rSpan, 0.0, 0.999) * rSteps) + 0.5) / rSteps * rSpan;
			vec3 pixEyePos = geosphereCenter + viewNPix * rMidPix;
			if (dot(pixEyePos, pixEyePos) > 1e-6) {
				eyenorm = normalize(pixEyePos);
				vec2 pixAtmos = raySphereIntersect(geosphereCenter, eyenorm, geosphereAtmosTopRad);
				if (pixAtmos.x != 0.0 || pixAtmos.y != 0.0) {
					atmosDist = pixAtmos;
				}
			}
		}
	}

	// a&b scaled so length of 1.0 means planet surface.
	vec3 a = atmosDist.x * eyenorm - geosphereCenter;
	vec3 b = atmosDist.y * eyenorm - geosphereCenter;

	float AU = 149598000000.0;

#if (NUM_LIGHTS > 0)
	// coordinates, in planet radius
	vec4 planet = vec4(geosphereCenter, geosphereRadius);
	vec4 atmosphere = vec4(geosphereCenter, geosphereAtmosTopRad);

	for (int i=0; i<NUM_LIGHTS; ++i) {
		vec3 lightPosAU = uLight[i].position.xyz / AU;
		float intensity = 1.f / dot(lightPosAU, lightPosAU); // magic to avoid calculating length and then squaring it
		vec4 linDiff = toLinear(uLight[i].diffuse);
		float peakC = max(linDiff.r, max(linDiff.g, linDiff.b));
		if (i > 0 && intensity * peakC < 0.0005)
			continue;

		vec3 lightDir = normalize(vec3(uLight[i].position));

		float uneclipsed = clamp(calcUneclipsedSky(eclipse, NumShadows, a, b, lightDir), 0.0, 1.0);

		specularHighlight += calculateAtmosphereColor(planet, atmosphere, linDiff, lightDir, vec3(0.0), eyenorm, uneclipsed, densityLUT, scatterLUT) * intensity;
	}
#endif

	vec4 color = vec4(specularHighlight.rgb, 1.0) * 20.0;
	color.rgb *= max(sceneExposure, 0.01);

	frag_color = toSRGB(1 - exp(-color)) * atmoVisMask;
	if (atmoSweepActive) {
		float dBehindDeg = (fragLatNorm - AtmoScanParams.y) * 90.0;
		if (dBehindDeg > -0.35 && dBehindDeg < 8.0) {
			float leadEdge = exp(-pow(dBehindDeg / 0.24, 2.0));
			float ribbonFade = (dBehindDeg >= 0.0 && dBehindDeg <= 6.2)
				? pow(clamp(1.0 - dBehindDeg / 6.2, 0.0, 1.0), 1.85)
				: 0.0;
			vec3 holoGlow = vec3(0.58, 0.94, 1.0) * leadEdge * 0.85 + vec3(0.16, 0.78, 1.0) * ribbonFade * 0.35;
			frag_color.rgb += holoGlow;
		}
	}
}
