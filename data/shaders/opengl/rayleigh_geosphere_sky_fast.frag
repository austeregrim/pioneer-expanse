// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "attributes.glsl"
#include "lib.glsl"
#include "basesphere_uniforms.glsl"
#include "rayleigh-lib.glsl"

in vec4 varyingEyepos;
in vec4 vertexColor;

uniform vec4 AtmoScanParams;
uniform vec3 AtmoObjAxisX;
uniform vec3 AtmoObjAxisY;
uniform vec3 AtmoObjAxisZ;

out vec4 frag_color;

void main(void)
{
    vec4 color = vec4(vertexColor.rgb, 1.0) * 20.0;

    float atmoVisMask = 1.0;
    float fragLatNorm = 0.0;
    bool atmoSweepActive = (AtmoScanParams.z > 0.5);
    if (atmoSweepActive && dot(AtmoObjAxisY, AtmoObjAxisY) > 0.25) {
        vec3 eyenorm = normalize(varyingEyepos.xyz);
        vec2 atmosDist = raySphereIntersect(geosphereCenter, eyenorm, geosphereAtmosTopRad);
        vec3 pMid = 0.5 * ((atmosDist.x * eyenorm - geosphereCenter) + (atmosDist.y * eyenorm - geosphereCenter));
        float rMid = max(length(pMid), 1e-4);
        vec3 viewN = pMid / rMid;
        vec3 objDir = normalize(vec3(dot(viewN, AtmoObjAxisX), dot(viewN, AtmoObjAxisY), dot(viewN, AtmoObjAxisZ)));
        fragLatNorm = asin(clamp(objDir.y, -1.0, 1.0)) * 0.63661977;
        if (AtmoScanParams.z >= 2.5) {
            atmoVisMask = 1.0 - smoothstep(AtmoScanParams.y - 0.006, AtmoScanParams.y + 0.006, fragLatNorm);
        } else if (AtmoScanParams.z >= 1.5) {
            atmoVisMask = smoothstep(AtmoScanParams.y - 0.006, AtmoScanParams.y + 0.006, fragLatNorm);
        }
    }

    frag_color = toSRGB(1.0 - exp(-color)) * atmoVisMask;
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
