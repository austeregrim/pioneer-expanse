// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "WeatherSystem.h"

#include "MathUtil.h"
#include "galaxy/SystemBody.h"
#include "perlin.h"

#include <algorithm>
#include <cmath>

namespace {

	inline double Smoothstep(double edge0, double edge1, double x)
	{
		if (edge1 <= edge0)
			return (x >= edge1) ? 1.0 : 0.0;
		const double t = Clamp((x - edge0) / (edge1 - edge0), 0.0, 1.0);
		return t * t * (3.0 - 2.0 * t);
	}

	inline double Fbm3(vector3d p, int octaves)
	{
		double sum = 0.0;
		double amp = 0.55;
		double norm = 0.0;
		for (int i = 0; i < octaves; ++i) {
			sum += amp * noise(p);
			norm += amp;
			p = p * 2.07 + vector3d(11.3, 5.7, 8.9);
			amp *= 0.5;
		}
		return (norm > 0.0) ? (sum / norm) : 0.0;
	}

	inline vector3d RotateY(const vector3d &v, double ang)
	{
		const double c = std::cos(ang);
		const double s = std::sin(ang);
		return vector3d(c * v.x + s * v.z, v.y, -s * v.x + c * v.z);
	}

	inline uint64_t SplitMix64(uint64_t x)
	{
		x += 0x9e3779b97f4a7c15ULL;
		x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
		x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
		return x ^ (x >> 31);
	}

	inline double HashToUnitDouble(uint64_t x)
	{
		return double(SplitMix64(x) >> 11) * (1.0 / 9007199254740992.0);
	}

	WeatherPlanetParams MakeParamsFromSystemBody(const SystemBody *sbody, double altitudeM, double gameTime, double aglM = -1.0)
	{
		WeatherPlanetParams params;
		if (!sbody)
			return params;

		params.hasAtmosphere = sbody->HasAtmosphere();
		params.planetRadius = sbody->GetRadius();
		params.atmRadius = sbody->GetAtmRadius();
		params.surfacePressureAtm = sbody->GetAtmSurfacePressure();
		params.surfaceDensity = sbody->GetAtmSurfaceDensity();
		params.averageTempK = double(sbody->GetAverageTemp());
		params.volatileGas = sbody->GetVolatileGas();
		params.volatileLiquid = sbody->GetVolatileLiquid();
		params.volatileIces = sbody->GetVolatileIces();
		params.volcanicity = sbody->GetVolcanicity();
		params.rotationPeriodSec = sbody->GetRotationPeriod();
		// Moist/greenhouse lapse rate scaled by surface gravity & ocean/pressure damping
		const double gravity = sbody->CalcSurfaceGravity();
		const double dryLapse = (gravity / 1000.5) * 0.66;
		const double moistDamping = 1.0 - 0.28 * Clamp(params.volatileLiquid, 0.0, 1.0) * Clamp(params.surfacePressureAtm / 2.0, 0.0, 1.0);
		params.lapseRateKPerM = Clamp(dryLapse * moistDamping, 0.0018, 0.0085);
		params.aglM = aglM;
		params.axialTiltRad = sbody->GetAxialTilt();
		params.atmosOxidizing = sbody->GetAtmosOxidizing();
		params.seed = sbody->GetSeed();

		// Resolve orbital position around parent star (walking up for moons) for true seasonal subsolar latitude
		const SystemBody *orbBody = sbody;
		while (orbBody->GetParent() && orbBody->GetParent()->GetSuperType() != SystemBody::SUPERTYPE_STAR) {
			orbBody = orbBody->GetParent();
		}
		if (orbBody && orbBody->GetParent() && orbBody->GetParent()->GetSuperType() == SystemBody::SUPERTYPE_STAR) {
			const Orbit &orb = orbBody->GetOrbit();
			const double sma = orb.GetSemiMajorAxis();
			if (sma > 1.0 && orb.GetEccentricity() >= 0.0 && orb.GetEccentricity() < 1.0) {
				const double period = orb.Period();
				if (period > 1.0) {
					struct SeasonalOrbitCacheEntry {
						bool valid = false;
						const SystemBody *orbBody = nullptr;
						uint32_t seed = 0;
						double semiMajorAxis = 0.0;
						double period = 0.0;
						double axialTiltRad = 0.0;
						double cachedTime = 0.0;
						double subsolarLatRad = 0.0;
						double solarTrend = 0.0;
					};
					static constexpr size_t SEASON_CACHE_SLOTS = 8;
					thread_local SeasonalOrbitCacheEntry s_seasonCache[SEASON_CACHE_SLOTS];
					thread_local size_t s_seasonCursor = 0;

					const uint32_t orbSeed = orbBody->GetSeed();
					const double maxDt = std::min(60.0, period * 0.0005);
					bool cacheHit = false;
					for (const SeasonalOrbitCacheEntry &entry : s_seasonCache) {
						if (entry.valid &&
							entry.orbBody == orbBody &&
							entry.seed == orbSeed &&
							entry.semiMajorAxis == sma &&
							entry.period == period &&
							entry.axialTiltRad == params.axialTiltRad &&
							std::abs(gameTime - entry.cachedTime) < maxDt) {
							params.seasonSubsolarLatRad = entry.subsolarLatRad;
							params.seasonSolarTrend = entry.solarTrend;
							cacheHit = true;
							break;
						}
					}

					if (!cacheHit) {
						const double trendDt = std::min(period * 0.05, std::max(60.0, period * 0.002));
						const vector3d orbPos = orb.OrbitalPosAtTime(gameTime);
						const vector3d orbPosNext = orb.OrbitalPosAtTime(gameTime + trendDt);
						if (orbPos.LengthSqr() > 1e-6) {
							const vector3d spinAxis = matrix3x3d::RotateX(params.axialTiltRad) * vector3d(0.0, 1.0, 0.0);
							const vector3d sunDir = (-orbPos).Normalized();
							const vector3d sunDirNext = (-orbPosNext).NormalizedSafe();
							const double sinSub = Clamp(spinAxis.Dot(sunDir), -1.0, 1.0);
							const double sinSubNext = Clamp(spinAxis.Dot(sunDirNext), -1.0, 1.0);
							params.seasonSubsolarLatRad = std::asin(sinSub);
							params.seasonSolarTrend = sinSubNext - sinSub;
						}
						SeasonalOrbitCacheEntry &slot = s_seasonCache[s_seasonCursor];
						slot.valid = true;
						slot.orbBody = orbBody;
						slot.seed = orbSeed;
						slot.semiMajorAxis = sma;
						slot.period = period;
						slot.axialTiltRad = params.axialTiltRad;
						slot.cachedTime = gameTime;
						slot.subsolarLatRad = params.seasonSubsolarLatRad;
						slot.solarTrend = params.seasonSolarTrend;
						s_seasonCursor = (s_seasonCursor + 1) % SEASON_CACHE_SLOTS;
					}
				}
			}
		}

		if (params.hasAtmosphere && params.atmRadius > 1.0 && altitudeM < params.atmRadius) {
			const double h = std::max(0.0, altitudeM);
			params.pressureAtAlt = (h <= 0.0) ? params.surfacePressureAtm : sbody->GetAtmPressure(h);
			params.densityAtAlt = (h <= 0.0) ? params.surfaceDensity : sbody->GetAtmDensity(h, params.pressureAtAlt);
		}
		return params;
	}

	static WeatherDebugOverride s_debugOverride{};
	static uint32_t s_debugOverrideGen = 0;

} // namespace

void WeatherSystem::SetDebugOverride(const WeatherDebugOverride &ov)
{
	s_debugOverride = ov;
	++s_debugOverrideGen;
	s_debugOverride.generation = s_debugOverrideGen;
}

const WeatherDebugOverride &WeatherSystem::GetDebugOverride()
{
	return s_debugOverride;
}

void WeatherSystem::ClearDebugOverride()
{
	s_debugOverride = WeatherDebugOverride{};
	++s_debugOverrideGen;
	s_debugOverride.generation = s_debugOverrideGen;
}

uint32_t WeatherSystem::GetDebugOverrideGeneration()
{
	return s_debugOverrideGen;
}

void WeatherSystem::BuildLocalENU(const vector3d &posRotFrame, vector3d &outEast, vector3d &outNorth, vector3d &outUp)
{
	outUp = posRotFrame.NormalizedSafe();
	if (outUp.LengthSqr() < 1e-12)
		outUp = vector3d(0.0, 1.0, 0.0);

	outEast = vector3d(0.0, 1.0, 0.0).Cross(outUp);
	if (outEast.LengthSqr() < 1e-8)
		outEast = vector3d(1.0, 0.0, 0.0).Cross(outUp);
	outEast = outEast.NormalizedSafe();
	outNorth = outUp.Cross(outEast).NormalizedSafe();
}

WeatherState WeatherSystem::Sample(const SystemBody *sbody, const vector3d &posRotFrame, double gameTime)
{
	return SampleWithAgl(sbody, posRotFrame, gameTime, -1.0);
}

WeatherState WeatherSystem::SampleWithAgl(const SystemBody *sbody, const vector3d &posRotFrame, double gameTime, double aglM)
{
	if (!sbody)
		return WeatherState{};

	const double dist = posRotFrame.Length();
	const double altitudeM = std::max(0.0, dist - sbody->GetRadius());
	const WeatherPlanetParams params = MakeParamsFromSystemBody(sbody, altitudeM, gameTime, aglM);
	return SampleFromParams(params, posRotFrame, gameTime);
}

WeatherState WeatherSystem::Sample(const SystemBody *sbody, const vector3d &unitDir, double altitudeM, double gameTime)
{
	if (!sbody)
		return WeatherState{};

	const vector3d dir = (unitDir.LengthSqr() > 1e-12) ? unitDir.Normalized() : vector3d(0.0, 1.0, 0.0);
	const double clampedAlt = std::max(0.0, altitudeM);
	const WeatherPlanetParams params = MakeParamsFromSystemBody(sbody, clampedAlt, gameTime);
	return SampleFromParams(params, dir * (params.planetRadius + clampedAlt), gameTime);
}

WeatherState WeatherSystem::SampleFromParams(const WeatherPlanetParams &params, const vector3d &posRotFrame, double gameTime)
{
	WeatherState out;
	const double dist = posRotFrame.Length();
	const double altitudeM = std::max(0.0, dist - params.planetRadius);
	out.altitudeM = altitudeM;
	out.pressureAtm = std::max(0.0, params.pressureAtAlt);
	out.densityKgM3 = std::max(0.0, params.densityAtAlt);

	if (!params.hasAtmosphere || params.atmRadius <= 1.0 || altitudeM >= params.atmRadius || out.densityKgM3 < 1e-4) {
		out.hasAtmosphere = false;
		return out;
	}

	out.hasAtmosphere = true;
	out.atmosChemistry = ClassifyAtmosChemistry(params.atmosOxidizing);

	vector3d east, north, up;
	BuildLocalENU(posRotFrame, east, north, up);

	// Deterministic 3D seed offset away from noise origin symmetries
	const vector3d seedOff(
		(HashToUnitDouble(uint64_t(params.seed) * 3ULL + 1ULL) - 0.5) * 400.0,
		(HashToUnitDouble(uint64_t(params.seed) * 3ULL + 2ULL) - 0.5) * 400.0,
		(HashToUnitDouble(uint64_t(params.seed) * 3ULL + 3ULL) - 0.5) * 400.0);

	// Slowly drift planetary weather fronts with time while keeping short approaches coherent
	const double t = std::max(0.0, gameTime);
	const double driftAngle = t * 0.00018;
	const vector3d pUnit = RotateY(up, driftAngle);

	// Macro pressure systems & mesoscale storm fronts
	const double macroRaw = Fbm3(pUnit * 2.2 + seedOff, 3);
	const double frontRaw = Fbm3(pUnit * 6.5 + seedOff * 1.7 + vector3d(t * 0.00025, 0.0, -t * 0.00018), 3);
	const double macroField = Clamp(0.5 + 0.62 * macroRaw, 0.0, 1.0);
	const double frontField = Clamp(0.5 + 0.62 * frontRaw, 0.0, 1.0);

	// Latitude, orbital seasons, and regional climate biome
	const double latSin = Clamp(up.y, -1.0, 1.0);
	const double latRad = std::asin(latSin);
	const double absLat = std::abs(latRad);
	const double effectiveLat = std::abs(latRad - params.seasonSubsolarLatRad * 0.72);
	const double latGradientSpan = Clamp(38.0 / std::pow(std::max(params.surfacePressureAtm, 0.25), 0.38), 10.0, 52.0);
	const double surfaceLocalTempK = params.averageTempK + (0.36 - std::sin(Clamp(effectiveLat, 0.0, M_PI * 0.5)) * 0.92) * latGradientSpan;
	const double cloudCeiling = Clamp(params.planetRadius * 0.0015, 6500.0, 13500.0);
	out.localTempK = surfaceLocalTempK - params.lapseRateKPerM * std::min(altitudeM, cloudCeiling);

	if (std::abs(params.axialTiltRad) < 0.04) {
		out.season = SeasonPhase::NONE;
	} else {
		const double hemi = (latRad >= 0.0) ? 1.0 : -1.0;
		const double tiltSin = std::max(0.05, std::abs(std::sin(params.axialTiltRad)));
		const double localSolar = std::sin(params.seasonSubsolarLatRad) * hemi;
		const double localTrend = params.seasonSolarTrend * hemi;
		if (localSolar > 0.35 * tiltSin)
			out.season = SeasonPhase::SUMMER;
		else if (localSolar < -0.35 * tiltSin)
			out.season = SeasonPhase::WINTER;
		else if (localTrend >= 0.0)
			out.season = SeasonPhase::SPRING;
		else
			out.season = SeasonPhase::AUTUMN;
	}

	const bool isWet = params.volatileLiquid > 0.02;
	const bool isVolcanic = params.volcanicity >= 0.35;
	if (surfaceLocalTempK >= 345.0)
		out.climateZone = ClimateZone::SUPERHEATED;
	else if (!isWet && isVolcanic)
		out.climateZone = ClimateZone::VOLCANIC;
	else if (surfaceLocalTempK < 256.0 || absLat > DEG2RAD(72.0))
		out.climateZone = ClimateZone::POLAR;
	else if (surfaceLocalTempK < 276.0 || absLat > DEG2RAD(54.0))
		out.climateZone = ClimateZone::BOREAL;
	else if (!isWet || (params.volatileLiquid < 0.22 && effectiveLat > DEG2RAD(15.0) && effectiveLat < DEG2RAD(36.0)))
		out.climateZone = ClimateZone::ARID;
	else if (effectiveLat < DEG2RAD(24.0) && surfaceLocalTempK >= 292.0)
		out.climateZone = ClimateZone::TROPICAL;
	else
		out.climateZone = ClimateZone::TEMPERATE;

	// Seasonal ITCZ & mid-latitude storm-track forcing
	const double itczDist = (latRad - params.seasonSubsolarLatRad * 0.65) / 0.28;
	const double itczBelt = std::exp(-(itczDist * itczDist));
	const double midLatDist = (absLat - 0.84) / 0.26;
	const double midLatBelt = std::exp(-(midLatDist * midLatDist));
	const double winterBoost = (out.season == SeasonPhase::AUTUMN || out.season == SeasonPhase::WINTER) ? 1.0 : 0.45;
	const double subtropDist = (effectiveLat - 0.48) / 0.18;
	const double subtropDry = std::exp(-(subtropDist * subtropDist));
	const double climateCloudBias = isWet ? (0.10 * itczBelt + 0.07 * midLatBelt * winterBoost - 0.06 * subtropDry) : 0.0;
	const double climateStormBias = 0.07 * itczBelt + 0.06 * midLatBelt * winterBoost;

	// Tenuous atmospheres (< 0.04 atm) cannot sustain opaque clouds or convective storms;
	// deep-frozen subsurface oceans (< 210 K, e.g. Europa) do not drive surface evaporation.
	const double pressCloudScale = Smoothstep(0.04, 0.30, params.surfacePressureAtm);
	const double evapFactor = Smoothstep(210.0, 265.0, params.averageTempK);
	const double surfaceHydro = params.volatileLiquid * evapFactor;

	// Baseline planetary cloud coverage consistent with terrestrial cloud layer heuristic
	double baseCloud = 0.0;
	if (surfaceHydro > 0.01) {
		baseCloud = Clamp(0.34 + 0.34 * std::min(surfaceHydro, 1.0) + 0.12 * std::min(params.surfaceDensity, 1.5), 0.25, 0.78) * pressCloudScale;
	} else if (params.surfacePressureAtm > 0.08 && params.surfaceDensity > 0.12) {
		baseCloud = Clamp(0.14 + 0.22 * std::min(params.surfaceDensity, 2.0), 0.12, 0.56) * pressCloudScale;
	}
	const double macroCloud = Clamp((baseCloud * 0.72 + (macroField - 0.45) * 0.65 * pressCloudScale + (frontField - 0.50) * 0.35 * pressCloudScale + climateCloudBias * pressCloudScale), 0.0, 1.0);

	// Planetary atmospheric forcing (pressure, Coriolis rotation rate, thermal energy)
	const double pressFactor = Clamp(std::pow(std::max(params.surfacePressureAtm, 0.05), 0.26), 0.32, 1.65);
	const double rotHours = (std::abs(params.rotationPeriodSec) > 10.0) ? (std::abs(params.rotationPeriodSec) / 3600.0) : 24.0;
	const double coriolisFactor = Clamp(std::pow(24.0 / std::max(rotHours, 3.0), 0.22), 0.72, 1.45);
	const double thermalFactor = Clamp(0.75 + 0.25 * (params.averageTempK / 288.0), 0.65, 1.45);

	const double rawStorm = macroField * 0.58 + frontField * 0.42 + climateStormBias;
	const double stormDrive = Clamp(0.68 + 0.32 * pressFactor * thermalFactor, 0.60, 1.35);
	out.stormIntensity = Clamp((rawStorm - 0.56) * 2.80 * stormDrive, 0.0, 1.0) * pressCloudScale;

	// Dynamic multi-altitude cloud decks (lower cumulus/storm base lowers in storm fronts & humid fog pockets, upper cirrus rises)
	const double baseLowAlt = Clamp(params.planetRadius * 0.00052, 2200.0, 5000.0);
	const double baseHighAlt = Clamp(params.planetRadius * 0.00142, 7400.0, 12800.0);
	const double altWave = Fbm3(pUnit * 3.1 + seedOff * 1.3 + vector3d(0.0, t * 0.00030, -t * 0.00022), 2);
	const double dryLift = (out.climateZone == ClimateZone::ARID || !isWet) ? 0.22 : 0.0;
	const double stormDrop = 0.36 * out.stormIntensity + 0.16 * std::max(0.0, macroCloud - 0.45);
	const double fogDip = (isWet && out.localTempK < 292.0 && macroCloud > 0.55)
		? Clamp((-altWave - 0.10) * 0.65, 0.0, 0.58)
		: 0.0;
	out.lowerCloudAltM = Clamp(baseLowAlt * (1.0 + dryLift - stormDrop - fogDip + 0.16 * altWave), 120.0, baseHighAlt - 2000.0);
	out.upperCloudAltM = Clamp(baseHighAlt * (1.0 + 0.10 * out.stormIntensity + 0.10 * altWave), out.lowerCloudAltM + 2000.0, std::max(9500.0, params.atmRadius * 0.58));

	out.lowerCloudCover = Clamp(macroCloud * 0.85 + out.stormIntensity * 0.42 + (frontField - 0.5) * 0.22 * pressCloudScale, 0.0, 0.99) * Smoothstep(0.08, 0.22, params.surfacePressureAtm);
	const double cirrusNoise = Clamp(0.5 + 0.65 * Fbm3(pUnit * 3.6 + seedOff * 2.7 + vector3d(t * 0.00038, 0.0, 0.0), 2), 0.0, 1.0);
	out.upperCloudCover = Clamp((0.18 + 0.36 * cirrusNoise + 0.38 * out.stormIntensity + 0.18 * macroCloud) * pressCloudScale, 0.0, 0.92);
	out.cloudCover = Clamp(std::max(macroCloud, out.lowerCloudCover * 0.88 + out.upperCloudCover * 0.18), 0.0, 1.0);

	// Altitude profile (surface boundary layer uses true AGL when available)
	const double effectiveAgl = (params.aglM >= 0.0) ? params.aglM : altitudeM;
	const double relDensity = Clamp(out.densityKgM3 / std::max(params.surfaceDensity, 0.05), 0.0, 1.0);
	const double upperFade = std::pow(relDensity, 0.45);
	const double boundaryFactor = 0.68 + 0.32 * Smoothstep(0.0, 450.0, effectiveAgl);
	const double jetDist = (altitudeM - cloudCeiling * 0.95) / (cloudCeiling * 0.45);
	const double jetPeak = std::exp(-(jetDist * jetDist));
	const double tropoFactor = 1.0 - Smoothstep(cloudCeiling * 0.85, cloudCeiling * 1.45, altitudeM);

	// 3-cell zonal planetary circulation (equatorial easterlies, mid-latitude westerlies, weak polar)
	const double zonalBase = -std::cos(3.0 * latRad);

	const double uNoise = Fbm3(pUnit * 3.8 + seedOff * 2.3 + vector3d(t * 0.00020, 0.0, 0.0), 2);
	const double vNoise = Fbm3(pUnit * 3.8 + seedOff * 3.1 + vector3d(0.0, t * 0.00020, 4.7), 2);

	const double dirEast = zonalBase * (0.65 + 0.55 * jetPeak) + uNoise * (0.85 + 0.65 * out.stormIntensity);
	const double dirNorth = vNoise * (0.95 + 0.70 * out.stormIntensity);
	vector3d flowDir = east * dirEast + north * dirNorth;
	if (flowDir.LengthSqr() < 1e-10)
		flowDir = east;
	else
		flowDir = flowDir.Normalized();

	double steadySpeed = (4.5 + 11.0 * macroField + 20.0 * out.stormIntensity) * pressFactor * coriolisFactor;
	steadySpeed *= boundaryFactor * (1.0 + 0.35 * jetPeak) * upperFade;
	out.windSpeed = Clamp(steadySpeed, 0.0, 62.0);
	out.steadyWindVec = flowDir * out.windSpeed;

	// Distinct lower-tropospheric cloud drift vs fast high-altitude jetstream speed
	const double lowFogCalm = Smoothstep(120.0, 700.0, out.lowerCloudAltM) * 0.55 + 0.45;
	out.lowerCloudWindSpeed = Clamp((4.5 + 9.5 * macroField + 16.0 * out.stormIntensity) * pressFactor * coriolisFactor * lowFogCalm, 2.0, 55.0);
	const double rawJet = (28.0 + 38.0 * midLatBelt + 24.0 * out.stormIntensity + 14.0 * macroField) * pressFactor * coriolisFactor * thermalFactor;
	out.jetstreamWindSpeed = Clamp(std::max(rawJet, std::max(out.lowerCloudWindSpeed * 2.2, 24.0)), 24.0, 185.0);

	// Meteorological "blowing FROM" azimuth [0, 360)
	if (out.windSpeed > 0.05) {
		const vector3d fromVec = -out.steadyWindVec;
		double deg = RAD2DEG(std::atan2(fromVec.Dot(east), fromVec.Dot(north)));
		if (deg < 0.0)
			deg += 360.0;
		if (deg >= 360.0)
			deg -= 360.0;
		out.windHeadingDeg = deg;
	} else {
		out.windHeadingDeg = 0.0;
	}

	// Mechanical + convective turbulence
	const double boundaryTurbBoost = 1.0 + 0.25 * (1.0 - Smoothstep(0.0, 1200.0, effectiveAgl));
	out.turbulence = Clamp((0.10 + 0.44 * out.stormIntensity + 0.24 * (out.windSpeed / 30.0) + 0.18 * std::max(0.0, frontField - 0.35)) * boundaryTurbBoost * upperFade, 0.0, 1.0);

	// Time-varying tangential gusts
	const double gEast = 0.65 * noise(pUnit * 18.0 + seedOff * 0.5 + vector3d(t * 0.14, 0.0, 0.0)) +
		0.35 * noise(pUnit * 37.0 + seedOff * 0.9 + vector3d(0.0, t * 0.38, 9.2));
	const double gNorth = 0.65 * noise(pUnit * 18.0 + seedOff * 0.7 + vector3d(0.0, 5.1, t * 0.14)) +
		0.35 * noise(pUnit * 37.0 + seedOff * 1.1 + vector3d(t * 0.38, 0.0, -4.4));

	const double gustMagScale = (2.0 + 18.0 * out.stormIntensity + 0.32 * out.windSpeed) * out.turbulence * upperFade;
	const vector3d gustVec = (east * gEast + north * gNorth) * gustMagScale;
	out.gustSpeed = Clamp(gustVec.Length(), 0.0, 28.0);

	// Vertical thermals and storm drafts, tapering smoothly to zero near pad surface
	const double groundTaper = Smoothstep(20.0, 150.0, effectiveAgl);
	const double draftNoise = 0.65 * noise(pUnit * 14.0 + seedOff * 0.4 + vector3d(0.0, t * 0.18, 3.1)) +
		0.35 * noise(pUnit * 29.0 + seedOff * 0.8 + vector3d(t * 0.35, 1.7, 0.0));
	const double maxDraft = (1.5 + 7.5 * out.stormIntensity + 2.0 * thermalFactor) * out.turbulence * groundTaper * tropoFactor * upperFade;
	out.verticalDraft = Clamp(draftNoise * maxDraft, -9.0, 9.0);

	out.windVec = out.steadyWindVec + gustVec + up * out.verticalDraft;
	out.totalWindSpeed = out.windVec.Length();

	// Low-altitude & frontal wind shear metric
	const double shearBoundary = (out.windSpeed * (1.0 - Smoothstep(0.0, 900.0, effectiveAgl))) / 24.0;
	const double shearStorm = out.stormIntensity * 0.45 + std::abs(out.verticalDraft) / 14.0 + out.gustSpeed / 26.0;
	out.windShear = Clamp((shearBoundary * 0.45 + shearStorm * 0.65) * upperFade, 0.0, 1.0);

	// Precipitation & lightning
	if (isWet) {
		out.precipIntensity = Clamp((out.cloudCover - 0.48) * 1.4 + out.stormIntensity * 0.72, 0.0, 1.0) * tropoFactor * upperFade;
	} else if (isVolcanic) {
		const double ashFade = 1.0 - Smoothstep(4500.0, 9000.0, altitudeM);
		out.precipIntensity = Clamp((out.stormIntensity * 0.75 + (out.windSpeed / 40.0) * 0.35) * params.volcanicity, 0.0, 1.0) * ashFade * upperFade;
	} else {
		const double dustFade = 1.0 - Smoothstep(3200.0, 6500.0, altitudeM);
		out.precipIntensity = Clamp(out.stormIntensity * 0.85 + std::max(0.0, (out.windSpeed - 12.0) / 28.0) * 0.55, 0.0, 1.0) * dustFade * upperFade;
	}

	if (out.precipIntensity <= 0.06) {
		out.precipType = PrecipitationType::NONE;
	} else if (isWet) {
		out.precipType = (out.localTempK < 273.15) ? PrecipitationType::SNOW : PrecipitationType::RAIN;
	} else if (isVolcanic) {
		out.precipType = PrecipitationType::ASH;
	} else {
		out.precipType = PrecipitationType::DUST;
	}

	// Gate lightning strictly to thick convective storm cells rather than thin scattered clouds
	if (isWet) {
		if (out.stormIntensity > 0.48 && out.lowerCloudCover >= 0.62) {
			out.lightningActivity = Clamp((out.stormIntensity - 0.48) / 0.52, 0.0, 1.0) * Smoothstep(0.62, 0.86, out.lowerCloudCover) * upperFade;
		} else {
			out.lightningActivity = 0.0;
		}
	} else if (isVolcanic) {
		if (out.stormIntensity > 0.45 && out.precipIntensity >= 0.30) {
			out.lightningActivity = Clamp((out.stormIntensity - 0.45) / 0.55, 0.0, 1.0) * upperFade;
		} else {
			out.lightningActivity = 0.0;
		}
	} else if (out.stormIntensity > 0.65) {
		out.lightningActivity = Clamp((out.stormIntensity - 0.65) / 0.35, 0.0, 1.0) * upperFade;
	} else {
		out.lightningActivity = 0.0;
	}

	// Condition classification
	if (out.precipType == PrecipitationType::DUST && out.precipIntensity >= 0.25) {
		out.condition = WeatherCondition::DUST_STORM;
	} else if (out.precipType == PrecipitationType::SNOW && (out.stormIntensity >= 0.35 || out.windSpeed >= 18.0)) {
		out.condition = WeatherCondition::SNOW_STORM;
	} else if (out.stormIntensity >= 0.72) {
		out.condition = WeatherCondition::SEVERE_STORM;
	} else if (out.stormIntensity >= 0.42 || (out.precipType == PrecipitationType::ASH && out.precipIntensity >= 0.25)) {
		out.condition = WeatherCondition::STORM;
	} else if (out.precipType == PrecipitationType::RAIN && out.precipIntensity >= 0.15) {
		out.condition = WeatherCondition::RAIN;
	} else if (out.windSpeed >= 17.0) {
		out.condition = WeatherCondition::WINDY;
	} else if (out.cloudCover >= 0.48 || out.lowerCloudCover >= 0.42) {
		out.condition = WeatherCondition::OVERCAST;
	} else if (out.windSpeed >= 8.0) {
		out.condition = WeatherCondition::BREEZY;
	} else {
		out.condition = WeatherCondition::CLEAR;
	}

	if (out.hasAtmosphere && s_debugOverride.enabled) {
		double storm = 0.0;
		double lowerCloud = 0.1;
		double upperCloud = 0.15;
		double cloudCover = 0.12;
		double wind = 3.0;
		double gust = 1.0;
		double turb = 0.08;
		double precip = 0.0;
		PrecipitationType precipType = PrecipitationType::NONE;
		double lightning = 0.0;

		switch (s_debugOverride.condition) {
		case WeatherCondition::CLEAR:
			storm = 0.0; lowerCloud = 0.08; upperCloud = 0.14; cloudCover = 0.12;
			wind = 3.0; gust = 1.0; turb = 0.08;
			precip = 0.0; precipType = PrecipitationType::NONE; lightning = 0.0;
			break;
		case WeatherCondition::BREEZY:
			storm = 0.05; lowerCloud = 0.22; upperCloud = 0.28; cloudCover = 0.26;
			wind = 10.5; gust = 3.5; turb = 0.22;
			precip = 0.0; precipType = PrecipitationType::NONE; lightning = 0.0;
			break;
		case WeatherCondition::WINDY:
			storm = 0.18; lowerCloud = 0.38; upperCloud = 0.45; cloudCover = 0.42;
			wind = 22.0; gust = 8.5; turb = 0.45;
			precip = 0.0; precipType = PrecipitationType::NONE; lightning = 0.0;
			break;
		case WeatherCondition::OVERCAST:
			storm = 0.15; lowerCloud = 0.84; upperCloud = 0.72; cloudCover = 0.88;
			wind = 8.5; gust = 2.5; turb = 0.20;
			precip = 0.0; precipType = PrecipitationType::NONE; lightning = 0.0;
			break;
		case WeatherCondition::RAIN:
			storm = 0.32; lowerCloud = 0.82; upperCloud = 0.68; cloudCover = 0.86;
			wind = 13.0; gust = 5.0; turb = 0.36;
			precip = 0.62; precipType = PrecipitationType::RAIN; lightning = 0.08;
			break;
		case WeatherCondition::STORM:
			storm = 0.62; lowerCloud = 0.92; upperCloud = 0.82; cloudCover = 0.95;
			wind = 22.0; gust = 11.0; turb = 0.68;
			precip = 0.80; precipType = (isVolcanic && !isWet) ? PrecipitationType::ASH : PrecipitationType::RAIN;
			lightning = 0.60;
			break;
		case WeatherCondition::SEVERE_STORM:
			storm = 0.94; lowerCloud = 0.98; upperCloud = 0.90; cloudCover = 0.99;
			wind = 32.0; gust = 18.0; turb = 0.92;
			precip = 0.96; precipType = (isVolcanic && !isWet) ? PrecipitationType::ASH : PrecipitationType::RAIN;
			lightning = 0.95;
			break;
		case WeatherCondition::DUST_STORM:
			storm = 0.74; lowerCloud = 0.68; upperCloud = 0.55; cloudCover = 0.74;
			wind = 28.0; gust = 15.0; turb = 0.78;
			precip = 0.88; precipType = PrecipitationType::DUST; lightning = 0.45;
			break;
		case WeatherCondition::SNOW_STORM:
			storm = 0.72; lowerCloud = 0.92; upperCloud = 0.80; cloudCover = 0.94;
			wind = 24.0; gust = 12.0; turb = 0.72;
			precip = 0.90; precipType = PrecipitationType::SNOW; lightning = 0.30;
			break;
		}

		if (s_debugOverride.overrideClouds) {
			cloudCover = Clamp(double(s_debugOverride.cloudCover), 0.0, 1.0);
			lowerCloud = cloudCover;
			upperCloud = Clamp(cloudCover * 0.85, 0.05, 0.95);
		}
		if (s_debugOverride.overrideWind) {
			wind = Clamp(double(s_debugOverride.windSpeed), 0.0, 62.0);
			gust = Clamp(wind * 0.45, 0.0, 28.0);
			turb = Clamp(0.10 + wind / 45.0, 0.0, 1.0);
		}
		if (s_debugOverride.overridePrecip) {
			precipType = s_debugOverride.precipType;
			if (precipType == PrecipitationType::NONE)
				precip = 0.0;
			else if (s_debugOverride.overridePrecipIntensity)
				precip = Clamp(double(s_debugOverride.precipIntensity), 0.05, 1.0);
			else
				precip = std::max(precip, 0.78);
		}
		if (s_debugOverride.overrideLightning) {
			lightning = Clamp(double(s_debugOverride.lightningActivity), 0.0, 1.0);
		}

		out.stormIntensity = storm;
		out.lowerCloudCover = lowerCloud;
		out.upperCloudCover = upperCloud;
		out.cloudCover = cloudCover;

		const double ovStormDrop = 0.36 * out.stormIntensity + 0.16 * std::max(0.0, cloudCover - 0.45);
		out.lowerCloudAltM = Clamp(baseLowAlt * (1.0 + dryLift - ovStormDrop + 0.16 * altWave), 120.0, baseHighAlt - 2000.0);
		out.upperCloudAltM = Clamp(baseHighAlt * (1.0 + 0.10 * out.stormIntensity + 0.10 * altWave), out.lowerCloudAltM + 2000.0, std::max(9500.0, params.atmRadius * 0.58));

		if (s_debugOverride.overrideLowerCloudAlt) {
			out.lowerCloudAltM = Clamp(double(s_debugOverride.lowerCloudAltM), 30.0, 8000.0);
		}
		if (s_debugOverride.overrideUpperCloudAlt) {
			out.upperCloudAltM = Clamp(double(s_debugOverride.upperCloudAltM), out.lowerCloudAltM + 600.0, std::max(20000.0, params.atmRadius * 0.80));
		} else {
			out.upperCloudAltM = std::max(out.upperCloudAltM, out.lowerCloudAltM + 600.0);
		}

		const double defLowCloudWind = Clamp(wind * 1.15, 2.0, 65.0);
		out.lowerCloudWindSpeed = s_debugOverride.overrideLowerCloudWind
			? Clamp(double(s_debugOverride.lowerCloudWindSpeed), 0.0, 150.0)
			: defLowCloudWind;
		const double defJetWind = Clamp(std::max(out.lowerCloudWindSpeed * 2.8, 55.0 + 45.0 * storm), 24.0, 185.0);
		out.jetstreamWindSpeed = s_debugOverride.overrideJetstreamWind
			? Clamp(double(s_debugOverride.jetstreamWindSpeed), 0.0, 260.0)
			: defJetWind;

		out.windSpeed = Clamp(wind * boundaryFactor * upperFade, 0.0, 62.0);
		out.steadyWindVec = flowDir * out.windSpeed;
		out.gustSpeed = Clamp(gust * upperFade, 0.0, 28.0);
		out.turbulence = Clamp(turb * upperFade, 0.0, 1.0);
		out.verticalDraft = Clamp(draftNoise * (1.5 + 7.5 * out.stormIntensity) * out.turbulence * groundTaper * tropoFactor * upperFade, -9.0, 9.0);
		const vector3d ovGustDir = (gustVec.LengthSqr() > 1e-8) ? gustVec.Normalized() : flowDir;
		out.windVec = out.steadyWindVec + ovGustDir * out.gustSpeed + up * out.verticalDraft;
		out.totalWindSpeed = out.windVec.Length();
		out.windShear = Clamp((out.windSpeed / 36.0) * 0.45 + (out.stormIntensity * 0.45 + out.gustSpeed / 26.0) * 0.65, 0.0, 1.0) * upperFade;

		out.precipIntensity = Clamp(precip * tropoFactor * upperFade, 0.0, 1.0);
		out.precipType = (out.precipIntensity > 0.05) ? precipType : PrecipitationType::NONE;
		out.lightningActivity = Clamp(lightning * upperFade, 0.0, 1.0);
		out.condition = s_debugOverride.condition;
	}

	return out;
}

namespace {

	LightningFlash SampleLightningFlashScaled(uint32_t planetSeed, double gameTime, double lightningActivity, double occurRateScale)
	{
		LightningFlash flash;
		const double act = Clamp(lightningActivity, 0.0, 1.0);
		if (act <= 0.05)
			return flash;

		const double t = std::max(0.0, gameTime);
		constexpr double slotPeriod = 10.0;
		const uint64_t slotIdx = static_cast<uint64_t>(std::floor(t / slotPeriod));
		const double slotPhase = t - double(slotIdx) * slotPeriod;

		const uint64_t baseKey = (uint64_t(planetSeed) << 32) ^ (slotIdx * 0x9e3779b97f4a7c15ULL);
		const double pOccur = HashToUnitDouble(baseKey + 1ULL);
		const double legacyPeriod = 26.0 - 16.0 * act; // 25.2 s in moderate storm down to 10.0 s in severe storm
		const double occurProb = Clamp((slotPeriod / legacyPeriod) * (0.28 + 0.52 * act) * occurRateScale, 0.0, 0.95);
		if (pOccur > occurProb)
			return flash;

		const double rOffset = HashToUnitDouble(baseKey + 2ULL);
		const double boltVar = 0.85 + 0.32 * HashToUnitDouble(baseKey + 13ULL);
		const double heavyProb = Clamp((act - 0.40) / 0.45, 0.0, 1.0) * 0.82;
		const bool isHeavy = HashToUnitDouble(baseKey + 6ULL) < heavyProb;

		if (!isHeavy) {
			flash.strikeType = LightningStrikeType::STANDARD_DOWNWARD;
			const double duration = 0.58;
			const double triggerOffset = 0.4 + rOffset * std::max(0.1, slotPeriod - duration - 0.6);
			const double localT = slotPhase - triggerOffset;
			if (localT < 0.0 || localT >= duration)
				return flash;

			const double smoothAttack = Smoothstep(0.0, 0.045, localT);
			const double pulse1 = std::exp(-std::pow((localT - 0.075) / 0.055, 2.0));
			const double pulse2 = 0.55 * std::exp(-std::pow((localT - 0.19) / 0.065, 2.0));
			const double tailDecay = 1.0 - Smoothstep(duration - 0.20, duration, localT);
			const double afterglow = 0.36 * std::exp(-std::max(0.0, localT - 0.08) * 5.2) * tailDecay;
			const double envelope = smoothAttack * tailDecay * std::max(std::min(1.0, pulse1 + pulse2 * 0.85), afterglow);

			flash.leaderProgress = 1.0f;
			flash.leaderIntensity = 0.0f;
			flash.restrikeCount = 1;
			flash.cloudVioletTint = 0.12f;
			flash.strokeIntensity = float(Clamp(envelope * (0.55 + 0.38 * act), 0.0, 1.0));
			flash.cloudFlashIntensity = float(Clamp(envelope * (0.48 + 0.38 * act), 0.0, 1.0));
			flash.residualIntensity = float(Clamp(0.18 * afterglow * smoothAttack, 0.0, 1.0));
			if (localT >= 0.04) {
				const double fbT = localT - 0.04;
				const double fbProg = Clamp(fbT / (duration - 0.04), 0.0, 1.0);
				const double fbInt = Smoothstep(0.0, 0.04, fbT) * std::exp(-fbT * 4.2) * tailDecay * 0.62;
				flash.fireballProgress = float(fbProg);
				flash.fireballIntensity = float(Clamp(fbInt, 0.0, 1.0));
			}
			flash.intensity = float(Clamp(std::max(double(flash.strokeIntensity), double(flash.cloudFlashIntensity) * 0.85), 0.0, 1.0));
			flash.durationSec = float(duration);
			flash.restrikeGapSec = 0.0f;
			flash.peakStrength = float(Clamp((0.55 + 0.38 * act) * boltVar, 0.40, 1.05));
		} else {
			flash.strikeType = (HashToUnitDouble(baseKey + 7ULL) < 0.48)
				? LightningStrikeType::HEAVY_UPWARD_SPRITE
				: LightningStrikeType::HEAVY_DOWNWARD_SUPERBOLT;

			const int numFlashes = (HashToUnitDouble(baseKey + 8ULL) < 0.50) ? 2 : 3;
			const double preShockDur = 0.42 + 0.14 * HashToUnitDouble(baseKey + 9ULL);
			const double leaderDur = 0.38 + 0.14 * HashToUnitDouble(baseKey + 10ULL);
			const double mainStart = preShockDur + leaderDur;
			const double restrikeGap = 0.28 + 0.07 * HashToUnitDouble(baseKey + 11ULL);
			const double lastFlashT = mainStart + double(numFlashes - 1) * restrikeGap;
			const double fadeDur = 0.56 + 0.14 * HashToUnitDouble(baseKey + 12ULL);
			const double duration = lastFlashT + fadeDur;

			const double triggerOffset = 0.4 + rOffset * std::max(0.1, slotPeriod - duration - 0.6);
			const double localT = slotPhase - triggerOffset;
			if (localT < 0.0 || localT >= duration)
				return flash;

			const double globalAttack = Smoothstep(0.0, 0.065, localT);
			const double globalTail = 1.0 - Smoothstep(duration - 0.24, duration, localT);

			// Phase 1: Internal cloud pre-shocks (violet shock -> bright white-blue shock)
			const double pre1 = 0.65 * std::exp(-std::pow((localT - preShockDur * 0.26) / (preShockDur * 0.15), 2.0));
			const double pre2 = 0.94 * std::exp(-std::pow((localT - preShockDur * 0.68) / (preShockDur * 0.18), 2.0));

			// Phase 2: Progressive branching violet leader / sprite growth
			const double u = Clamp((localT - preShockDur) / leaderDur, 0.0, 1.0);
			const double leaderProg = (localT < preShockDur) ? 0.0 : (localT >= mainStart ? 1.0 : std::pow(u, 1.25));
			double leaderInt = 0.0;
			if (localT >= preShockDur && localT < mainStart) {
				leaderInt = Smoothstep(0.0, 0.12, u) * (0.55 + 0.45 * u);
			} else if (localT >= mainStart) {
				leaderInt = std::exp(-(localT - mainStart) / 0.10) * globalTail;
			}
			const double cloudLeader = Smoothstep(preShockDur - 0.05, preShockDur + 0.08, localT) *
				(1.0 - Smoothstep(mainStart, mainStart + 0.18, localT)) * (0.60 + 0.28 * leaderProg);

			// Phase 3 & 4: Major return stroke + 2 or 3 restrikes
			const double s0 = 1.00 * std::exp(-std::pow((localT - (mainStart + 0.035)) / 0.082, 2.0));
			const double s1 = 0.88 * std::exp(-std::pow((localT - (mainStart + restrikeGap)) / 0.058, 2.0));
			const double s2 = (numFlashes >= 3)
				? (0.74 * std::exp(-std::pow((localT - (mainStart + 2.0 * restrikeGap)) / 0.052, 2.0)))
				: 0.0;
			const double strokeGate = Smoothstep(mainStart - 0.025, mainStart + 0.012, localT) * globalTail;
			const double strokeInt = Clamp(std::max({ s0, s1, s2 }) * strokeGate, 0.0, 1.0);

			// Residual superheated plasma filament (between restrikes & cooling fadeout)
			const double postMain = Smoothstep(mainStart, mainStart + 0.04, localT);
			const double residualInt = Clamp(0.46 * std::exp(-std::max(0.0, localT - lastFlashT) * 3.6) * postMain * globalTail, 0.0, 0.55);

			// Combined cloud glow & violet tint
			const double cloudBase = std::max({ pre1, pre2, cloudLeader, 0.16 * (1.0 - Smoothstep(mainStart, mainStart + 0.25, localT)) });
			const double cloudStroke = Clamp(strokeInt * 1.05 + residualInt * 0.42, 0.0, 1.0);
			const double cloudInt = Clamp(std::max(cloudBase, cloudStroke) * globalAttack * globalTail, 0.0, 1.0);

			const double violetPre = (pre1 > 0.01) ? (pre1 / (pre1 + pre2 + 0.05)) * 0.90 : 0.0;
			const double violetLead = 0.78 * Smoothstep(preShockDur - 0.05, preShockDur + 0.05, localT) *
				(1.0 - Smoothstep(mainStart - 0.02, mainStart + 0.14, localT));
			const double violetStroke = ((flash.strikeType == LightningStrikeType::HEAVY_UPWARD_SPRITE) ? 0.35 : 0.18) * strokeInt;
			const double violetTint = Clamp(std::max({ violetPre, violetLead, violetStroke }), 0.0, 1.0);

			const double rawInt = std::max({ cloudInt * 0.92, strokeInt, leaderInt * 0.35, residualInt * 0.28 });

			flash.leaderProgress = float(leaderProg);
			flash.leaderIntensity = float(Clamp(leaderInt, 0.0, 1.0));
			flash.strokeIntensity = float(strokeInt);
			flash.residualIntensity = float(residualInt);
			if (localT >= mainStart) {
				const double fbT = localT - mainStart;
				const double fbDur = std::max(0.45, std::min(duration - mainStart, 1.05));
				const double fbProg = Clamp(fbT / fbDur, 0.0, 1.0);
				const double fbInt = Smoothstep(0.0, 0.055, fbT) * (std::exp(-fbT * 2.15) + 0.28 * strokeInt) * globalTail;
				flash.fireballProgress = float(fbProg);
				flash.fireballIntensity = float(Clamp(fbInt, 0.0, 1.0));
			}
			flash.cloudFlashIntensity = float(cloudInt);
			flash.cloudVioletTint = float(violetTint);
			flash.intensity = float(Clamp(rawInt * (0.72 + 0.28 * act), 0.0, 1.0));
			flash.durationSec = float(duration);
			flash.restrikeCount = uint8_t(numFlashes);
			flash.restrikeGapSec = float(restrikeGap);
			const double typeBoost = (flash.strikeType == LightningStrikeType::HEAVY_DOWNWARD_SUPERBOLT) ? 1.25 : 1.05;
			flash.peakStrength = float(Clamp((0.82 + 0.28 * act) * typeBoost * boltVar, 0.85, 1.60));
		}

		flash.distanceM = float(950.0 + 3550.0 * HashToUnitDouble(baseKey + 3ULL));
		flash.azimuthRad = float(HashToUnitDouble(baseKey + 4ULL) * 2.0 * M_PI);
		flash.boltSeed = static_cast<uint32_t>(SplitMix64(baseKey + 5ULL)) | 1u;
		flash.triggeredThisWindow = true;
		return flash;
	}

} // namespace

LightningFlash WeatherSystem::SampleLightningFlash(uint32_t planetSeed, double gameTime, double lightningActivity)
{
	return SampleLightningFlashScaled(planetSeed, gameTime, lightningActivity, 1.0);
}

std::vector<WorldLightningStrike> WeatherSystem::SampleWorldLightningFromParams(
	const WeatherPlanetParams &surfaceParams, const vector3d &posRotFrame, double gameTime)
{
	std::vector<WorldLightningStrike> strikes;
	if (!surfaceParams.hasAtmosphere || surfaceParams.planetRadius <= 1000.0 || surfaceParams.atmRadius <= 1.0)
		return strikes;

	const double planetRadM = surfaceParams.planetRadius;
	vector3d queryDir = posRotFrame.NormalizedSafe();
	if (queryDir.LengthSqr() < 1e-12)
		queryDir = vector3d(0.0, 1.0, 0.0);
	const vector3d surfPos = queryDir * planetRadM;

	const double cellSize = std::min(12000.0, planetRadM * 0.25);
	const double maxRangeM = cellSize * (13000.0 / 12000.0);
	const double fadeStartM = cellSize * (10500.0 / 12000.0);
	const double maxOffsetM = cellSize * (3500.0 / 12000.0);

	const int64_t bx = static_cast<int64_t>(std::floor(surfPos.x / cellSize));
	const int64_t by = static_cast<int64_t>(std::floor(surfPos.y / cellSize));
	const int64_t bz = static_cast<int64_t>(std::floor(surfPos.z / cellSize));

	const double t = std::max(0.0, gameTime);
	constexpr double slotPeriod = 10.0;
	constexpr double kWorldCellRateScale = 0.30;
	const uint64_t slotIdx = static_cast<uint64_t>(std::floor(t / slotPeriod));
	const double slotPhase = t - double(slotIdx) * slotPeriod;

	WeatherPlanetParams p = surfaceParams;
	p.pressureAtAlt = p.surfacePressureAtm;
	p.densityAtAlt = p.surfaceDensity;
	p.aglM = 0.0;

	for (int dx = -1; dx <= 1; ++dx) {
		for (int dy = -1; dy <= 1; ++dy) {
			for (int dz = -1; dz <= 1; ++dz) {
				const int64_t ix = bx + dx;
				const int64_t iy = by + dy;
				const int64_t iz = bz + dz;

				const vector3d vc(
					(double(ix) + 0.5) * cellSize,
					(double(iy) + 0.5) * cellSize,
					(double(iz) + 0.5) * cellSize);
				const double vcLen = vc.Length();
				if (vcLen < 1.0 || std::abs(vcLen - planetRadM) > cellSize * 0.55)
					continue;

				uint64_t cellMix = SplitMix64(uint64_t(surfaceParams.seed) ^ 0x517cc1b727220a95ULL);
				cellMix = SplitMix64(cellMix ^ uint64_t(ix));
				cellMix = SplitMix64(cellMix ^ uint64_t(iy));
				cellMix = SplitMix64(cellMix ^ uint64_t(iz));
				const uint32_t cellSeed = static_cast<uint32_t>(cellMix) | 1u;

				const uint64_t baseKey = (uint64_t(cellSeed) << 32) ^ (slotIdx * 0x9e3779b97f4a7c15ULL);
				if (HashToUnitDouble(baseKey + 1ULL) > 0.30)
					continue;

				const uint32_t boltSeed = static_cast<uint32_t>(SplitMix64(baseKey + 5ULL)) | 1u;
				uint32_t offRng = boltSeed ^ 0xA53C9E1Du;
				auto nextUnit = [&]() -> double {
					offRng = offRng * 1664525u + 1013904223u;
					return double(offRng >> 8) * (1.0 / 16777216.0);
				};
				const double offAng = nextUnit() * 2.0 * M_PI;
				const double offRad = (0.15 + 0.85 * nextUnit()) * maxOffsetM;

				const vector3d cellDir = vc / vcLen;
				vector3d cellEast, cellNorth, cellUp;
				BuildLocalENU(cellDir, cellEast, cellNorth, cellUp);
				const vector3d offset = (cellEast * std::cos(offAng) + cellNorth * std::sin(offAng)) * offRad;
				const vector3d strikeDir = (cellDir * planetRadM + offset).NormalizedSafe();

				const double distFromRefM = (strikeDir - queryDir).Length() * planetRadM;
				if (distFromRefM > maxRangeM)
					continue;

				const double rOffset = HashToUnitDouble(baseKey + 2ULL);
				const double minStart = 0.4 + rOffset * std::max(0.1, slotPeriod - 3.0 - 0.6);
				const double maxEnd = 0.4 + rOffset * std::max(0.1, slotPeriod - 0.58 - 0.6) + 3.0;
				if (slotPhase < minStart || slotPhase > maxEnd)
					continue;

				const WeatherState cellWeather = SampleFromParams(p, strikeDir * planetRadM, gameTime);
				if (!cellWeather.hasAtmosphere || cellWeather.lightningActivity <= 0.05)
					continue;

				LightningFlash flash = SampleLightningFlashScaled(cellSeed, gameTime, cellWeather.lightningActivity, kWorldCellRateScale);
				if (!flash.triggeredThisWindow)
					continue;
				if (flash.intensity <= 0.015f && flash.cloudFlashIntensity <= 0.015f &&
					flash.residualIntensity <= 0.015f && flash.fireballIntensity <= 0.015f)
					continue;

				const float distFade = float(1.0 - Smoothstep(fadeStartM, maxRangeM, distFromRefM));
				if (distFade <= 0.01f)
					continue;

				flash.distanceM = float(distFromRefM);
				WorldLightningStrike strike;
				strike.flash = flash;
				strike.strikeDir = strikeDir;
				strike.distanceFromRefM = distFromRefM;
				strike.lowerCloudAltM = cellWeather.lowerCloudAltM;
				strike.upperCloudAltM = cellWeather.upperCloudAltM;
				strike.lowerCloudCover = cellWeather.lowerCloudCover;
				strike.precipType = cellWeather.precipType;
				strike.distFade = distFade;
				strikes.push_back(strike);
			}
		}
	}

	return strikes;
}

std::vector<WorldLightningStrike> WeatherSystem::SampleWorldLightning(
	const SystemBody *sbody, const vector3d &posRotFrame, double gameTime)
{
	if (!sbody || !sbody->HasAtmosphere())
		return {};

	const WeatherPlanetParams params = MakeParamsFromSystemBody(sbody, 0.0, gameTime, 0.0);
	return SampleWorldLightningFromParams(params, posRotFrame, gameTime);
}

AtmosChemistry WeatherSystem::ClassifyAtmosChemistry(double atmosOxidizing)
{
	if (atmosOxidizing > 0.95)
		return AtmosChemistry::O2_N2;
	if (atmosOxidizing > 0.70)
		return AtmosChemistry::CO2;
	if (atmosOxidizing > 0.65)
		return AtmosChemistry::CO;
	if (atmosOxidizing > 0.55)
		return AtmosChemistry::CH4_METHANE;
	if (atmosOxidizing > 0.30)
		return AtmosChemistry::H2;
	if (atmosOxidizing > 0.20)
		return AtmosChemistry::HE;
	if (atmosOxidizing > 0.15)
		return AtmosChemistry::AR;
	if (atmosOxidizing > 0.10)
		return AtmosChemistry::SO2_SULFUR;
	return AtmosChemistry::N2;
}

LightningPalette WeatherSystem::ComputeLightningPalette(double atmosOxidizing, double surfaceDensityKgM3,
	double surfacePressureAtm, double averageTempK, double volcanicity, PrecipitationType precipType)
{
	LightningPalette p;
	const AtmosChemistry chem = ClassifyAtmosChemistry(atmosOxidizing);

	switch (chem) {
	case AtmosChemistry::O2_N2:
		p.boltCoreRgb = vector3f(245.0f, 250.0f, 255.0f);
		p.boltMidRgb = vector3f(135.0f, 192.0f, 255.0f);
		p.boltOuterRgb = vector3f(72.0f, 112.0f, 230.0f);
		p.leaderCoreRgb = vector3f(230.0f, 194.0f, 255.0f);
		p.leaderMidRgb = vector3f(160.0f, 88.0f, 255.0f);
		p.leaderOuterRgb = vector3f(106.0f, 38.0f, 255.0f);
		p.cloudMainRgb = vector3f(0.76f, 0.88f, 1.00f);
		p.cloudPreRgb = vector3f(0.74f, 0.46f, 1.00f);
		break;
	case AtmosChemistry::CO2:
		// Golden-peach / warm amber-white bolts + rose-magenta CO2+ leaders
		p.boltCoreRgb = vector3f(255.0f, 244.0f, 224.0f);
		p.boltMidRgb = vector3f(255.0f, 188.0f, 112.0f);
		p.boltOuterRgb = vector3f(235.0f, 118.0f, 64.0f);
		p.leaderCoreRgb = vector3f(255.0f, 205.0f, 230.0f);
		p.leaderMidRgb = vector3f(235.0f, 108.0f, 170.0f);
		p.leaderOuterRgb = vector3f(185.0f, 48.0f, 130.0f);
		p.cloudMainRgb = vector3f(1.00f, 0.78f, 0.56f);
		p.cloudPreRgb = vector3f(0.95f, 0.52f, 0.76f);
		break;
	case AtmosChemistry::CO:
		// Icy turquoise-cyan bolts + cerulean-violet leaders
		p.boltCoreRgb = vector3f(230.0f, 255.0f, 255.0f);
		p.boltMidRgb = vector3f(92.0f, 232.0f, 245.0f);
		p.boltOuterRgb = vector3f(42.0f, 160.0f, 225.0f);
		p.leaderCoreRgb = vector3f(200.0f, 230.0f, 255.0f);
		p.leaderMidRgb = vector3f(95.0f, 155.0f, 255.0f);
		p.leaderOuterRgb = vector3f(72.0f, 82.0f, 235.0f);
		p.cloudMainRgb = vector3f(0.48f, 0.92f, 1.00f);
		p.cloudPreRgb = vector3f(0.52f, 0.68f, 1.00f);
		break;
	case AtmosChemistry::CH4_METHANE: {
		// C2 Swan-band emerald-teal/cyan bolts + turquoise-violet leaders
		p.boltCoreRgb = vector3f(225.0f, 255.0f, 246.0f);
		p.boltMidRgb = vector3f(68.0f, 242.0f, 198.0f);
		p.boltOuterRgb = vector3f(24.0f, 180.0f, 145.0f);
		p.leaderCoreRgb = vector3f(192.0f, 248.0f, 255.0f);
		p.leaderMidRgb = vector3f(88.0f, 210.0f, 230.0f);
		p.leaderOuterRgb = vector3f(82.0f, 110.0f, 235.0f);
		p.cloudMainRgb = vector3f(0.38f, 0.96f, 0.80f);
		p.cloudPreRgb = vector3f(0.45f, 0.72f, 1.00f);

		const double denseFactor = Smoothstep(0.65, 2.2, std::max(surfaceDensityKgM3, surfacePressureAtm));
		const double warmBoost = 0.65 + 0.35 * Smoothstep(110.0, 260.0, averageTempK) +
			0.25 * Smoothstep(0.15, 0.65, volcanicity);
		p.fireballStrength = float(Clamp(denseFactor * warmBoost, 0.0, 1.0));
		break;
	}
	case AtmosChemistry::H2:
		// Balmer-series electric magenta / hot pink-rose
		p.boltCoreRgb = vector3f(255.0f, 228.0f, 248.0f);
		p.boltMidRgb = vector3f(255.0f, 96.0f, 198.0f);
		p.boltOuterRgb = vector3f(215.0f, 38.0f, 165.0f);
		p.leaderCoreRgb = vector3f(255.0f, 198.0f, 245.0f);
		p.leaderMidRgb = vector3f(240.0f, 75.0f, 215.0f);
		p.leaderOuterRgb = vector3f(165.0f, 30.0f, 200.0f);
		p.cloudMainRgb = vector3f(1.00f, 0.48f, 0.84f);
		p.cloudPreRgb = vector3f(0.86f, 0.34f, 0.96f);
		break;
	case AtmosChemistry::HE:
		// Warm champagne-gold / peach-amber
		p.boltCoreRgb = vector3f(255.0f, 248.0f, 228.0f);
		p.boltMidRgb = vector3f(255.0f, 208.0f, 128.0f);
		p.boltOuterRgb = vector3f(235.0f, 152.0f, 68.0f);
		p.leaderCoreRgb = vector3f(255.0f, 225.0f, 185.0f);
		p.leaderMidRgb = vector3f(245.0f, 165.0f, 95.0f);
		p.leaderOuterRgb = vector3f(210.0f, 105.0f, 52.0f);
		p.cloudMainRgb = vector3f(1.00f, 0.85f, 0.58f);
		p.cloudPreRgb = vector3f(0.96f, 0.68f, 0.44f);
		break;
	case AtmosChemistry::AR:
		// Vivid royal lavender-violet
		p.boltCoreRgb = vector3f(242.0f, 232.0f, 255.0f);
		p.boltMidRgb = vector3f(178.0f, 125.0f, 255.0f);
		p.boltOuterRgb = vector3f(122.0f, 62.0f, 245.0f);
		p.leaderCoreRgb = vector3f(235.0f, 205.0f, 255.0f);
		p.leaderMidRgb = vector3f(168.0f, 88.0f, 255.0f);
		p.leaderOuterRgb = vector3f(115.0f, 42.0f, 235.0f);
		p.cloudMainRgb = vector3f(0.76f, 0.56f, 1.00f);
		p.cloudPreRgb = vector3f(0.68f, 0.42f, 1.00f);
		break;
	case AtmosChemistry::SO2_SULFUR:
		// Electric chartreuse / sulfur-gold
		p.boltCoreRgb = vector3f(248.0f, 255.0f, 220.0f);
		p.boltMidRgb = vector3f(212.0f, 245.0f, 68.0f);
		p.boltOuterRgb = vector3f(165.0f, 205.0f, 28.0f);
		p.leaderCoreRgb = vector3f(235.0f, 255.0f, 185.0f);
		p.leaderMidRgb = vector3f(175.0f, 235.0f, 58.0f);
		p.leaderOuterRgb = vector3f(115.0f, 185.0f, 34.0f);
		p.cloudMainRgb = vector3f(0.86f, 0.98f, 0.38f);
		p.cloudPreRgb = vector3f(0.72f, 0.92f, 0.32f);
		break;
	case AtmosChemistry::N2:
	default:
		// Deep sapphire-blue + intense ultraviolet-indigo sprites
		p.boltCoreRgb = vector3f(232.0f, 242.0f, 255.0f);
		p.boltMidRgb = vector3f(92.0f, 148.0f, 255.0f);
		p.boltOuterRgb = vector3f(45.0f, 78.0f, 235.0f);
		p.leaderCoreRgb = vector3f(212.0f, 185.0f, 255.0f);
		p.leaderMidRgb = vector3f(128.0f, 68.0f, 255.0f);
		p.leaderOuterRgb = vector3f(82.0f, 28.0f, 235.0f);
		p.cloudMainRgb = vector3f(0.54f, 0.74f, 1.00f);
		p.cloudPreRgb = vector3f(0.58f, 0.36f, 1.00f);
		break;
	}

	auto lerpVec = [](const vector3f &a, const vector3f &b, float t) {
		return a * (1.0f - t) + b * t;
	};

	if (precipType == PrecipitationType::ASH || volcanicity >= 0.45) {
		const float ashW = float(Clamp(volcanicity * 0.55, 0.25, 0.48));
		p.boltOuterRgb = lerpVec(p.boltOuterRgb, vector3f(245.0f, 92.0f, 32.0f), ashW);
		p.boltMidRgb = lerpVec(p.boltMidRgb, vector3f(255.0f, 155.0f, 82.0f), ashW * 0.65f);
		p.cloudMainRgb = lerpVec(p.cloudMainRgb, vector3f(1.00f, 0.48f, 0.22f), ashW);
		p.cloudPreRgb = lerpVec(p.cloudPreRgb, vector3f(0.95f, 0.36f, 0.18f), ashW * 0.75f);
	} else if (precipType == PrecipitationType::DUST) {
		const float dustW = 0.38f;
		p.boltOuterRgb = lerpVec(p.boltOuterRgb, vector3f(235.0f, 148.0f, 62.0f), dustW);
		p.boltMidRgb = lerpVec(p.boltMidRgb, vector3f(255.0f, 198.0f, 125.0f), dustW * 0.60f);
		p.cloudMainRgb = lerpVec(p.cloudMainRgb, vector3f(0.96f, 0.66f, 0.36f), dustW);
	}

	return p;
}

float WeatherSystem::ComputeTerrainRayVisibility(
	const vector3d &camPosP, const vector3d &starDirP, double starDist,
	double baseRadius, double maxRadius, double angStar,
	const std::function<double(const vector3d &)> &sampleHeight)
{
	if (!sampleHeight || starDist <= 1.0)
		return 1.0f;

	const double outerR = std::max(baseRadius, maxRadius) + 50.0;
	const double bDot = camPosP.Dot(starDirP);
	const double cVal = camPosP.LengthSqr() - outerR * outerR;
	const double disc = bDot * bDot - cVal;
	if (disc <= 0.0)
		return 1.0f;

	// Immediate tangency check at closest point of approach along the ray segment [0, starDist]:
	// If the ray passes inside the planet sphere or below the terrain height at its closest point to the planet center,
	// it is guaranteed to be occluded by the planet/terrain.
	const double sClosest = Clamp(-bDot, 0.0, starDist);
	if (sClosest > 5.0) {
		const vector3d ptClosest = camPosP + starDirP * sClosest;
		const double rClosest = ptClosest.Length();
		if (rClosest <= baseRadius * 0.985)
			return 0.0f;
		if (rClosest <= outerR) {
			const double surfClosest = sampleHeight(ptClosest / rClosest);
			if (rClosest <= surfClosest)
				return 0.0f;
		}
	}

	const double sqrtDisc = std::sqrt(disc);
	const double sEnter = std::max(0.0, -bDot - sqrtDisc);
	const double sExit = std::min(starDist, -bDot + sqrtDisc);
	const double sStart = std::max(sEnter, 15.0);
	const double span = sExit - sStart;
	if (span <= 1.0)
		return 1.0f;

	const double softEdge = std::max(angStar, 0.0008);
	const double earlyHideThresh = 0.0010 - softEdge;

	// Dedicated near-field terrain check when the camera is near the surface (sEnter < 150 km):
	// ensures local hills, crater rims, and mountain ridges within 15 m .. 150 km are never stepped over
	// even when sExit spans thousands of kilometers through the planet chord.
	double minAngClear = 1.0e9;
	if (sEnter < 150000.0) {
		const double nearEnd = std::min(sExit, sStart + 150000.0);
		const double nearSpan = nearEnd - sStart;
		if (nearSpan > 5.0) {
			constexpr int kNearSamples = 24;
			for (int k = 1; k <= kNearSamples; ++k) {
				const double u = double(k) / double(kNearSamples);
				const double s = sStart + nearSpan * (u * u);
				const vector3d pt = camPosP + starDirP * s;
				const double ptLen = pt.Length();
				if (ptLen <= 1e-6)
					return 0.0f;
				const double surfR = sampleHeight(pt / ptLen);
				const double angClear = std::atan2(ptLen - surfR, s);
				minAngClear = std::min(minAngClear, angClear);
				if (angClear <= earlyHideThresh)
					return 0.0f;
			}
		}
	}

	constexpr int kSamples = 36;
	const bool insideShell = (sEnter <= 1.0);
	int minIdx = -1;
	double sPrev = sStart;
	double sBest = sStart;
	double sNext = sExit;
	double prevSampleS = sStart;

	for (int k = 1; k <= kSamples; ++k) {
		const double u = double(k) / double(kSamples);
		const double s = insideShell
			? (sStart + span * std::pow(u, 2.5))
			: (sStart + span * u);
		const vector3d pt = camPosP + starDirP * s;
		const double ptLen = pt.Length();
		if (ptLen <= 1e-6) {
			return 0.0f;
		}
		const double surfR = sampleHeight(pt / ptLen);
		const double angClear = std::atan2(ptLen - surfR, s);
		if (angClear < minAngClear) {
			minAngClear = angClear;
			minIdx = k;
			sPrev = prevSampleS;
			sBest = s;
		}
		if (angClear <= earlyHideThresh) {
			return 0.0f;
		}
		prevSampleS = s;
	}

	if (minIdx > 0 && minAngClear > -0.06 && minAngClear < 0.08) {
		if (minIdx < kSamples) {
			const double uNext = double(minIdx + 1) / double(kSamples);
			sNext = insideShell
				? (sStart + span * std::pow(uNext, 2.5))
				: (sStart + span * uNext);
		}
		const double refStart = std::max(sStart, (minIdx == 1) ? sStart : sPrev);
		const double refSpan = std::max(0.0, sNext - refStart);
		if (refSpan > 1.0) {
			constexpr int kRefine = 8;
			for (int r = 1; r <= kRefine; ++r) {
				const double s = refStart + refSpan * (double(r) / double(kRefine + 1));
				if (std::abs(s - sBest) < 1e-3)
					continue;
				const vector3d pt = camPosP + starDirP * s;
				const double ptLen = pt.Length();
				if (ptLen <= 1e-6) {
					return 0.0f;
				}
				const double surfR = sampleHeight(pt / ptLen);
				const double angClear = std::atan2(ptLen - surfR, s);
				minAngClear = std::min(minAngClear, angClear);
				if (minAngClear <= earlyHideThresh) {
					return 0.0f;
				}
			}
		}
	}

	const double shifted = minAngClear - 0.0010;
	if (shifted <= -softEdge)
		return 0.0f;
	if (shifted >= softEdge)
		return 1.0f;

	const float frac = float((shifted + softEdge) / (2.0 * softEdge));
	return frac * frac * (3.0f - 2.0f * frac);
}

const char *WeatherSystem::GetConditionName(WeatherCondition cond)
{
	switch (cond) {
	case WeatherCondition::CLEAR: return "CLEAR";
	case WeatherCondition::BREEZY: return "BREEZY";
	case WeatherCondition::WINDY: return "WINDY";
	case WeatherCondition::OVERCAST: return "OVERCAST";
	case WeatherCondition::RAIN: return "RAIN";
	case WeatherCondition::STORM: return "STORM";
	case WeatherCondition::SEVERE_STORM: return "SEVERE STORM";
	case WeatherCondition::DUST_STORM: return "DUST STORM";
	case WeatherCondition::SNOW_STORM: return "SNOW STORM";
	default: return "CLEAR";
	}
}

const char *WeatherSystem::GetPrecipitationName(PrecipitationType precip)
{
	switch (precip) {
	case PrecipitationType::NONE: return "NONE";
	case PrecipitationType::RAIN: return "RAIN";
	case PrecipitationType::SNOW: return "SNOW";
	case PrecipitationType::DUST: return "DUST";
	case PrecipitationType::ASH: return "ASH";
	default: return "NONE";
	}
}

const char *WeatherSystem::GetClimateName(ClimateZone zone)
{
	switch (zone) {
	case ClimateZone::TEMPERATE: return "TEMPERATE";
	case ClimateZone::TROPICAL: return "TROPICAL";
	case ClimateZone::ARID: return "ARID";
	case ClimateZone::BOREAL: return "BOREAL";
	case ClimateZone::POLAR: return "POLAR";
	case ClimateZone::VOLCANIC: return "VOLCANIC";
	case ClimateZone::SUPERHEATED: return "SUPERHEATED";
	default: return "TEMPERATE";
	}
}

const char *WeatherSystem::GetSeasonName(SeasonPhase season)
{
	switch (season) {
	case SeasonPhase::NONE: return "NONE";
	case SeasonPhase::SPRING: return "SPRING";
	case SeasonPhase::SUMMER: return "SUMMER";
	case SeasonPhase::AUTUMN: return "AUTUMN";
	case SeasonPhase::WINTER: return "WINTER";
	default: return "NONE";
	}
}
