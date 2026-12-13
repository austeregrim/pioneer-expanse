// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "attributes.glsl"
#include "lib.glsl"

in vec2 vQuadUV;
in vec4 vColor;

out vec4 frag_color;

void main(void)
{
	float r = length(vQuadUV);
	if (r >= 1.0)
		discard;

	float edgeMask = 1.0 - smoothstep(0.72, 1.0, r);
	float glare = vColor.a;

	float core = exp(-r * 15.5) * 1.45;
	float halo = exp(-r * 5.2) * (0.42 + 0.24 * glare);

	float ang = atan(vQuadUV.y, vQuadUV.x) + 0.261799;
	float primarySpikes = pow(abs(cos(ang * 3.0)), 44.0) * exp(-r * 2.8) * smoothstep(0.0, 0.03, r);
	float secondarySpikes = pow(abs(cos((ang + 0.523599) * 3.0)), 64.0) * exp(-r * 4.4) * smoothstep(0.0, 0.04, r);
	float starburst = (primarySpikes * 0.92 + secondarySpikes * 0.34) * glare;

	float anamorphic = exp(-abs(vQuadUV.y) * 42.0) * exp(-abs(vQuadUV.x) * 2.6) * smoothstep(0.25, 1.0, glare) * 0.42;

	vec3 whiteHot = vec3(1.0, 0.99, 0.97);
	vec3 coreCol = mix(vColor.rgb, whiteHot, clamp(exp(-r * 10.0) * 0.88, 0.0, 1.0));
	vec3 spikeCol = mix(vColor.rgb, whiteHot, clamp(exp(-r * 3.2) * 0.65, 0.0, 1.0));
	vec3 glintCol = mix(vColor.rgb, vec3(0.82, 0.94, 1.0), 0.45);

	vec3 finalRGB = (coreCol * core + vColor.rgb * halo + spikeCol * starburst + glintCol * anamorphic) * edgeMask;

	frag_color = vec4(clamp(finalRGB, 0.0, 1.8), 1.0);
}
