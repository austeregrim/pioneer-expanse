// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "attributes.glsl"
#include "lib.glsl"

out vec4 v_color;
out float v_pointSize;
out vec3 v_starMeta;

uniform vec4 starBoost;

void main(void)
{
	gl_Position = uViewProjectionMatrix * a_vertex;
	float ptSize = 1.0;
	float targetPx = 1.0;
	float haloFactor = 0.0;
	float fluxScale = 1.0;

	if (starBoost.w > 0.0) {
		float resScale = starBoost.w;
		float sizeRef = (a_normal.z > 0.05) ? a_normal.z : 0.75;
		float scaledRef = (sizeRef > 1.0) ? (1.0 + (sizeRef - 1.0) * max(starBoost.x, 0.75)) : sizeRef;
		targetPx = scaledRef * resScale;
		haloFactor = clamp((scaledRef - 1.05) / 0.80, 0.0, 1.0);
		if (targetPx <= 1.02) {
			ptSize = 1.0;
			fluxScale = pow(clamp(targetPx, 0.50, 1.0), 0.45);
		} else {
			float quadMult = mix(2.2, 2.8, haloFactor);
			ptSize = max(2.0, targetPx * quadMult);
		}
	} else {
		float isBright = (a_normal.z > 0.05) ? 1.0 : 0.0;
		ptSize = (isBright > 0.5) ? (1.0 + a_normal.z * max(starBoost.x, 0.75)) : 1.0;
		targetPx = ptSize;
		haloFactor = isBright;
	}

	gl_PointSize = ptSize;
	v_pointSize = ptSize;
	v_starMeta = vec3(targetPx, haloFactor, fluxScale);
	v_color = a_color;
}
