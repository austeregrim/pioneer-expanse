// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "attributes.glsl"
#include "lib.glsl"

uniform float uTime;

out vec2 vUV;
out vec3 vMeta;

void main(void)
{
	float t = mod(uTime * 0.14, 512.0);
	float phase = a_normal.x;
	float speed = a_normal.y;

	float archProfile = sin(clamp(a_uv0.x, 0.0, 1.0) * 3.14159265);
	float breathe = 0.028 * sin(t * speed * 1.3 + phase * 6.2831853) * archProfile;
	vec3 radialDir = normalize(a_vertex.xyz);
	vec3 pos = a_vertex.xyz + radialDir * breathe;

	vUV = a_uv0.xy;
	vMeta = vec3(phase, speed, max(0.0, length(pos) - 1.0));
	gl_Position = uViewProjectionMatrix * vec4(pos, 1.0);
}
