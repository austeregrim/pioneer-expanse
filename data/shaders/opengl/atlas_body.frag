// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "attributes.glsl"
#include "lib.glsl"

uniform sampler2D texture0;
uniform vec4 atlasParams; // x = sphereRadiusUV, y = isBlackHole, z = isStar, w = pixelSteps (0 = full crisp)
in vec2 texCoord0;

out vec4 frag_color;

void main(void)
{
	vec2 sampleUV = texCoord0;
	if (atlasParams.w > 0.5) {
		sampleUV = (floor(texCoord0 * atlasParams.w) + 0.5) / atlasParams.w;
	}
	vec4 tex = texture(texture0, sampleUV);
	vec2 centered = sampleUV - vec2(0.5);
	float dist = length(centered);
	float maxCoord = max(abs(centered.x), abs(centered.y));
	float edgeFade = 1.0 - smoothstep(0.44, 0.50, maxCoord);

	float sphereMask = 0.0;
	if (atlasParams.y > 0.5) {
		// Black hole: solid event horizon core at center, glowing accretion disc outside
		sphereMask = 1.0 - smoothstep(0.115, 0.135, dist);
	} else if (atlasParams.x > 0.001) {
		sphereMask = 1.0 - smoothstep(atlasParams.x - 0.009, atlasParams.x + 0.004, dist);
	}

	float lum = max(tex.r, max(tex.g, tex.b));
	float outerAlpha = clamp(max(tex.a, lum * (atlasParams.z > 0.5 ? 1.15 : 1.35)), 0.0, 1.0) * edgeFade;
	float alpha = max(sphereMask, outerAlpha);
	if (alpha < 0.004)
		discard;

	vec3 rgb = tex.rgb * mix(edgeFade, 1.0, sphereMask);
	frag_color = vec4(rgb, alpha);
}
