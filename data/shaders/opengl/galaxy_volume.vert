// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "attributes.glsl"
#include "lib.glsl"

out vec2 vNDC;

void main(void)
{
	gl_Position = vec4(a_vertex.xy, 0.0, 1.0);
	vNDC = a_vertex.xy;
}
