int _iSamples = 10;
int _oSamples = 8;

vec3 getAtmosBetaR()
{
	return (atmosWeatherParams.z >= 0.5)
		? atmosRayleighBeta.xyz
		: (1e-6 * vec3(3.8, 13.5, 33.1));
}

vec3 getAtmosBetaM()
{
	return (atmosWeatherParams.z >= 0.5)
		? (atmosMieParams.xyz * max(atmosWeatherParams.x, 1.0))
		: (1e-6 * vec3(21.0));
}

vec3 getAtmosBetaOzone()
{
	return (atmosWeatherParams.z >= 0.5 && atmosRayleighBeta.w > 0.0)
		? (1e-6 * vec3(0.65, 1.88, 0.085) * atmosRayleighBeta.w)
		: vec3(0.0);
}

float getAtmosMieG()
{
	return (atmosWeatherParams.z >= 0.5)
		? clamp(atmosMieParams.w, 0.45, 0.90)
		: 0.76f;
}

// get density at given point
vec2 getDensityAtPoint(const in vec3 rayStart, const in sampler2D densityLUT)
{
	float height = length(rayStart) - geosphereRadius; // in meters
	float maxHeight = max((geosphereAtmosTopRad - 1.f) * geosphereRadius, 1.0);

	float ratio = clamp(height / maxHeight, 0.0, 1.0);

	return exp(texture(densityLUT, vec2(0.0, ratio)).xy);
}

// replace (a, b) by (b, a) if a > b
vec2 sortAscending(const in vec2 segment)
{
	return (segment.x > segment.y) ? vec2(segment.y, segment.x) : segment;
}

// given a and b segments, return c = a \ b
vec4 segmentSubtraction(const in vec2 a, const in vec2 b)
{
	vec2 as = sortAscending(a);
	vec2 bs = sortAscending(b);

	// b could be inside a, leaving segments at both sides
	vec4 c;
	c.x = a.x;
	c.w = a.y;

	c.y = min(a.y, max(a.x, b.x));
	c.z = max(a.x, min(a.y, b.y));
	return c;
}

/*
 * given:
 * sunDirection - direction from camera to light source, normalized
 * dir - direction from camera to pixel being rendered, normalized
 * center - position of planet relative to camera, in absolute scale
 *
 * splits given ray into parts by planet shadow:
 * - xy: ray before shadow
 * - yz: ray inside shadow
 * - zw: ray after shadow
 */
vec4 getRaySegment(const in vec3 sunDirection, const in vec3 rayDirection, const in vec3 rayStart)
{
	// solve Cylinder entry/exit dist
	vec2 cylinder_intersect = rayCylinderIntersect(rayDirection, -rayStart, sunDirection, geosphereRadius);
	bool hasIntersect = cylinder_intersect.x != 0.0 || cylinder_intersect.y != 0.0;

	vec3 cylinder_near = rayStart + rayDirection * cylinder_intersect.x;
	vec3 cylinder_far  = rayStart + rayDirection * cylinder_intersect.y;

	// test if ray passes through shadow
	float a = dot(cylinder_near, sunDirection);
	float b = dot(cylinder_far , sunDirection);
	bool intersectsShadow = hasIntersect && (a < 0.f || b < 0.f);

	vec2 ground_intersect = raySphereIntersect(-rayStart, rayDirection, geosphereRadius);
	bool shadowVisible = intersectsShadow && ground_intersect.x == 0.f;

	/*
	* We have three options:
	* 1) Ray does not intersect shadow
	*    Do nothing
	* 2) Ray intersects shadow, starts inside
	*    (cylinder_intersect.y, tmax)
	* 3) Ray intersects shadow, starts outside
	*    (tmin, cylinder_intersect.x) + (cylinder_intersect.y, tmax)
	*/

	vec2 atmosphere_intersect = raySphereIntersect(-rayStart, rayDirection, geosphereRadius * geosphereAtmosTopRad);
	vec4 atmosphere_minus_shadow = shadowVisible ? segmentSubtraction(atmosphere_intersect, cylinder_intersect) : vec4(atmosphere_intersect.x, atmosphere_intersect.y, atmosphere_intersect.y, atmosphere_intersect.y);

	if (ground_intersect.x > 0.f) {
		atmosphere_minus_shadow.yzw = min(atmosphere_minus_shadow.yzw, ground_intersect.x);
	}
	if (ground_intersect.y < 0.f) {
		atmosphere_minus_shadow.xyz = max(atmosphere_minus_shadow.xyz, ground_intersect.y);
	}

	return atmosphere_minus_shadow;
}

vec3 calcTransmittancePrecomputed(const in vec2 opticalDepth, const in vec3 betaR, const in vec3 betaM, const in vec3 betaOzone)
{
	return exp(-((betaR + betaOzone * 0.45) * opticalDepth.x + betaM * opticalDepth.y));
}

vec3 calculateRayTransmittancePrecomputed(const in vec3 rayStart, const in vec3 rayDir, const in sampler2D scatterLUT, const in vec3 betaR, const in vec3 betaM, const in vec3 betaOzone)
{
	float height_scaled = clamp((length(rayStart) - 1.0) / max(geosphereAtmosTopRad - 1.0, 1e-6), 0.0, 1.0);
	float cos_phi = clamp(dot(rayDir, normalize(rayStart)), -1.0, 1.0);
	float alpha = acos(cos_phi) / PI;
	vec2 density = exp(texture(scatterLUT, vec2(alpha, height_scaled)).xy);
	return calcTransmittancePrecomputed(density, betaR, betaM, betaOzone);
}

vec3 directLight2dLUTPrecomputed(const in vec3 a, const in vec3 b, const in sampler2D scatterLUT, const in vec3 betaR, const in vec3 betaM, const in vec3 betaOzone) {
	float height = length(a) - geosphereRadius;
	float maxHeight = max((geosphereAtmosTopRad - 1.0) * geosphereRadius, 1.0);

	float height_scaled = clamp(height / maxHeight, 0.0, 1.0);

	vec3 diffAB = b - a;
	float abLen = length(diffAB);
	vec3 abDir = (abLen > 1e-4) ? (diffAB / abLen) : normalize(a);
	float cos_phi = clamp(dot(abDir, normalize(a)), -1.0, 1.0);
	vec2 density = exp(texture(scatterLUT, vec2(acos(cos_phi) / PI, height_scaled)).xy);

	return calcTransmittancePrecomputed(density, betaR, betaM, betaOzone);
}

vec3 directLight2dLUTDir(const in vec3 a, const in vec3 dir, const in sampler2D scatterLUT, const in vec3 betaR, const in vec3 betaM, const in vec3 betaOzone) {
	float height = length(a) - geosphereRadius;
	float maxHeight = max((geosphereAtmosTopRad - 1.0) * geosphereRadius, 1.0);
	float height_scaled = clamp(height / maxHeight, 0.0, 1.0);
	float cos_phi = clamp(dot(dir, normalize(a)), -1.0, 1.0);
	vec2 density = exp(texture(scatterLUT, vec2(acos(cos_phi) / PI, height_scaled)).xy);
	return calcTransmittancePrecomputed(density, betaR, betaM, betaOzone);
}

vec3 directLight2dLUT(const in vec3 a, const in vec3 b, const in sampler2D scatterLUT) {
	return directLight2dLUTPrecomputed(a, b, scatterLUT, getAtmosBetaR(), getAtmosBetaM(), getAtmosBetaOzone());
}


vec3 directLight1dLUT(const in vec3 a, const in vec3 b, const in sampler2D densityLUT, const int samples) {

	float segmentLength = length(b - a) / float(samples);

	vec2 density = vec2(0.f);
	for (int i = 0; i < samples; ++i) {
		vec3 c = mix(a, b, vec3((float(i) + 0.5) / float(samples)));

		density += segmentLength * getDensityAtPoint(c, densityLUT);
	}

	vec3 betaR = getAtmosBetaR();
	vec3 betaM = getAtmosBetaM();
	vec3 betaOzone = getAtmosBetaOzone();

	return exp(-((betaR + betaOzone * 0.45) * density.x + betaM * density.y));
}


vec3 calculateDirectLight(const in vec3 a, const in vec3 b, const in sampler2D densityLUT, const int samples, const in sampler2D scatterLUT)
{
    //return directLight1dLUT(a, b, densityLUT, samples);
    return directLight2dLUT(a, b, scatterLUT);
}

void processShadowDensity(const in vec3 a, const in vec3 b, inout vec2 iDensity, const in sampler2D densityLUT) {
	if (a == b)
		return;
	int iSamples = _iSamples;
	float iSegmentLength = length(b - a) / float(iSamples);
	if (iSegmentLength == 0.0)
		return;
	for (int i = 0; i < iSamples; ++i) {
		vec3 c = mix(a, b, vec3((float(i) + 0.5) / float(iSamples)));
		iDensity += iSegmentLength * getDensityAtPoint(c, densityLUT);
	}
}

void processLight(const in vec3 a, const in vec3 b, inout vec2 iDensity, inout vec3 color, const in vec3 sunDirection, const in vec3 rayDirection, const in vec4 diffuse, const in float uneclipsed, const in sampler2D densityLUT, const in sampler2D scatterLUT) {
	if (a == b)
		return;

	float mu = dot(rayDirection, sunDirection);
	float phaseR = rayleighPhaseFunction(mu);
	float phaseM = miePhaseFunction(getAtmosMieG(), mu);
	vec3 betaR = getAtmosBetaR();
	vec3 betaM = getAtmosBetaM();
	vec3 betaOzone = getAtmosBetaOzone();

	int iSamples = _iSamples;
	float iSegmentLength = length(b - a) / float(iSamples);
	if (iSegmentLength == 0.0) {
		return;
	}

	for (int i = 0; i < iSamples; ++i) {
		vec3 c = mix(a, b, vec3((float(i) + 0.5) / float(iSamples)));

		vec2 deltaDensity = iSegmentLength * getDensityAtPoint(c, densityLUT);
		vec2 intersect = raySphereIntersect(-c, sunDirection, geosphereRadius);

		if (intersect.y <= 0.f) {
			// before scattering
			vec3 color0 = diffuse.xyz * directLight2dLUTDir(c, sunDirection, scatterLUT, betaR, betaM, betaOzone);

			// during scattering
			vec3 color1R = color0 * betaR * phaseR * deltaDensity.x;
			vec3 color1M = color0 * betaM * phaseM * deltaDensity.y;
			vec3 color1 = color1R + color1M;

			// after scattering
			color += color1 * calcTransmittancePrecomputed(iDensity, betaR, betaM, betaOzone);
		}

		iDensity += deltaDensity;
	}
}

vec3 calculateIncidentLightAB(const in vec3 sunDirection, const in vec3 rayStart, const in vec3 rayEnd, const in vec4 diffuse, const in float uneclipsed, const in sampler2D densityLUT, const in sampler2D scatterLUT)
{
    vec3 rayDirection = normalize(rayEnd - rayStart);
    float rayLength   = length(rayEnd - rayStart);

	vec4 segment = getRaySegment(sunDirection, rayDirection, rayStart);

	/*
	 * rayStart -> enterAtm -> enterShadow -> exitShadow -> exitAtm -> rayFinish
	 */
	float enterAtm    = min(rayLength, segment.x);
	float enterShadow = min(rayLength, segment.y);
	float exitShadow  = min(rayLength, segment.z);
	float exitAtm     = min(rayLength, segment.w);

	vec3 a = rayStart + rayDirection * enterAtm;
	vec3 b = rayStart + rayDirection * enterShadow;
	vec3 c = rayStart + rayDirection * exitShadow;
	vec3 d = rayStart + rayDirection * exitAtm;

	vec2 density = vec2(0.0);
	vec3 color = vec3(0.f);

	processLight(a, b, density, color, sunDirection, rayDirection, diffuse, uneclipsed, densityLUT, scatterLUT);
	processShadowDensity(b, c, density, densityLUT);
	processLight(c, d, density, color, sunDirection, rayDirection, diffuse, uneclipsed, densityLUT, scatterLUT);

	return color;
}

vec3 calculateIncidentLight(const in vec3 sunDirection, const in vec3 rayDirection, const in vec3 rayStart, const in vec4 diffuse, const in float uneclipsed, const in sampler2D densityLUT, const in sampler2D scatterLUT)
{
	vec4 segment = getRaySegment(sunDirection, rayDirection, rayStart);

	/*
	 * rayStart -> enterAtm -> enterShadow -> exitShadow -> exitAtm -> rayFinish
	 */
	float enterAtm    = segment.x;
	float enterShadow = segment.y;
	float exitShadow  = segment.z;
	float exitAtm     = segment.w;

	vec3 a = rayStart + rayDirection * enterAtm;
	vec3 b = rayStart + rayDirection * enterShadow;
	vec3 c = rayStart + rayDirection * exitShadow;
	vec3 d = rayStart + rayDirection * exitAtm;

	vec2 density = vec2(0.0);
	vec3 color = vec3(0.f);

	processLight(a, b, density, color, sunDirection, rayDirection, diffuse, uneclipsed, densityLUT, scatterLUT);
	processShadowDensity(b, c, density, densityLUT);
	processLight(c, d, density, color, sunDirection, rayDirection, diffuse, uneclipsed, densityLUT, scatterLUT);

	return color;
}

vec3 calculateTerrainLight(const in vec3 sunDirection, const in vec3 rayDirection, const in vec3 camera, const in sampler2D densityLUT, const int samples, const in sampler2D scatterLUT)
{
	// get terrain intersection
	vec2 sectTerrain = raySphereIntersect(camera, rayDirection, geosphereRadius);
	vec3 rayStart = rayDirection * sectTerrain.x + camera;

	vec2 sectAtm = raySphereIntersect(-rayStart, sunDirection, geosphereRadius * geosphereAtmosTopRad);
	vec3 rayFinish = sunDirection * sectAtm.y + rayStart;

	vec3 light = calculateDirectLight(rayStart, rayFinish, densityLUT, samples, scatterLUT);

	return light;
}

vec3 calculateTerrainColor(const in vec4 planet, const in vec4 atmosphere, const in vec4 lightColor, const in vec3 lightDir, const in vec3 rayStart, const in vec3 rayDir, const in float uneclipsed, const in sampler2D densityLUT, const in sampler2D scatterLUT)
{
	// rayStart is already multiplied by planet radius
	vec3 planetPosition = planet.xyz * planet.w + rayStart;

	vec3 atmospherePosition = atmosphere.xyz * atmosphere.w;

	vec3 light = calculateTerrainLight(lightDir, rayDir, planetPosition, densityLUT, _iSamples, scatterLUT);

	return light;
}

vec3 calculateAtmosphereColor(const in vec4 planet, const in vec4 atmosphere, const in vec4 lightColor, const in vec3 lightDir, const in vec3 rayStart, const in vec3 rayDir, const in float uneclipsed, const in sampler2D densityLUT, const in sampler2D scatterLUT)
{
    // rayStart is already multiplied by planet radius
    vec3 planetPosition = planet.xyz * planet.w + rayStart;

    vec3 atmospherePosition = atmosphere.xyz * atmosphere.w;

    return calculateIncidentLight(lightDir, rayDir, -planetPosition, lightColor, uneclipsed, densityLUT, scatterLUT);
}

vec3 calculateAtmosphereColorAB(const in vec4 planet, const in vec4 atmosphere, const in vec3 rayStart, const in vec3 rayEnd, const in vec4 lightColor, const in vec3 lightDir, const in float uneclipsed, const in sampler2D densityLUT, const in sampler2D scatterLUT)
{
    // rayStart is already multiplied by planet radius
    vec3 planetPositionStart = planet.xyz * planet.w + rayStart;
    vec3 planetPositionEnd = planet.xyz * planet.w + rayEnd;

    vec3 atmospherePosition = atmosphere.xyz * atmosphere.w;
    return calculateIncidentLightAB(lightDir, -planetPositionStart, -planetPositionEnd, lightColor, uneclipsed, densityLUT, scatterLUT);
}

// Compute the per-wavelength (RGB) optical transmittance of an atmospheric
// medium over the given optical depth. This is a convenience function.
vec3 calcTransmittance(const in vec2 opticalDepth)
{
	vec3 betaR = getAtmosBetaR();
	vec3 betaM = getAtmosBetaM();
	vec3 betaOzone = getAtmosBetaOzone();

	return exp(-((betaR + betaOzone * 0.45) * opticalDepth.x + betaM * opticalDepth.y));
}

// Compute the atmospheric transmittance along a ray from a point within the atmosphere to a point on the edge of the atmosphere.
// NOTE: rayStart is relative to geosphereCenter
// NOTE: rayDir points "out" of the atmosphere
vec3 calculateRayTransmittance(const in vec3 rayStart, const in vec3 rayDir, const in sampler2D scatterLUT)
{
	// Compute the height of the sampled point in the atmosphere in 0..1
	float height_scaled = clamp((length(rayStart) - 1.0) / max(geosphereAtmosTopRad - 1.0, 1e-6), 0.0, 1.0);

	// To compute the density of the atmosphere along the ray, we need to know
	// the angle of the ray relative to vertical.
	float cos_phi = clamp(dot(rayDir, normalize(rayStart)), -1.0, 1.0); //* 0.5 + 0.5;
	float alpha = acos(cos_phi) / PI;

	// Density is stored to the texture in log scale
	vec2 density = exp(texture(scatterLUT, vec2(alpha, height_scaled)).xy);

	// Compute the transmittance factor for the three color wavelengths we are rendering.
	return calcTransmittance(density);
}

// Compute the in-scattering of light along a ray from a point in the atmosphere
// until its exit. RayDir points in the direction the light being in-scattered will travel.
//
// The parameterization is backwards because it is much easier to express a
// *surface shader* in terms of the surface being shaded.
vec3 calculateRayInscattering(inout vec2 opticalDepth, const in vec3 rayStart, const in vec3 rayDir, const in float rayLength, const in vec3 lightDir, const in vec3 lightColor, const in sampler2D densityLUT, const in sampler2D scatterLUT)
{
	vec3 color = vec3(0.0);

	vec2 atmos = raySphereIntersect(-rayStart, rayDir, geosphereAtmosTopRad);
	if (atmos.y == 0.0)
		return color; // early-out if we're not in an atmosphere

	float atmosDist = min(atmos.y, rayLength);
	vec3 atmosExit = rayStart + rayDir * atmosDist;

	// This phase function uses the convention that the ray points from the
	// camera to the surface so we need to invert the ray dir here.
	float mu = dot(-rayDir, lightDir);
	float phaseR = rayleighPhaseFunction(mu);
	float phaseM = miePhaseFunction(getAtmosMieG(), mu);
	vec3 betaR = getAtmosBetaR();
	vec3 betaM = getAtmosBetaM();
	vec3 betaOzone = getAtmosBetaOzone();

	float iSegmentLength = geosphereRadius * atmosDist / float(_iSamples);
	if (iSegmentLength == 0.0) {
		return color;
	}

	for (int i = 0; i < _iSamples; ++i) {
		// Trace backwards from the exit to the start of the ray to accumulate
		// optical depth over the sample ray.
		vec3 c = mix(atmosExit, rayStart, vec3((float(i) + 0.5) / float(_iSamples)));

		float heightRatio = (length(c) - 1.0) / (geosphereAtmosTopRad - 1.0);
		vec2 avgDensity = exp(texture(densityLUT, vec2(0.0, heightRatio)).xy);

		vec2 deltaDensity = iSegmentLength * avgDensity;

		// Smooth geometric planet-horizon shadow (fixes step(0, intersect.y) which was always 1.0)
		float rSq = max(dot(c, c), 1.0);
		float horizonCos = -sqrt(max(0.0, 1.0 - 1.0 / rSq));
		float sunLit = smoothstep(horizonCos - 0.018, horizonCos + 0.018, dot(normalize(c), lightDir));

		// outscattering of light reaching this point
		vec3 color0 = lightColor * calculateRayTransmittancePrecomputed(c, lightDir, scatterLUT, betaR, betaM, betaOzone);

		// evaluate the phase function to find the wavelength-dependent
		// proportion of light being scattered in the camera direction
		vec3 color1R = color0 * betaR * phaseR * deltaDensity.x;
		vec3 color1M = color0 * betaM * phaseM * deltaDensity.y;
		vec3 color1 = color1R + color1M;

		// outscattering of this new light on the way to the camera
		vec3 color2 = color1 * calcTransmittancePrecomputed(opticalDepth, betaR, betaM, betaOzone);

		opticalDepth += deltaDensity;
		color += sunLit * color2;
	}

	return color;
}

// Fast 6-sample Rayleigh+Mie sky radiance along an upward reflected ray from the planet surface.
// Matches rayleigh_geosphere_sky_full.frag exposure and spectrum so ocean reflections mirror the true sky dome.
vec3 calculateReflectedSkyColor(const in vec3 surfaceP, const in vec3 reflDir, const in vec3 lightDir, const in vec3 lightColor, const in sampler2D densityLUT, const in sampler2D scatterLUT)
{
	float rStart = max(length(surfaceP), 1.0001);
	vec3 pStart = normalize(surfaceP) * rStart;
	vec2 atmos = raySphereIntersect(-pStart, reflDir, geosphereAtmosTopRad);
	if (atmos.y <= 0.0)
		return vec3(0.0);

	const int kReflSamples = 6;
	float segLen = geosphereRadius * atmos.y / float(kReflSamples);
	if (segLen <= 0.0)
		return vec3(0.0);

	float mu = dot(reflDir, lightDir);
	float phaseR = rayleighPhaseFunction(mu);
	float phaseM = miePhaseFunction(getAtmosMieG(), mu);
	vec3 betaR = getAtmosBetaR();
	vec3 betaM = getAtmosBetaM();
	vec3 betaOzone = getAtmosBetaOzone();

	vec2 iDensity = vec2(0.0);
	vec3 accum = vec3(0.0);
	vec3 pEnd = pStart + reflDir * atmos.y;

	for (int i = 0; i < kReflSamples; ++i) {
		vec3 c = mix(pStart, pEnd, (float(i) + 0.5) / float(kReflSamples));
		float heightRatio = clamp((length(c) - 1.0) / max(geosphereAtmosTopRad - 1.0, 1e-5), 0.0, 1.0);
		vec2 deltaDensity = segLen * exp(texture(densityLUT, vec2(0.0, heightRatio)).xy);

		float rSq = max(dot(c, c), 1.0);
		float horizonCos = -sqrt(max(0.0, 1.0 - 1.0 / rSq));
		float sunLit = smoothstep(horizonCos - 0.015, horizonCos + 0.015, dot(normalize(c), lightDir));

		if (sunLit > 0.001) {
			vec3 color0 = lightColor * calculateRayTransmittancePrecomputed(c, lightDir, scatterLUT, betaR, betaM, betaOzone);
			vec3 color1 = color0 * (betaR * phaseR * deltaDensity.x + betaM * phaseM * deltaDensity.y);
			vec3 color2 = color1 * calcTransmittancePrecomputed(iDensity, betaR, betaM, betaOzone);
			accum += sunLit * color2;
		}
		iDensity += deltaDensity;
	}
	return accum;
}
