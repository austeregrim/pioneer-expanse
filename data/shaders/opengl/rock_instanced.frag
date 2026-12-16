// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "attributes.glsl"
#include "lib.glsl"
#include "spotlights.glsl"

#ifdef TEXTURE0
uniform sampler2D texture0; // diffuse
uniform sampler2D texture6; // normal
in vec2 texCoord0;
#endif

#ifdef VERTEXCOLOR
in vec4 vertexColor;
#endif
in vec4 instDiffuse;
in vec4 instEmissive;

#if (NUM_LIGHTS > 0)
in vec3 eyePos;
in vec3 normal;
#ifdef MAP_NORMAL
	in vec3 tangent;
	in vec3 bitangent;
#endif
#endif

uniform vec4 lightIntensity;
uniform vec4 rockLightScale;
uniform float enhancedGraphics;
uniform float sceneExposure;
uniform float starWhiteBalance;
uniform vec4 surfaceEnv; // rgb = linear planetary sky+ground bounce, w > 0.5 = planetary surface mode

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

vec3 SampleSpaceEnvironment(vec3 worldDir, vec3 viewDir, vec3 primaryLightDir, vec3 primaryLightCol, float primaryIntensity, vec3 ambientLinear, float roughness)
{
	float band = exp(-abs(worldDir.y) * 4.5);
	float neb = 0.5 + 0.5 * sin(worldDir.x * 3.2 + worldDir.z * 2.4) * cos(worldDir.y * 2.7 - worldDir.x * 1.9);
	vec3 deepSpace = vec3(0.018, 0.024, 0.042);
	vec3 galacticBand = mix(vec3(0.06, 0.09, 0.16), vec3(0.14, 0.11, 0.18), neb) * band;
	vec3 hemiBounce = ambientLinear * (0.65 + 0.35 * clamp(worldDir.y * 0.5 + 0.5, 0.0, 1.0));

	float starAlign = max(dot(viewDir, primaryLightDir), 0.0);
	float starExp = mix(160.0, 3.5, pow(roughness, 0.65));
	vec3 starReflect = primaryLightCol * primaryIntensity * pow(starAlign, starExp) * mix(1.35, 0.18, roughness);

	return deepSpace + galacticBand + hemiBounce + starReflect;
}

void main(void)
{
	Surface surface = Surface(vec4(1.0), vec3(1.0), 100.0, vec3(0, 0, 1), vec3(0), 1.0);

#ifdef VERTEXCOLOR
	surface.color = vertexColor * instDiffuse * material.diffuse;
#else
	surface.color = instDiffuse * material.diffuse;
#endif
	float outAlpha = instDiffuse.a * material.diffuse.a;
#ifdef TEXTURE0
	vec4 texSample = texture(texture0, texCoord0);
	surface.color *= texSample;
	outAlpha *= texSample.a;
#endif

	surface.specular = material.specular.xyz;
	surface.shininess = material.shininess;
	float iceFactor = smoothstep(56.0, 88.0, surface.shininess);
#ifdef VERTEXCOLOR
	float crystalGloss = mix(1.0, vertexColor.a, iceFactor);
#else
	float crystalGloss = 1.0;
#endif

#if (NUM_LIGHTS > 0)
#ifdef MAP_NORMAL
	vec3 bump = (texture(texture6, texCoord0).xyz * 2.0) - vec3(1.0);
	mat3 tangentFrame = mat3(tangent, bitangent, normal);
	surface.normal = tangentFrame * bump;
#else
	surface.normal = normal;
#endif
#else
	surface.normal = vec3(0, 0, 1);
#endif
	surface.normal = normalize(surface.normal);
	surface.ambientOcclusion = 1.0;
	surface.emissive = instEmissive.rgb;

#if (NUM_LIGHTS > 0)
	float sunVis = clamp(instEmissive.a, 0.0, 1.0);
	float intensity[4] = float[](
		lightIntensity.x * rockLightScale.x * sunVis,
		lightIntensity.y * rockLightScale.y,
		lightIntensity.z * rockLightScale.z,
		lightIntensity.w * rockLightScale.w
	);

	vec3 final_color;

	if (enhancedGraphics >= 0.5) {
		vec3 albedo = toLinear(clamp(surface.color.rgb, 0.0, 1.0));
		vec3 specLinear = toLinear(clamp(surface.specular, 0.0, 1.0));
		vec3 ambientLinear = toLinear(clamp(scene.ambient.xyz, 0.0, 1.0));
		float specLum = dot(surface.specular, vec3(0.2126, 0.7152, 0.0722));

		float isSurface = step(0.5, surfaceEnv.w);
		float shininessNorm = clamp(log2(max(surface.shininess, 2.0)) / 7.5, 0.0, 1.0);
		float metallic = smoothstep(0.26, 0.78, specLum) * 0.78;
		metallic = mix(metallic, 0.0, isSurface * (1.0 - iceFactor));
		metallic = mix(metallic, 0.06 * crystalGloss, iceFactor);
		float baseRoughness = clamp(1.0 - mix(shininessNorm * 0.58, clamp(specLum * 1.05, 0.0, 1.0), 0.55), 0.16, 0.86);
		baseRoughness = mix(baseRoughness, clamp(0.86 - shininessNorm * 0.12, 0.80, 0.92), isSurface * (1.0 - iceFactor));
		float iceRough = mix(0.64, 0.08, crystalGloss);
		baseRoughness = mix(baseRoughness, iceRough, iceFactor);

		vec3 N = surface.normal;
		vec3 V = normalize(-eyePos);
		mat3 invViewRot = mat3(uViewMatrixInverse);
		vec3 worldN = normalize(invViewRot * N);
		float microGrain = fract(sin(dot(floor(worldN * 48.0), vec3(12.9898, 78.233, 37.719))) * 43758.5453);
		float roughness = clamp(baseRoughness + (microGrain - 0.5) * 0.05 * (0.35 + metallic), mix(0.14, 0.06, iceFactor), 0.92);

		float NdotV = max(dot(N, V), 0.001);
		vec3 F0 = mix(vec3(0.045), mix(albedo, specLinear, 0.45), metallic);
		F0 = mix(F0, vec3(0.035), isSurface * (1.0 - iceFactor));
		vec3 iceF0 = mix(vec3(0.045), vec3(0.14, 0.17, 0.21), crystalGloss);
		F0 = mix(F0, iceF0, iceFactor);
		float specBoost = mix(mix(2.35, 0.95, isSurface), mix(1.15, mix(4.6, 3.8, isSurface), crystalGloss), iceFactor);
		vec3 Lo = vec3(0.0);

		for (int i = 0; i < NUM_LIGHTS; ++i) {
			vec3 L = normalize(uLight[i].position.xyz);
			vec3 H = normalize(V + L);
			float NdotL = max(dot(N, L), 0.0);
			if (NdotL <= 0.0 || intensity[i] <= 0.0)
				continue;

			vec3 lightDiffSRGB = clamp(uLight[i].diffuse.rgb, 0.0, 1.0);
			if (isSurface > 0.5) {
				float lMax = max(max(lightDiffSRGB.r, lightDiffSRGB.g), lightDiffSRGB.b);
				float lMin = min(min(lightDiffSRGB.r, lightDiffSRGB.g), lightDiffSRGB.b);
				float lSat = (lMax > 0.001) ? (lMax - lMin) / lMax : 0.0;
				float lLum = dot(lightDiffSRGB, vec3(0.2126, 0.7152, 0.0722));
				float wbStrength = smoothstep(0.20, 0.78, lSat) * 0.55 * clamp(starWhiteBalance, 0.0, 1.0);
				lightDiffSRGB = mix(lightDiffSRGB, vec3(max(lLum, 0.26)), wbStrength);
			}
			vec3 lightDiff = toLinear(lightDiffSRGB);
			vec3 lightSpec = toLinear(clamp(uLight[i].specular.rgb, 0.0, 1.0));
			vec3 radiance = lightDiff * intensity[i] * mix(2.55, 4.15, isSurface);

			float NDF = DistributionGGX(N, H, roughness);
			float G = GeometrySmith(NdotV, NdotL, roughness);
			vec3 F = FresnelSchlick(max(dot(H, V), 0.0), F0);

			vec3 specBRDF = (NDF * G * F) / max(4.0 * NdotV * NdotL, 0.001);
			vec3 kD = (vec3(1.0) - F) * (1.0 - metallic * 0.85);

			Lo += (kD * albedo / PBR_PI) * radiance * NdotL;
			Lo += specBRDF * lightSpec * intensity[i] * specBoost * NdotL;
			if (isSurface > 0.5 && iceFactor > 0.05) {
				float faceGlint = pow(max(dot(N, H), 0.0), 96.0) * 1.45 * crystalGloss * iceFactor * isSurface;
				Lo += lightSpec * intensity[i] * faceGlint * NdotL;
			}
		}

		vec3 R = reflect(-V, N);
		vec3 worldR = normalize(invViewRot * R);

		vec3 primaryL = normalize(uLight[0].position.xyz);
		vec3 primaryCol = toLinear(clamp(uLight[0].specular.rgb, 0.0, 1.0));
		vec3 envColor = (isSurface > 0.5)
			? max(surfaceEnv.rgb, vec3(0.0))
			: SampleSpaceEnvironment(worldR, R, primaryL, primaryCol, intensity[0], ambientLinear, roughness);

		vec3 F_ibl = FresnelSchlickRoughness(NdotV, F0, roughness);
		vec3 kD_ibl = (vec3(1.0) - F_ibl) * (1.0 - metallic * 0.75);

		vec3 surfBounce = max(surfaceEnv.rgb, vec3(0.0));
		vec3 iblDiffuse = (isSurface > 0.5)
			? (kD_ibl * albedo * (ambientLinear * 0.45 + surfBounce))
			: (kD_ibl * albedo * (ambientLinear * 1.45 + vec3(0.018, 0.022, 0.032)));
		float iblSpecBoost = (isSurface > 0.5)
			? mix(0.24, mix(1.45, 0.28, roughness), iceFactor)
			: mix(mix(1.25, 0.28, roughness), mix(2.8, 0.32, roughness), iceFactor);
		vec3 iblSpecular = envColor * F_ibl * iblSpecBoost;
		vec3 iceRimCol = (isSurface > 0.5)
			? ((surfBounce * 1.4 + primaryCol * intensity[0] * 0.22) * vec3(0.88, 0.96, 1.05))
			: (vec3(0.14, 0.24, 0.36) * clamp(intensity[0], 0.15, 1.5));
		vec3 iceRim = iceRimCol * pow(1.0 - NdotV, 3.2) * crystalGloss * iceFactor;
		vec3 ambientTerm = (iblDiffuse + iblSpecular + iceRim) * surface.ambientOcclusion;

		Lo += EvalShipSpotLights(eyePos, N, V, albedo, roughness, 0.0);

		vec3 litSRGB = toSRGB(ACESFilm((ambientTerm + Lo) * max(sceneExposure, 0.01)));
		final_color = clamp(litSRGB + surface.emissive * 0.85, 0.0, 1.0);
	} else {
		surface.specular *= mix(1.0, crystalGloss, iceFactor);
		vec3 ambColor = (surfaceEnv.w > 0.5)
			? max(scene.ambient.xyz, toSRGB(max(surfaceEnv.rgb, vec3(0.0))) * 0.65)
			: scene.ambient.xyz;
		vec3 diffuse = ambColor * surface.color.xyz;
		vec3 specular = vec3(0.0);

		for (int i = 0; i < NUM_LIGHTS; ++i) {
			BlinnPhongDirectionalLight(uLight[i], intensity[i], surface, eyePos, diffuse, specular);
		}

		vec3 spotClassic = EvalShipSpotLights(eyePos, surface.normal, normalize(-eyePos), surface.color.rgb, 0.5, 0.0);
		final_color = diffuse * surface.ambientOcclusion + surface.emissive + specular + (1.0 - exp(-spotClassic * 0.85));
	}

	frag_color = vec4(final_color, outAlpha);
#else
	frag_color = vec4(surface.color.rgb, outAlpha);
#endif
}
