// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "attributes.glsl"
#include "lib.glsl"
#include "basesphere_uniforms.glsl"

uniform int NumShadows;
uniform vec4 AtmoScanParams;
uniform vec3 AtmoObjAxisX;
uniform vec3 AtmoObjAxisY;
uniform vec3 AtmoObjAxisZ;

in vec4 varyingEyepos;

out vec4 frag_color;

void main(void)
{
	vec3 eyenorm = normalize(varyingEyepos.xyz);
	float specularHighlight=0.0;

	vec2 viewDist = raySphereIntersect(geosphereCenter, eyenorm, geosphereAtmosTopRad);
	vec2 isect = raySphereIntersect(geosphereCenter, eyenorm, 1.0);

	float atmoVisMask = 1.0;
	float fragLatNorm = 0.0;
	bool atmoSweepActive = (AtmoScanParams.z > 0.5);
	if ((AtmoScanParams.x > 0.5 || atmoSweepActive) && dot(AtmoObjAxisY, AtmoObjAxisY) > 0.25) {
		vec3 a0 = viewDist.x * eyenorm - geosphereCenter;
		vec3 b0 = viewDist.y * eyenorm - geosphereCenter;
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
				vec2 pixView = raySphereIntersect(geosphereCenter, eyenorm, geosphereAtmosTopRad);
				if (pixView.x != 0.0 || pixView.y != 0.0) {
					viewDist = pixView;
				}
			}
		}
	}

	float atmosDist = (viewDist.y - viewDist.x) * geosphereRadius;
	float ldprod=0.0;

	// a&b scaled so length of 1.0 means planet surface.
	vec3 a = viewDist.x * eyenorm - geosphereCenter;
	vec3 b = viewDist.y * eyenorm - geosphereCenter;
	ldprod = AtmosLengthDensityProduct(a, b, atmosColor.a * geosphereAtmosFogDensity, atmosDist, geosphereAtmosInvScaleHeight);
	if (atmosWeatherParams.z >= 0.5) {
		ldprod *= mix(1.0, max(atmosWeatherParams.x, 1.0), 0.35);
	}

	float fogFactor = 1.0 / exp(ldprod);
	vec4 atmosDiffuse = vec4(0.0);

#if (NUM_LIGHTS > 0)
	vec3 surfaceNorm = normalize(viewDist.x * eyenorm - geosphereCenter);
	for (int i=0; i<NUM_LIGHTS; ++i) {

		vec3 L = normalize(vec3(uLight[i].position));
		float uneclipsed = clamp(calcUneclipsedSky(eclipse, NumShadows, a, b, L), 0.0, 1.0);

		CalcPlanetDiffuse(atmosDiffuse, toLinear(uLight[i].diffuse), L, surfaceNorm, uneclipsed);

		// Calculate Specular Highlight (halo around the light source)
		specularHighlight += pow(max(dot(L, eyenorm), 0.0), 64.0) * uneclipsed * INV_NUM_LIGHTS;

	}
#endif

	// Tonemap in sRGB space to match existing visuals
	atmosDiffuse = toSRGB(atmosDiffuse);
	atmosDiffuse = 1.0 - exp(-atmosDiffuse);

	//calculate sunset tone red when passing through more atmosphere, clamp everything.
	float atmpower = (atmosDiffuse.r+atmosDiffuse.g+atmosDiffuse.b)/3.0;
	vec4 sunset = vec4(0.8,clamp(pow(atmpower,0.8),0.0,1.0),clamp(pow(atmpower,1.2),0.0,1.0),1.0);
	if (atmosWeatherParams.z >= 0.5) {
		float mieAvg = max((atmosMieParams.x + atmosMieParams.y + atmosMieParams.z) / 3.0, 1e-9);
		vec3 mieHue = clamp(atmosMieParams.xyz / mieAvg, 0.5, 1.5);
		sunset.rgb *= mix(vec3(1.0), mieHue, 0.45);
	}

	atmosDiffuse.a = 1.0;
	frag_color = ((1.0-fogFactor) * (atmosDiffuse*
		vec4(atmosColor.rgb, 1.0)) +
		(0.02-clamp(fogFactor,0.0,0.01))*atmosDiffuse*ldprod*sunset +     //increase light on lower atmosphere.
		atmosColor*specularHighlight*(1.0-fogFactor)*sunset) * atmoVisMask;		  //add light from specularHighlight.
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
