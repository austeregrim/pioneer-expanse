// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "attributes.glsl"
#include "lib.glsl"
#include "sgaussian.glsl"
#include "spotlights.glsl"

#ifdef TEXTURE0
uniform sampler2D texture0; //diffuse
uniform sampler2D texture1; //specular
uniform sampler2D texture2; //glow
uniform sampler2D texture3; //ambient
uniform sampler2D texture4; //pattern
uniform sampler2D texture5; //color
uniform sampler2D texture6; //normal
in vec2 texCoord0;
#endif

#ifdef VERTEXCOLOR
in vec4 vertexColor;
#endif
#if (NUM_LIGHTS > 0)
in vec3 eyePos;
in vec3 normal;
in vec3 localPos;
#ifdef MAP_NORMAL
	in vec3 tangent;
	in vec3 bitangent;
#endif
#ifdef HEAT_COLOURING
	uniform sampler2D heatGradient;
#endif // HEAT_COLOURING
#endif // (NUM_LIGHTS > 0)

// Use raw OpenGL uniforms here similar to push constants,
// as a payload for small per-draw data that would otherwise
// have to go in a separate UBO
uniform vec4 lightIntensity;
uniform vec4 heatingNormal;
uniform float enhancedGraphics;
uniform float sceneExposure;
uniform float starWhiteBalance;
uniform vec4 stationCycle;
uniform vec4 stationAxis;

out vec4 frag_color;

const float PBR_PI = 3.14159265359;

float DistributionGGX(vec3 N, vec3 H, float roughness)
{
	float a = roughness * roughness;
	float a2 = a * a;
	float NdotH = max(dot(N, H), 0.0);
	float NdotH2 = NdotH * NdotH;
	float denom = (NdotH2 * (a2 - 1.0) + 1.0);
	return a2 / max(PBR_PI * denom * denom, 0.0001);
}

float GeometrySchlickGGX(float NdotV, float roughness)
{
	float r = roughness + 1.0;
	float k = (r * r) / 8.0;
	return NdotV / max(NdotV * (1.0 - k) + k, 0.0001);
}

float GeometrySmith(float NdotV, float NdotL, float roughness)
{
	return GeometrySchlickGGX(NdotV, roughness) * GeometrySchlickGGX(NdotL, roughness);
}

vec3 FresnelSchlick(float cosTheta, vec3 F0)
{
	float t = clamp(1.0 - cosTheta, 0.0, 1.0);
	float t2 = t * t;
	return F0 + (1.0 - F0) * (t2 * t2 * t);
}

vec3 FresnelSchlickRoughness(float cosTheta, vec3 F0, float roughness)
{
	float t = clamp(1.0 - cosTheta, 0.0, 1.0);
	float t2 = t * t;
	return F0 + (max(vec3(1.0 - roughness), F0) - F0) * (t2 * t2 * t);
}

vec3 ACESFilm(vec3 x)
{
	return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0);
}

float ringHash3(vec3 p)
{
	p = fract(p * 0.3183099 + 0.1);
	p *= 17.0;
	return fract(p.x * p.y * p.z * (p.x + p.y + p.z));
}

float ringNoise3(vec3 x)
{
	vec3 i = floor(x);
	vec3 f = fract(x);
	f = f * f * (3.0 - 2.0 * f);
	return mix(
		mix(mix(ringHash3(i + vec3(0.0, 0.0, 0.0)), ringHash3(i + vec3(1.0, 0.0, 0.0)), f.x),
			mix(ringHash3(i + vec3(0.0, 1.0, 0.0)), ringHash3(i + vec3(1.0, 1.0, 0.0)), f.x), f.y),
		mix(mix(ringHash3(i + vec3(0.0, 0.0, 1.0)), ringHash3(i + vec3(1.0, 0.0, 1.0)), f.x),
			mix(ringHash3(i + vec3(0.0, 1.0, 1.0)), ringHash3(i + vec3(1.0, 1.0, 1.0)), f.x), f.y),
		f.z);
}

float ringCloudFbm(vec3 p)
{
	float v = 0.0;
	float a = 0.52;
	for (int i = 0; i < 3; ++i) {
		v += a * ringNoise3(p);
		p = p * 2.03 + vec3(7.1, 13.7, 5.3);
		a *= 0.5;
	}
	return v;
}

vec3 SampleSpaceEnvironment(vec3 worldDir, vec3 viewDir, vec3 primaryLightDir, vec3 primaryLightCol, float primaryIntensity, vec3 ambientLinear, float roughness)
{
	// Subtle deep-space sky + galactic plane band for metallic hull reflections
	float band = exp(-abs(worldDir.y) * 4.5);
	float neb = 0.5 + 0.5 * sin(worldDir.x * 3.2 + worldDir.z * 2.4) * cos(worldDir.y * 2.7 - worldDir.x * 1.9);
	vec3 deepSpace = vec3(0.018, 0.024, 0.042);
	vec3 galacticBand = mix(vec3(0.06, 0.09, 0.16), vec3(0.14, 0.11, 0.18), neb) * band;
	vec3 hemiBounce = ambientLinear * (0.65 + 0.35 * clamp(worldDir.y * 0.5 + 0.5, 0.0, 1.0));

	// Reflected broad coronal/star sheen across polished metallic panels
	float starAlign = max(dot(viewDir, primaryLightDir), 0.0);
	float starExp = mix(42.0, 3.5, roughness);
	vec3 starReflect = primaryLightCol * primaryIntensity * pow(starAlign, starExp) * mix(0.95, 0.18, roughness);

	return deepSpace + galacticBand + hemiBounce + starReflect;
}

void getSurface(inout Surface surf)
{
#ifdef VERTEXCOLOR
	surf.color = vertexColor * material.diffuse;
#else
	surf.color = material.diffuse;
#endif
#ifdef TEXTURE0
	surf.color *= texture(texture0, texCoord0);
#endif

	//patterns - simple lookup
#ifdef MAP_COLOR
	vec4 pat = texture(texture4, texCoord0);
	vec4 mapColor = texture(texture5, vec2(pat.r, 0.0));
	vec4 tint = mix(vec4(1.0),mapColor,pat.a);
	surf.color *= tint;
#endif

	surf.specular = material.specular.xyz;
#ifdef MAP_SPECULAR
	surf.specular *= texture(texture1, texCoord0).xyz;
#endif
	surf.shininess = material.shininess;

#if (NUM_LIGHTS > 0)
//directional lighting
#ifdef MAP_NORMAL
	vec3 bump = (texture(texture6, texCoord0).xyz * 2.0) - vec3(1.0);
	mat3 tangentFrame = mat3(tangent, bitangent, normal);
	surf.normal = tangentFrame * bump;
#else
	surf.normal = normal;
#endif
#else
	// pointing directly at the viewer
	surf.normal = vec3(0, 0, 1);
#endif
	surf.normal = normalize(surf.normal);

	// this is crude "baked ambient occulsion" - basically multiply everything by the ambient texture
	// scaling whatever we've decided the lighting contribution is by 0.0 to 1.0 to account for sheltered/hidden surfaces
#ifdef MAP_AMBIENT
	surf.ambientOcclusion = texture(texture3, texCoord0).r;
#else
	surf.ambientOcclusion = 1.0;
#endif

	//emissive only make sense with lighting
#ifdef MAP_EMISSIVE
#ifdef TEXTURE0
	bool isRingMat = (stationCycle.w > 0.5 && stationCycle.w < 1.5);
	bool inRingInterior = isRingMat &&
		(texCoord0.x >= 0.002 && texCoord0.x <= 0.502 &&
		 texCoord0.y >= 0.356 && texCoord0.y <= 0.598);
	if (inRingInterior) {
		// Handled chromatically in main() with stationCycle.x so red/UV and cold-white hues stay pure
		surf.emissive = vec3(0.0);
	} else {
		// HACK emissive maps are authored weirdly, mostly under the assumption that they will be multiplied by diffuse
		// We mix a litle towards white to make the emissives pop more
		surf.emissive = mix(surf.color.xyz, vec3(1.0), 0.4) * texture(texture2, texCoord0).xyz; //glow map
		if (isRingMat) {
			vec2 winCell = floor(texCoord0 * vec2(256.0, 128.0));
			float winHash = fract(sin(dot(winCell, vec2(127.1, 311.7))) * 43758.5453);
			float paneOn = smoothstep(winHash - 0.07, winHash + 0.07, stationCycle.y);
			surf.emissive *= (0.03 + 0.97 * paneOn);
		}
	}
#else
	surf.emissive = mix(surf.color.xyz, vec3(1.0), 0.4) * texture(texture2, texCoord0).xyz; //glow map
#endif
#else
	surf.emissive = material.emission.xyz; //just emissive parameter
#endif
}

void main(void)
{
	// initialize here to prevent warnings about possibly-unused variables
	Surface surface = Surface(vec4(1.0), vec3(1.0), 100.0, vec3(0, 0, 1), vec3(0), 1.0);
	getSurface(surface);

#ifdef ALPHA_TEST
	if (surface.color.a < 0.5)
		discard;
#endif

//directional lighting
#if (NUM_LIGHTS > 0)
	float intensity[4] = float[](
		lightIntensity.x,
		lightIntensity.y,
		lightIntensity.z,
		lightIntensity.w
	);

	vec3 final_color;
	float outAlpha = surface.color.w;

	if (enhancedGraphics >= 0.5) {
		// Enhanced Graphics: Cook-Torrance GGX PBR + Space Environment IBL + Luminous Emissives
		vec3 albedo = toLinear(clamp(surface.color.rgb, 0.0, 1.0));
		vec3 specLinear = toLinear(clamp(surface.specular, 0.0, 1.0));
		vec3 ambientLinear = toLinear(clamp(scene.ambient.xyz, 0.0, 1.0));
		float specLum = dot(surface.specular, vec3(0.2126, 0.7152, 0.0722));

		// Selective metallic & roughness mapping so matte/painted station hulls stay clean and readable,
		// while high-specular metal panels, struts, and cockpit trims show crisp metallic sheen
		float shininessNorm = clamp(log2(max(surface.shininess, 2.0)) / 7.5, 0.0, 1.0);
		float metallic = smoothstep(0.26, 0.78, specLum) * 0.78;
		float baseRoughness = clamp(1.0 - mix(shininessNorm * 0.58, clamp(specLum * 1.05, 0.0, 1.0), 0.55), 0.16, 0.86);

		// Subtle procedural micro-brushed roughness variation across large station/ship plates
		vec3 N = surface.normal;
		if (stationCycle.w >= 1.5 && !gl_FrontFacing) {
			N = -N;
		}
		vec3 V = normalize(-eyePos);
		mat3 invViewRot = mat3(uViewMatrixInverse);
		vec3 worldN = normalize(invViewRot * N);
		float microGrain = fract(sin(dot(floor(worldN * 48.0), vec3(12.9898, 78.233, 37.719))) * 43758.5453);
		float roughness = clamp(baseRoughness + (microGrain - 0.5) * 0.05 * (0.35 + metallic), 0.14, 0.90);

		float NdotV = max(dot(N, V), 0.001);
		vec3 F0 = mix(vec3(0.045), mix(albedo, specLinear, 0.45), metallic);
		vec3 Lo = vec3(0.0);

		for (int i = 0; i < NUM_LIGHTS; ++i) {
			vec3 L = normalize(uLight[i].position.xyz);
			vec3 H = normalize(V + L);
			float NdotL = max(dot(N, L), 0.0);
			if (NdotL <= 0.0 || intensity[i] <= 0.0)
				continue;

			vec3 lightDiffSRGB = clamp(uLight[i].diffuse.rgb, 0.0, 1.0);
			vec3 lightSpecSRGB = clamp(uLight[i].specular.rgb, 0.0, 1.0);
			if (starWhiteBalance >= 0.5) {
				float lMax = max(max(lightDiffSRGB.r, lightDiffSRGB.g), lightDiffSRGB.b);
				float lMin = min(min(lightDiffSRGB.r, lightDiffSRGB.g), lightDiffSRGB.b);
				float lSat = (lMax > 0.001) ? (lMax - lMin) / lMax : 0.0;
				float lLum = dot(lightDiffSRGB, vec3(0.2126, 0.7152, 0.0722));
				float wbStrength = smoothstep(0.20, 0.78, lSat) * 0.50;
				lightDiffSRGB = mix(lightDiffSRGB, vec3(max(lLum, 0.26)), wbStrength);
				lightSpecSRGB = mix(lightSpecSRGB, vec3(max(lLum, 0.26)), wbStrength * 0.85);
			}
			vec3 lightDiff = toLinear(lightDiffSRGB);
			vec3 lightSpec = toLinear(lightSpecSRGB);
			vec3 radiance = lightDiff * intensity[i] * 2.55;

			float NDF = DistributionGGX(N, H, roughness);
			float G = GeometrySmith(NdotV, NdotL, roughness);
			vec3 F = FresnelSchlick(max(dot(H, V), 0.0), F0);

			vec3 specBRDF = (NDF * G * F) / max(4.0 * NdotV * NdotL, 0.001);
			vec3 kD = (vec3(1.0) - F) * (1.0 - metallic * 0.85);

			Lo += (kD * albedo / PBR_PI) * radiance * NdotL;
			Lo += specBRDF * lightSpec * intensity[i] * 2.35 * NdotL;
		}

		// World-locked analytical space environment reflection
		vec3 R = reflect(-V, N);
		vec3 worldR = normalize(invViewRot * R);

		vec3 primaryL = normalize(uLight[0].position.xyz);
		vec3 primaryCol = toLinear(clamp(uLight[0].specular.rgb, 0.0, 1.0));
		vec3 envColor = SampleSpaceEnvironment(worldR, R, primaryL, primaryCol, intensity[0], ambientLinear, roughness);

		vec3 F_ibl = FresnelSchlickRoughness(NdotV, F0, roughness);
		vec3 kD_ibl = (vec3(1.0) - F_ibl) * (1.0 - metallic * 0.75);

		vec3 iblDiffuse = kD_ibl * albedo * (ambientLinear * 1.45 + vec3(0.018, 0.022, 0.032));
		vec3 iblSpecular = envColor * F_ibl * mix(1.25, 0.28, roughness);
		vec3 ambientTerm = (iblDiffuse + iblSpecular) * surface.ambientOcclusion;

		Lo += EvalShipSpotLights(eyePos, N, V, albedo, roughness, 0.0);

		bool isStationRing = (stationCycle.w > 0.5 && stationCycle.w < 1.5);
		bool isStationGlass = (stationCycle.w >= 1.5);
		bool inRingInterior = false;
		vec3 rawInteriorGlow = vec3(0.0);
#ifdef TEXTURE0
		inRingInterior = isStationRing &&
			(texCoord0.x >= 0.002 && texCoord0.x <= 0.502 &&
			 texCoord0.y >= 0.356 && texCoord0.y <= 0.598);
		if (inRingInterior) {
#ifdef MAP_EMISSIVE
			rawInteriorGlow = texture(texture2, texCoord0).rgb;
#endif
			float specMode = stationCycle.z;
			vec3 fillCol = vec3(1.0, 0.96, 0.88);
			if (specMode > 0.5 && specMode < 1.5) {
				vec3 rb = mix(vec3(0.95, 0.35, 0.45), vec3(0.45, 0.42, 1.0), 0.5 + 0.5 * sin(texCoord0.x * 160.0));
				fillCol = mix(vec3(1.0, 0.95, 0.78), rb, 0.28);
			} else if ((specMode >= 1.5 && specMode < 2.5) || specMode >= 3.5) {
				fillCol = vec3(0.84, 0.92, 1.0);
			} else if (specMode >= 2.5) {
				fillCol = vec3(0.80, 0.95, 1.0);
			}
			Lo += albedo * toLinear(fillCol) * stationCycle.x * 0.95;
		}
#endif

		// Tone-map lit hull cleanly, then layer vivid incandescent station/ship emissive lights on top
		vec3 litSRGB = toSRGB(ACESFilm((ambientTerm + Lo) * max(sceneExposure, 0.01)));
		float emLum = dot(surface.emissive, vec3(0.2126, 0.7152, 0.0722));
		if (emLum > 0.015) {
			vec3 baseEmDir = surface.emissive / emLum;
			// Detect yellow exterior station windows on normalized hue so even dim glow-map pixels are caught
			float yellowWindow = smoothstep(0.20, 0.55, baseEmDir.r - baseEmDir.b) *
				smoothstep(0.15, 0.50, baseEmDir.g - baseEmDir.b);
			vec3 pureWhite = vec3(1.0, 0.99, 0.97);
			vec3 targetTint = mix(mix(baseEmDir, pureWhite, 0.55), pureWhite, yellowWindow * 0.96);
			float emStrength = clamp(emLum * mix(2.2, 3.1, yellowWindow), 0.0, 0.92);
			// Override yellow diffuse under windows with smooth tonal headroom so window panes don't clip
			vec3 windowLit = mix(litSRGB, targetTint * (0.42 + 0.48 * emStrength), emStrength * (0.45 + 0.55 * yellowWindow));
			final_color = clamp(windowLit + targetTint * (emLum * 0.72), 0.0, 0.96);
		} else {
			final_color = litSRGB;
		}

		if (inRingInterior) {
			float specMode = stationCycle.z;
			bool hasNightRedPinpoints = (specMode < 0.5) || (specMode >= 1.5 && specMode < 2.5);
			float nightFactor = hasNightRedPinpoints ? (1.0 - smoothstep(0.02, 0.28, stationCycle.x)) : 0.0;
			float glowPeak = max(rawInteriorGlow.r, max(rawInteriorGlow.g, rawInteriorGlow.b));
			float redPinpoint = smoothstep(0.74, 0.94, glowPeak);
			float redPool = pow(smoothstep(0.38, 0.80, glowPeak), 1.35);
			float redSpill = pow(smoothstep(0.34, 0.78, glowPeak), 1.40);
			vec3 nightRed = (vec3(0.82, 0.14, 0.09) * redPinpoint * 0.80
				+ vec3(0.52, 0.06, 0.04) * redPool * 0.55
				+ surface.color.rgb * vec3(0.65, 0.07, 0.05) * redSpill * 0.45) * nightFactor;
			final_color = clamp(final_color + rawInteriorGlow * stationCycle.x * 0.92 + nightRed, 0.0, 1.0);
		} else if (isStationGlass) {
			float specMode = stationCycle.z;
			bool isAgri = (specMode > 0.5 && specMode < 1.5);
			vec3 canopyCol = vec3(1.0, 0.94, 0.80);
			if (isAgri) {
				vec3 rbSheen = mix(vec3(0.95, 0.22, 0.38), vec3(0.32, 0.38, 1.0), 0.5 + 0.5 * sin(N.x * 6.0 + N.y * 6.0));
				canopyCol = mix(vec3(1.0, 0.95, 0.76), rbSheen, 0.55);
			} else if ((specMode >= 1.5 && specMode < 2.5) || specMode >= 3.5) {
				canopyCol = vec3(0.76, 0.89, 1.0);
			} else if (specMode >= 2.5) {
				canopyCol = vec3(0.68, 0.93, 1.0);
			}

			vec3 spinAxis = (stationAxis.w > 0.5 && dot(stationAxis.xyz, stationAxis.xyz) > 0.01)
				? normalize(stationAxis.xyz)
				: vec3(0.0, 1.0, 0.0);
			float archSlope = abs(dot(N, spinAxis));
			float crownMask = 1.0 - smoothstep(0.10, 0.54, archSlope);

			float cloudA = ringCloudFbm(localPos * 0.0055);
			float cloudB = ringCloudFbm(localPos * 0.0125 + vec3(11.3, 4.7, -8.1));
			float cloudWisps = smoothstep(0.22, 0.74, cloudA * 0.65 + cloudB * 0.35);
			float frostCover = crownMask * (0.38 + 0.62 * cloudWisps);

			float glassFresnel = pow(1.0 - NdotV, 2.4);
			float clearSideAlpha = surface.color.w * 0.82;
			outAlpha = clamp(clearSideAlpha + frostCover * 0.68 + glassFresnel * 0.30, 0.0, 0.90);

			float litLum = dot(litSRGB, vec3(0.2126, 0.7152, 0.0722));
			vec3 frostMilky = vec3(0.70, 0.76, 0.84) * (0.38 + 0.62 * clamp(litLum, 0.0, 1.0));
			vec3 frostInterior = canopyCol * (0.24 + 0.76 * stationCycle.x);
			vec3 frostGlow = mix(frostMilky, frostInterior, 0.42 + 0.38 * stationCycle.x) * frostCover * 0.78;
			vec3 sideRim = vec3(0.82, 0.91, 1.0) * glassFresnel * (0.28 + 0.28 * stationCycle.x);

			float agriBlackout = isAgri ? (1.0 - smoothstep(0.04, 0.35, stationCycle.x)) : 0.0;
			final_color = clamp(final_color + (frostGlow + sideRim) * (1.0 - agriBlackout), 0.0, 1.0);
			if (agriBlackout > 0.001) {
				vec3 blackoutGlass = vec3(0.022, 0.028, 0.038) + litSRGB * 0.22;
				final_color = mix(final_color, blackoutGlass, agriBlackout * 0.90);
				outAlpha = mix(outAlpha, 0.94, agriBlackout);
			}
		}
	} else {
		// Classic Pioneer Fallback: Exact original Blinn-Phong lighting
		vec3 diffuse = scene.ambient.xyz * surface.color.xyz;
		vec3 specular = vec3(0.0);

		for (int i=0; i<NUM_LIGHTS; ++i) {
			BlinnPhongDirectionalLight(uLight[i], intensity[i], surface, eyePos, diffuse, specular);
		}

		vec3 spotClassic = EvalShipSpotLights(eyePos, surface.normal, normalize(-eyePos), surface.color.rgb, 0.5, 0.0);
		final_color = diffuse * surface.ambientOcclusion + surface.emissive + specular + (1.0 - exp(-spotClassic * 0.85));

#ifdef TEXTURE0
		if (stationCycle.w > 0.5 && stationCycle.w < 1.5 &&
			texCoord0.x >= 0.002 && texCoord0.x <= 0.502 &&
			texCoord0.y >= 0.356 && texCoord0.y <= 0.598) {
#ifdef MAP_EMISSIVE
			vec3 rawClassicGlow = texture(texture2, texCoord0).rgb;
			float specMode = stationCycle.z;
			bool hasNightRedPinpoints = (specMode < 0.5) || (specMode >= 1.5 && specMode < 2.5);
			float nightFactor = hasNightRedPinpoints ? (1.0 - smoothstep(0.02, 0.28, stationCycle.x)) : 0.0;
			float glowPeak = max(rawClassicGlow.r, max(rawClassicGlow.g, rawClassicGlow.b));
			float redPinpoint = smoothstep(0.74, 0.94, glowPeak);
			float redPool = pow(smoothstep(0.38, 0.80, glowPeak), 1.35);
			float redSpill = pow(smoothstep(0.34, 0.78, glowPeak), 1.40);
			vec3 nightRed = (vec3(0.82, 0.14, 0.09) * redPinpoint * 0.80
				+ vec3(0.52, 0.06, 0.04) * redPool * 0.55
				+ surface.color.rgb * vec3(0.65, 0.07, 0.05) * redSpill * 0.45) * nightFactor;
			final_color = clamp(final_color + rawClassicGlow * stationCycle.x * 1.25 + nightRed, 0.0, 1.0);
#endif
		}
#endif
		if (stationCycle.w >= 1.5) {
			float specMode = stationCycle.z;
			bool isAgri = (specMode > 0.5 && specMode < 1.5);
			float agriBlackout = isAgri ? (1.0 - smoothstep(0.04, 0.35, stationCycle.x)) : 0.0;
			vec3 N = normalize(surface.normal);
			if (!gl_FrontFacing) {
				N = -N;
			}
			vec3 spinAxis = (stationAxis.w > 0.5 && dot(stationAxis.xyz, stationAxis.xyz) > 0.01)
				? normalize(stationAxis.xyz)
				: vec3(0.0, 1.0, 0.0);
			float crownMask = 1.0 - smoothstep(0.10, 0.54, abs(dot(N, spinAxis)));
			float cloudA = ringCloudFbm(localPos * 0.0055);
			float cloudB = ringCloudFbm(localPos * 0.0125 + vec3(11.3, 4.7, -8.1));
			float cloudWisps = smoothstep(0.22, 0.74, cloudA * 0.65 + cloudB * 0.35);
			float frostCover = crownMask * (0.38 + 0.62 * cloudWisps);
			outAlpha = clamp(surface.color.w * 0.82 + frostCover * 0.68, 0.0, 0.90);
			final_color = clamp(final_color + vec3(0.65, 0.72, 0.82) * frostCover * (0.35 + 0.65 * stationCycle.x) * (1.0 - agriBlackout), 0.0, 1.0);
			if (agriBlackout > 0.001) {
				final_color = mix(final_color, vec3(0.022, 0.028, 0.038), agriBlackout * 0.90);
				outAlpha = mix(outAlpha, 0.94, agriBlackout);
			}
		}
	}

	frag_color = vec4(final_color, outAlpha);

#ifdef HEAT_COLOURING
	if (heatingNormal.a > 0.0)
	{
		float dphNn = clamp(dot(heatingNormal.xyz, surface.normal), 0.0, 1.0);
		float heatDot = heatingNormal.a * (dphNn * dphNn * dphNn);
		vec4 heatColour = texture(heatGradient, vec2(heatDot, 0.5)); //heat gradient blend
		frag_color.rgb = frag_color.rgb + heatColour.rgb; // override surface color based on heat color
	}
#endif // HEAT_COLOURING

#else
	frag_color = surface.color;
#endif
}
