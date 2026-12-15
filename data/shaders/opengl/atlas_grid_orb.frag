// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "attributes.glsl"
#include "lib.glsl"

uniform vec4 orbColor;
uniform vec4 orbParams; // x = time, y = unused, z = unused, w = unused
in vec2 texCoord0;

out vec4 frag_color;

void main(void)
{
	// Map UV [0,1] -> [-1,1], sphere radius 0.84 leaves room for soft outer rim
	vec2 p = (texCoord0 * 2.0 - 1.0) / 0.84;
	float r2 = dot(p, p);
	float r = sqrt(r2);

	if (r > 1.14)
		discard;

	// Outer holographic halo
	if (r > 1.0) {
		float halo = (1.0 - smoothstep(1.0, 1.14, r)) * 0.24;
		frag_color = vec4(orbColor.rgb, halo * orbColor.a);
		return;
	}

	float z = sqrt(max(0.0, 1.0 - r2));
	vec3 n = normalize(vec3(p.x, p.y, z));

	// Tilt 20 deg around X and gently rotate around Y
	float tilt = 0.34906585;
	float ct = cos(tilt);
	float st = sin(tilt);
	vec3 nt = vec3(n.x, n.y * ct - n.z * st, n.y * st + n.z * ct);

	float yaw = orbParams.x * 0.10;
	float cy = cos(yaw);
	float sy = sin(yaw);
	vec3 nr = vec3(nt.x * cy + nt.z * sy, nt.y, -nt.x * sy + nt.z * cy);

	// Latitude / Longitude meridian grid (12 meridians, 6 parallels)
	float lon = atan(nr.z, nr.x) / 3.14159265; // [-1, 1]
	float lat = asin(clamp(nr.y, -1.0, 1.0)) / 1.57079633; // [-1, 1]

	float lonCoord = lon * 6.0;
	float latCoord = lat * 3.0;

	float lonDist = abs(fract(lonCoord - 0.5) - 0.5);
	float latDist = abs(fract(latCoord - 0.5) - 0.5);

	float fwLon = max(fwidth(lonCoord), 0.025);
	float fwLat = max(fwidth(latCoord), 0.025);

	float lonLine = 1.0 - smoothstep(0.0, fwLon * 1.35, lonDist);
	float latLine = 1.0 - smoothstep(0.0, fwLat * 1.35, latDist);

	// Emphasize equator slightly
	float eqDist = abs(lat * 3.0);
	float eqLine = (1.0 - smoothstep(0.0, fwLat * 1.6, eqDist)) * 0.35;

	float grid = clamp(max(lonLine, latLine) + eqLine, 0.0, 1.0);
	float fresnel = pow(clamp(1.0 - z, 0.0, 1.0), 2.1);

	vec3 baseFill = vec3(0.028, 0.075, 0.118);
	vec3 col = mix(baseFill, orbColor.rgb, clamp(grid * 0.72 + fresnel * 0.85, 0.0, 1.0));
	float rimAA = 1.0 - smoothstep(0.975, 1.0, r);
	float alpha = clamp(0.84 + grid * 0.14 + fresnel * 0.14, 0.0, 0.98) * rimAA * orbColor.a;

	frag_color = vec4(col, alpha);
}
