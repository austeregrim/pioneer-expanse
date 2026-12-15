// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#ifndef _WEATHERSYSTEM_H
#define _WEATHERSYSTEM_H

#include "vector3.h"

#include <cstdint>
#include <functional>
#include <vector>

class SystemBody;

enum class WeatherCondition : uint8_t {
	CLEAR = 0,
	BREEZY,
	WINDY,
	OVERCAST,
	RAIN,
	STORM,
	SEVERE_STORM,
	DUST_STORM,
	SNOW_STORM
};

enum class PrecipitationType : uint8_t {
	NONE = 0,
	RAIN,
	SNOW,
	DUST,
	ASH
};

enum class ClimateZone : uint8_t {
	TEMPERATE = 0,
	TROPICAL,
	ARID,
	BOREAL,
	POLAR,
	VOLCANIC,
	SUPERHEATED
};

enum class SeasonPhase : uint8_t {
	NONE = 0,
	SPRING,
	SUMMER,
	AUTUMN,
	WINTER
};

enum class AtmosChemistry : uint8_t {
	O2_N2 = 0,
	CO2,
	CO,
	CH4_METHANE,
	H2,
	HE,
	AR,
	SO2_SULFUR,
	N2
};

struct WeatherPlanetParams {
	bool hasAtmosphere = false;
	double planetRadius = 6371000.0;
	double atmRadius = 0.0; // Atmospheric shell height above surface (m), matching SystemBody::GetAtmRadius()
	double surfacePressureAtm = 0.0;
	double surfaceDensity = 0.0;
	double pressureAtAlt = 0.0;
	double densityAtAlt = 0.0;
	double averageTempK = 288.0;
	double volatileGas = 0.0;
	double volatileLiquid = 0.0;
	double volatileIces = 0.0;
	double volcanicity = 0.0;
	double rotationPeriodSec = 86400.0;
	double lapseRateKPerM = 0.0065;
	double aglM = -1.0; // Optional Height Above Ground Level (m); < 0 falls back to altitudeM
	double axialTiltRad = 0.0;
	double seasonSubsolarLatRad = 0.0; // Latitude of subsolar point [-pi/2..pi/2]
	double seasonSolarTrend = 0.0;     // + toward northern summer, - toward northern winter
	double atmosOxidizing = 0.98;      // 0.0=reducing, 1.0=oxidising (SystemBody::GetAtmosOxidizing)
	uint32_t seed = 0;
};

struct WeatherState {
	bool hasAtmosphere = false;
	double pressureAtm = 0.0;
	double densityKgM3 = 0.0;
	double altitudeM = 0.0;
	double localTempK = 288.0;

	double windSpeed = 0.0;
	double gustSpeed = 0.0;
	double totalWindSpeed = 0.0;
	double verticalDraft = 0.0;
	double windHeadingDeg = 0.0; // Meteorological "blowing FROM" azimuth [0, 360)

	vector3d steadyWindVec = vector3d(0.0); // Planet rotating frame, m/s
	vector3d windVec = vector3d(0.0);       // Steady + gust + vertical draft in planet rotating frame, m/s

	double turbulence = 0.0;        // [0..1]
	double windShear = 0.0;         // [0..1]
	double stormIntensity = 0.0;    // [0..1]
	double cloudCover = 0.0;        // [0..1]
	double lowerCloudCover = 0.0;   // [0..1] dynamic cumulus/storm deck
	double upperCloudCover = 0.0;   // [0..1] dynamic high cirrus/anvil deck
	double lowerCloudAltM = 0.0;    // Dynamic altitude of lower cloud base (m)
	double upperCloudAltM = 0.0;    // Dynamic altitude of upper cirrus deck (m)
	double lowerCloudWindSpeed = 0.0; // Lower tropospheric cloud drift speed (m/s)
	double jetstreamWindSpeed = 0.0;  // High-altitude jetstream wind speed (m/s)
	double precipIntensity = 0.0;   // [0..1]
	double lightningActivity = 0.0; // [0..1]

	PrecipitationType precipType = PrecipitationType::NONE;
	WeatherCondition condition = WeatherCondition::CLEAR;
	ClimateZone climateZone = ClimateZone::TEMPERATE;
	SeasonPhase season = SeasonPhase::NONE;
	AtmosChemistry atmosChemistry = AtmosChemistry::O2_N2;
};

enum class LightningStrikeType : uint8_t {
	STANDARD_DOWNWARD = 0,
	HEAVY_DOWNWARD_SUPERBOLT,
	HEAVY_UPWARD_SPRITE
};

struct LightningFlash {
	float intensity = 0.0f;
	float cloudFlashIntensity = 0.0f; // Internal cloud-deck illumination [0..1]
	float cloudVioletTint = 0.0f;     // [0..1] 0=blue-white, 1=violet-lavender pre-shock / sprite ionization
	float leaderProgress = 0.0f;      // [0..1] non-decreasing during leader/sprite growth
	float leaderIntensity = 0.0f;     // [0..1] branching violet leader/sprite filaments
	float strokeIntensity = 0.0f;     // [0..1] major return stroke & restrikes through main trunk
	float residualIntensity = 0.0f;   // [0..1] thin glowing plasma filament between restrikes & fadeout
	float fireballIntensity = 0.0f;   // [0..1] localized hydrocarbon fireball explosion intensity (dense CH4)
	float fireballProgress = 0.0f;    // [0..1] expansion progress of fireball
	float durationSec = 0.0f;
	float restrikeGapSec = 0.0f;
	float peakStrength = 0.75f;
	float distanceM = 2500.0f;
	float azimuthRad = 0.0f;
	uint32_t boltSeed = 0;
	uint8_t restrikeCount = 1;
	LightningStrikeType strikeType = LightningStrikeType::STANDARD_DOWNWARD;
	bool triggeredThisWindow = false;
};

struct LightningPalette {
	vector3f boltCoreRgb = vector3f(240.0f, 248.0f, 255.0f);
	vector3f boltMidRgb = vector3f(128.0f, 186.0f, 255.0f);
	vector3f boltOuterRgb = vector3f(72.0f, 112.0f, 225.0f);
	vector3f leaderCoreRgb = vector3f(228.0f, 192.0f, 255.0f);
	vector3f leaderMidRgb = vector3f(158.0f, 88.0f, 255.0f);
	vector3f leaderOuterRgb = vector3f(105.0f, 38.0f, 255.0f);
	vector3f cloudMainRgb = vector3f(0.76f, 0.88f, 1.00f);
	vector3f cloudPreRgb = vector3f(0.74f, 0.46f, 1.00f);
	float fireballStrength = 0.0f; // [0..1] >0 for dense methane atmospheres
};

struct WorldLightningStrike {
	LightningFlash flash;
	vector3d strikeDir = vector3d(0.0, 1.0, 0.0);
	double distanceFromRefM = 0.0;
	double lowerCloudAltM = 0.0;
	double upperCloudAltM = 0.0;
	double lowerCloudCover = 0.0;
	PrecipitationType precipType = PrecipitationType::NONE;
	float distFade = 1.0f;
};

struct WeatherDebugOverride {
	bool enabled = false;
	WeatherCondition condition = WeatherCondition::SEVERE_STORM;
	bool overridePrecip = false;
	PrecipitationType precipType = PrecipitationType::RAIN;
	bool overridePrecipIntensity = false;
	float precipIntensity = 0.80f;
	bool overrideClouds = false;
	float cloudCover = 0.92f;
	bool overrideLowerCloudAlt = false;
	float lowerCloudAltM = 2400.0f;
	bool overrideUpperCloudAlt = false;
	float upperCloudAltM = 9500.0f;
	bool overrideLowerCloudWind = false;
	float lowerCloudWindSpeed = 12.0f;
	bool overrideJetstreamWind = false;
	float jetstreamWindSpeed = 95.0f;
	bool overrideWind = false;
	float windSpeed = 28.0f;
	bool overrideLightning = false;
	float lightningActivity = 0.95f;
	uint32_t generation = 0;
};

class WeatherSystem {
public:
	static WeatherState Sample(const SystemBody *sbody, const vector3d &posRotFrame, double gameTime);
	static WeatherState SampleWithAgl(const SystemBody *sbody, const vector3d &posRotFrame, double gameTime, double aglM);
	static WeatherState Sample(const SystemBody *sbody, const vector3d &unitDir, double altitudeM, double gameTime);
	static WeatherState SampleFromParams(const WeatherPlanetParams &params, const vector3d &posRotFrame, double gameTime);

	static LightningFlash SampleLightningFlash(uint32_t planetSeed, double gameTime, double lightningActivity);
	static std::vector<WorldLightningStrike> SampleWorldLightning(const SystemBody *sbody, const vector3d &posRotFrame, double gameTime);
	static std::vector<WorldLightningStrike> SampleWorldLightningFromParams(const WeatherPlanetParams &surfaceParams, const vector3d &posRotFrame, double gameTime);
	static AtmosChemistry ClassifyAtmosChemistry(double atmosOxidizing);
	static LightningPalette ComputeLightningPalette(double atmosOxidizing, double surfaceDensityKgM3,
		double surfacePressureAtm, double averageTempK, double volcanicity, PrecipitationType precipType);

	static void BuildLocalENU(const vector3d &posRotFrame, vector3d &outEast, vector3d &outNorth, vector3d &outUp);

	static float ComputeTerrainRayVisibility(
		const vector3d &camPosP, const vector3d &starDirP, double starDist,
		double baseRadius, double maxRadius, double angStar,
		const std::function<double(const vector3d &)> &sampleHeight);

	static const char *GetConditionName(WeatherCondition cond);
	static const char *GetPrecipitationName(PrecipitationType precip);
	static const char *GetClimateName(ClimateZone zone);
	static const char *GetSeasonName(SeasonPhase season);

	static void SetDebugOverride(const WeatherDebugOverride &ov);
	static const WeatherDebugOverride &GetDebugOverride();
	static void ClearDebugOverride();
	static uint32_t GetDebugOverrideGeneration();
};

#endif /* _WEATHERSYSTEM_H */
