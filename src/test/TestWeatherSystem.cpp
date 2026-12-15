// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "doctest.h"
#include "planet/WeatherSystem.h"

#include <cmath>
#include <cstring>

namespace {

	WeatherPlanetParams MakeEarthLikeParams(double altitudeM, double pressureAtAlt, double densityAtAlt)
	{
		WeatherPlanetParams p;
		p.hasAtmosphere = true;
		p.planetRadius = 6371000.0;
		p.atmRadius = 90000.0;
		p.surfacePressureAtm = 1.0;
		p.surfaceDensity = 1.225;
		p.pressureAtAlt = pressureAtAlt;
		p.densityAtAlt = densityAtAlt;
		p.averageTempK = 288.0;
		p.volatileGas = 1.225;
		p.volatileLiquid = 0.7;
		p.volatileIces = 0.03;
		p.volcanicity = 0.05;
		p.rotationPeriodSec = 86400.0;
		p.seed = 424242u;
		(void)altitudeM;
		return p;
	}

} // namespace

TEST_CASE("WeatherSystem")
{
	SUBCASE("Airless and above-atmosphere early-out")
	{
		WeatherPlanetParams airless;
		airless.hasAtmosphere = false;
		airless.planetRadius = 1737000.0;
		airless.atmRadius = 0.0;

		const WeatherState s1 = WeatherSystem::SampleFromParams(airless, vector3d(1737500.0, 0.0, 0.0), 120.0);
		CHECK_FALSE(s1.hasAtmosphere);
		CHECK(s1.windSpeed == 0.0);
		CHECK(s1.gustSpeed == 0.0);
		CHECK(s1.totalWindSpeed == 0.0);
		CHECK(s1.precipIntensity == 0.0);
		CHECK(s1.condition == WeatherCondition::CLEAR);
		CHECK(s1.precipType == PrecipitationType::NONE);

		WeatherPlanetParams aboveAtm = MakeEarthLikeParams(95000.0, 0.0, 0.0);
		const WeatherState s2 = WeatherSystem::SampleFromParams(aboveAtm, vector3d(6371000.0 + 95000.0, 0.0, 0.0), 120.0);
		CHECK_FALSE(s2.hasAtmosphere);
		CHECK(s2.windSpeed == 0.0);
		CHECK(s2.turbulence == 0.0);
	}

	SUBCASE("Earth-like atmosphere ENU orthogonality, bounds, and altitude behavior")
	{
		const vector3d unitPos = vector3d(0.45, 0.55, 0.70).Normalized();
		const WeatherPlanetParams seaParams = MakeEarthLikeParams(0.0, 1.0, 1.225);
		const WeatherState sea = WeatherSystem::SampleFromParams(seaParams, unitPos * seaParams.planetRadius, 500.0);

		CHECK(sea.hasAtmosphere);
		CHECK(std::isfinite(sea.windSpeed));
		CHECK(std::isfinite(sea.gustSpeed));
		CHECK(std::isfinite(sea.totalWindSpeed));
		CHECK(std::isfinite(sea.verticalDraft));
		CHECK(std::isfinite(sea.windHeadingDeg));
		CHECK(sea.windHeadingDeg >= 0.0);
		CHECK(sea.windHeadingDeg < 360.0);
		CHECK(sea.turbulence >= 0.0);
		CHECK(sea.turbulence <= 1.0);
		CHECK(sea.windShear >= 0.0);
		CHECK(sea.windShear <= 1.0);
		CHECK(sea.cloudCover >= 0.0);
		CHECK(sea.cloudCover <= 1.0);
		// Steady wind is strictly tangent to local sphere
		CHECK(std::abs(sea.steadyWindVec.Dot(unitPos)) < 1e-6);
		// Surface pad safety taper keeps vertical draft zero right on ground
		CHECK(std::abs(sea.verticalDraft) < 1e-6);

		// Mid-troposphere allows convective drafts and non-zero winds
		const WeatherPlanetParams tropoParams = MakeEarthLikeParams(4000.0, 0.61, 0.82);
		const WeatherState tropo = WeatherSystem::SampleFromParams(tropoParams, unitPos * (tropoParams.planetRadius + 4000.0), 500.0);
		CHECK(tropo.hasAtmosphere);
		CHECK(std::abs(tropo.steadyWindVec.Dot(unitPos)) < 1e-6);

		// Thin upper atmosphere attenuates winds and turbulence smoothly
		const WeatherPlanetParams highParams = MakeEarthLikeParams(65000.0, 0.002, 0.004);
		const WeatherState high = WeatherSystem::SampleFromParams(highParams, unitPos * (highParams.planetRadius + 65000.0), 500.0);
		CHECK(high.hasAtmosphere);
		CHECK(high.windSpeed < sea.windSpeed);
		CHECK(high.turbulence <= sea.turbulence);
	}

	SUBCASE("Deterministic reproducibility")
	{
		const WeatherPlanetParams p = MakeEarthLikeParams(1500.0, 0.84, 1.05);
		const vector3d pos = vector3d(-0.3, 0.6, 0.74).Normalized() * (p.planetRadius + 1500.0);
		const WeatherState a = WeatherSystem::SampleFromParams(p, pos, 1234.56);
		const WeatherState b = WeatherSystem::SampleFromParams(p, pos, 1234.56);

		CHECK(a.windSpeed == b.windSpeed);
		CHECK(a.gustSpeed == b.gustSpeed);
		CHECK(a.windHeadingDeg == b.windHeadingDeg);
		CHECK(a.stormIntensity == b.stormIntensity);
		CHECK(a.turbulence == b.turbulence);
		CHECK(a.condition == b.condition);
		CHECK(a.precipType == b.precipType);
		CHECK(a.windVec.x == b.windVec.x);
		CHECK(a.windVec.y == b.windVec.y);
		CHECK(a.windVec.z == b.windVec.z);
	}

	SUBCASE("Precipitation classification across world types")
	{
		auto findSampleWithPrecip = [](WeatherPlanetParams base, PrecipitationType expected) {
			for (int i = 0; i < 64; ++i) {
				const double ang = double(i) * 0.37;
				const vector3d dir = vector3d(std::cos(ang), std::sin(ang * 0.7) * 0.8, std::sin(ang)).Normalized();
				base.seed = 1000u + uint32_t(i) * 7919u;
				const WeatherState w = WeatherSystem::SampleFromParams(base, dir * (base.planetRadius + 600.0), 250.0);
				if (w.precipType == expected)
					return true;
			}
			return false;
		};

		WeatherPlanetParams rainWorld = MakeEarthLikeParams(600.0, 0.93, 1.15);
		rainWorld.averageTempK = 290.0;
		rainWorld.volatileLiquid = 0.85;
		CHECK(findSampleWithPrecip(rainWorld, PrecipitationType::RAIN));

		WeatherPlanetParams snowWorld = MakeEarthLikeParams(600.0, 0.93, 1.15);
		snowWorld.averageTempK = 240.0;
		snowWorld.volatileLiquid = 0.75;
		CHECK(findSampleWithPrecip(snowWorld, PrecipitationType::SNOW));

		WeatherPlanetParams dustWorld = MakeEarthLikeParams(600.0, 1.8, 2.2);
		dustWorld.volatileLiquid = 0.0;
		dustWorld.volcanicity = 0.0;
		dustWorld.surfacePressureAtm = 2.0;
		dustWorld.surfaceDensity = 2.4;
		dustWorld.rotationPeriodSec = 28800.0;
		CHECK(findSampleWithPrecip(dustWorld, PrecipitationType::DUST));

		WeatherPlanetParams ashWorld = MakeEarthLikeParams(600.0, 1.2, 1.5);
		ashWorld.volatileLiquid = 0.0;
		ashWorld.volcanicity = 0.85;
		ashWorld.surfacePressureAtm = 1.4;
		ashWorld.surfaceDensity = 1.6;
		CHECK(findSampleWithPrecip(ashWorld, PrecipitationType::ASH));
	}

	SUBCASE("Hot low-gravity super-Earth lapse rate and true AGL ground taper")
	{
		WeatherPlanetParams atlantica;
		atlantica.hasAtmosphere = true;
		atlantica.planetRadius = 15609000.0;
		atlantica.atmRadius = 120000.0;
		atlantica.surfacePressureAtm = 8.36;
		atlantica.surfaceDensity = 9.0;
		atlantica.pressureAtAlt = 3.12;
		atlantica.densityAtAlt = 4.2;
		atlantica.averageTempK = 328.0;
		atlantica.volatileGas = 9.0;
		atlantica.volatileLiquid = 0.80;
		atlantica.volatileIces = 0.0;
		atlantica.volcanicity = 0.60;
		atlantica.rotationPeriodSec = 243.0 * 86400.0;
		atlantica.lapseRateKPerM = 0.00264;
		atlantica.aglM = 4.0;

		bool sawRain = false;
		for (int i = 0; i < 64; ++i) {
			const double ang = double(i) * 0.37;
			const vector3d dir = vector3d(std::cos(ang), std::sin(ang * 0.7) * 0.8, std::sin(ang)).Normalized();
			atlantica.seed = 2000u + uint32_t(i) * 7919u;

			for (double msl : { 0.0, 4000.0, 14000.0, 18500.0 }) {
				const WeatherState w = WeatherSystem::SampleFromParams(atlantica, dir * (atlantica.planetRadius + msl), 250.0);
				CHECK(w.hasAtmosphere);
				CHECK(w.precipType != PrecipitationType::SNOW);
				CHECK(w.condition != WeatherCondition::SNOW_STORM);
				CHECK(std::abs(w.verticalDraft) < 1e-6);
				if (msl <= 4000.0 && w.precipType == PrecipitationType::RAIN)
					sawRain = true;
			}
		}
		CHECK(sawRain);
	}

	SUBCASE("Lightning flash bounds and inactive behavior")
	{
		const LightningFlash inactive = WeatherSystem::SampleLightningFlash(12345u, 42.0, 0.0);
		CHECK(inactive.intensity == 0.0f);
		CHECK_FALSE(inactive.triggeredThisWindow);

		bool sawFlash = false;
		bool inRun = false;
		int runSamples = 0;
		float firstIntensity = 0.0f;
		float lastIntensity = 0.0f;
		float peakIntensity = 0.0f;
		int maxRunSamples = 0;
		for (int i = 0; i < 4000; ++i) {
			const double t = double(i) * 0.03;
			const LightningFlash f = WeatherSystem::SampleLightningFlash(98765u, t, 0.9);
			CHECK(f.intensity >= 0.0f);
			CHECK(f.intensity <= 1.0f);
			if (f.triggeredThisWindow) {
				sawFlash = true;
				CHECK(f.distanceM >= 950.0f);
				CHECK(f.distanceM <= 4500.0f);
				CHECK(f.boltSeed != 0u);
				if (!inRun) {
					inRun = true;
					runSamples = 1;
					firstIntensity = f.intensity;
					peakIntensity = f.intensity;
					lastIntensity = f.intensity;
				} else {
					++runSamples;
					peakIntensity = std::max(peakIntensity, f.intensity);
					lastIntensity = f.intensity;
				}
			} else if (inRun) {
				maxRunSamples = std::max(maxRunSamples, runSamples);
				CHECK(runSamples >= 18); // >= 0.50 s contiguous persistence at 30 ms steps
				CHECK(firstIntensity < peakIntensity * 0.70f);
				CHECK(lastIntensity < peakIntensity * 0.25f);
				inRun = false;
			}
		}
		if (inRun) {
			maxRunSamples = std::max(maxRunSamples, runSamples);
		}
		CHECK(sawFlash);
		CHECK(double(maxRunSamples) * 0.03 >= 0.50);
	}

	SUBCASE("Light storms stay fast while heavy storms produce multi-stage upward and downward discharges")
	{
		// Light storm (act = 0.25): 100% STANDARD_DOWNWARD, fast, no slow leader phase
		int lightCount = 0;
		for (int i = 0; i < 6000; ++i) {
			const double t = double(i) * 0.05;
			const LightningFlash f = WeatherSystem::SampleLightningFlash(54321u, t, 0.25);
			if (f.triggeredThisWindow) {
				++lightCount;
				CHECK(f.strikeType == LightningStrikeType::STANDARD_DOWNWARD);
				CHECK(f.durationSec < 0.85f);
				CHECK(f.leaderIntensity == 0.0f);
				CHECK(f.restrikeCount == 1);
				CHECK(f.restrikeGapSec == 0.0f);
				CHECK(f.peakStrength > 0.35f);
			}
		}
		CHECK(lightCount > 0);

		// Heavy storm (act = 0.90): produces both HEAVY_UPWARD_SPRITE and HEAVY_DOWNWARD_SUPERBOLT
		bool sawUpward = false;
		bool sawHeavyDown = false;
		double heavyStartT = -1.0;
		double heavyDur = 0.0;
		uint32_t heavySeed = 0;

		for (int i = 0; i < 12000; ++i) {
			const double t = double(i) * 0.03;
			const LightningFlash f = WeatherSystem::SampleLightningFlash(77777u, t, 0.90);
			if (f.triggeredThisWindow) {
				if (f.strikeType == LightningStrikeType::HEAVY_UPWARD_SPRITE) {
					sawUpward = true;
					CHECK(f.durationSec >= 1.5f);
					CHECK(f.durationSec <= 2.8f);
					CHECK(f.restrikeCount >= 2);
					CHECK(f.restrikeCount <= 3);
					CHECK(f.restrikeGapSec >= 0.25f);
					CHECK(f.peakStrength >= 0.80f);
					if (heavyStartT < 0.0) {
						heavyStartT = t;
						heavyDur = double(f.durationSec);
						heavySeed = f.boltSeed;
					}
				} else if (f.strikeType == LightningStrikeType::HEAVY_DOWNWARD_SUPERBOLT) {
					sawHeavyDown = true;
					CHECK(f.durationSec >= 1.5f);
					CHECK(f.durationSec <= 2.8f);
					CHECK(f.restrikeCount >= 2);
					CHECK(f.restrikeCount <= 3);
					CHECK(f.restrikeGapSec >= 0.25f);
					CHECK(f.peakStrength >= 0.80f);
					if (heavyStartT < 0.0) {
						heavyStartT = t;
						heavyDur = double(f.durationSec);
						heavySeed = f.boltSeed;
					}
				}
			}
		}
		CHECK(sawUpward);
		CHECK(sawHeavyDown);
		REQUIRE(heavyStartT >= 0.0);

		// Trace ordered lifecycle of a heavy strike at 0.02 s steps
		bool sawPreShock = false;
		bool sawLeaderGrowth = false;
		bool sawStrokePeak = false;
		bool sawMidLeader = false;
		float prevLeaderProg = 0.0f;
		int strokePeaks = 0;
		float prevStroke = 0.0f;
		float prevPrevStroke = 0.0f;
		bool sawResidualDip = false;
		float lastIntensity = 1.0f;

		const int steps = int(std::ceil((heavyDur + 0.1) / 0.02));
		for (int s = 0; s <= steps; ++s) {
			const double t = heavyStartT + double(s) * 0.02;
			const LightningFlash f = WeatherSystem::SampleLightningFlash(77777u, t, 0.90);
			if (!f.triggeredThisWindow || f.boltSeed != heavySeed)
				continue;

			// Determinism check
			const LightningFlash f2 = WeatherSystem::SampleLightningFlash(77777u, t, 0.90);
			CHECK(f.intensity == f2.intensity);
			CHECK(f.leaderProgress == f2.leaderProgress);
			CHECK(f.strokeIntensity == f2.strokeIntensity);

			CHECK(f.leaderProgress >= prevLeaderProg - 1e-5f);
			prevLeaderProg = f.leaderProgress;

			if (f.cloudFlashIntensity > 0.1f && f.leaderProgress == 0.0f && f.strokeIntensity == 0.0f) {
				sawPreShock = true;
			}
			if (f.leaderProgress > 0.05f && f.leaderProgress < 0.95f) {
				sawMidLeader = true;
				if (f.leaderIntensity > 0.2f && f.strokeIntensity < 0.05f)
					sawLeaderGrowth = true;
			}
			if (f.strokeIntensity >= 0.85f && f.leaderProgress >= 0.99f) {
				sawStrokePeak = true;
			}
			if (s >= 2 && prevStroke > 0.55f && prevStroke >= prevPrevStroke && prevStroke > f.strokeIntensity) {
				++strokePeaks;
			}
			if (strokePeaks >= 1 && f.strokeIntensity < 0.25f && f.residualIntensity > 0.10f) {
				sawResidualDip = true;
			}

			prevPrevStroke = prevStroke;
			prevStroke = f.strokeIntensity;
			lastIntensity = f.intensity;
		}
		CHECK(sawPreShock);
		CHECK(sawMidLeader);
		CHECK(sawLeaderGrowth);
		CHECK(sawStrokePeak);
		CHECK(strokePeaks >= 2);
		CHECK(sawResidualDip);
		CHECK(lastIntensity < 0.25f);
	}

	SUBCASE("Atmospheric chemistry drives lightning palettes and heavy methane fireballs")
	{
		CHECK(WeatherSystem::ClassifyAtmosChemistry(0.98) == AtmosChemistry::O2_N2);
		CHECK(WeatherSystem::ClassifyAtmosChemistry(0.80) == AtmosChemistry::CO2);
		CHECK(WeatherSystem::ClassifyAtmosChemistry(0.68) == AtmosChemistry::CO);
		CHECK(WeatherSystem::ClassifyAtmosChemistry(0.60) == AtmosChemistry::CH4_METHANE);
		CHECK(WeatherSystem::ClassifyAtmosChemistry(0.42) == AtmosChemistry::H2);
		CHECK(WeatherSystem::ClassifyAtmosChemistry(0.25) == AtmosChemistry::HE);
		CHECK(WeatherSystem::ClassifyAtmosChemistry(0.18) == AtmosChemistry::AR);
		CHECK(WeatherSystem::ClassifyAtmosChemistry(0.12) == AtmosChemistry::SO2_SULFUR);
		CHECK(WeatherSystem::ClassifyAtmosChemistry(0.05) == AtmosChemistry::N2);

		const LightningPalette o2 = WeatherSystem::ComputeLightningPalette(0.98, 1.2, 1.0, 288.0, 0.05, PrecipitationType::RAIN);
		const LightningPalette co2 = WeatherSystem::ComputeLightningPalette(0.80, 1.5, 1.5, 320.0, 0.05, PrecipitationType::NONE);
		const LightningPalette co = WeatherSystem::ComputeLightningPalette(0.68, 1.2, 1.0, 240.0, 0.05, PrecipitationType::NONE);
		const LightningPalette ch4Thin = WeatherSystem::ComputeLightningPalette(0.60, 0.3, 0.3, 180.0, 0.05, PrecipitationType::NONE);
		const LightningPalette ch4Heavy = WeatherSystem::ComputeLightningPalette(0.60, 1.8, 2.0, 220.0, 0.10, PrecipitationType::RAIN);
		const LightningPalette h2 = WeatherSystem::ComputeLightningPalette(0.42, 1.0, 1.0, 200.0, 0.05, PrecipitationType::NONE);
		const LightningPalette he = WeatherSystem::ComputeLightningPalette(0.25, 1.0, 1.0, 200.0, 0.05, PrecipitationType::NONE);
		const LightningPalette ar = WeatherSystem::ComputeLightningPalette(0.18, 1.0, 1.0, 200.0, 0.05, PrecipitationType::NONE);
		const LightningPalette so2 = WeatherSystem::ComputeLightningPalette(0.12, 1.0, 1.0, 310.0, 0.20, PrecipitationType::NONE);
		const LightningPalette n2 = WeatherSystem::ComputeLightningPalette(0.05, 1.2, 1.0, 150.0, 0.05, PrecipitationType::NONE);

		// Distinct spectral signatures per atmospheric chemistry
		CHECK(h2.boltMidRgb.x > h2.boltMidRgb.y);
		CHECK(h2.boltMidRgb.z > h2.boltMidRgb.y);
		CHECK(ch4Heavy.boltMidRgb.y > ch4Heavy.boltMidRgb.x);
		CHECK(ch4Heavy.boltMidRgb.z > ch4Heavy.boltMidRgb.x);
		CHECK(so2.boltMidRgb.x > so2.boltMidRgb.z);
		CHECK(so2.boltMidRgb.y > so2.boltMidRgb.z);
		CHECK(co2.boltMidRgb.x > co2.boltMidRgb.y);
		CHECK(co2.boltMidRgb.y > co2.boltMidRgb.z);
		CHECK(co.boltMidRgb.z > co.boltMidRgb.x);
		CHECK(he.boltMidRgb.x > he.boltMidRgb.z);
		CHECK(ar.boltMidRgb.z > ar.boltMidRgb.y);
		CHECK(n2.boltMidRgb.z > n2.boltMidRgb.x);

		// Fireballs gated strictly to dense methane
		CHECK(o2.fireballStrength == 0.0f);
		CHECK(co2.fireballStrength == 0.0f);
		CHECK(h2.fireballStrength == 0.0f);
		CHECK(so2.fireballStrength == 0.0f);
		CHECK(ch4Thin.fireballStrength == 0.0f);
		CHECK(ch4Heavy.fireballStrength >= 0.40f);

		// Volcanic ash and dust warm-shift the outer halo & cloud flash
		const LightningPalette ash = WeatherSystem::ComputeLightningPalette(0.98, 1.2, 1.0, 300.0, 0.85, PrecipitationType::ASH);
		const LightningPalette dust = WeatherSystem::ComputeLightningPalette(0.80, 1.0, 1.0, 290.0, 0.05, PrecipitationType::DUST);
		CHECK(ash.boltOuterRgb.x > o2.boltOuterRgb.x);
		CHECK(dust.cloudMainRgb.x >= co2.cloudMainRgb.x * 0.9f);

		// Verify heavy strike fireball phase timing: 0 during pre-shock/leader, peaks > 0.6 after return stroke
		double heavyStartT = -1.0;
		double heavyDur = 0.0;
		uint32_t heavySeed = 0;
		for (int i = 0; i < 12000; ++i) {
			const double t = double(i) * 0.03;
			const LightningFlash f = WeatherSystem::SampleLightningFlash(77777u, t, 0.90);
			if (f.triggeredThisWindow && f.strikeType != LightningStrikeType::STANDARD_DOWNWARD) {
				heavyStartT = t;
				heavyDur = double(f.durationSec);
				heavySeed = f.boltSeed;
				break;
			}
		}
		REQUIRE(heavyStartT >= 0.0);

		bool sawZeroBeforeStroke = false;
		bool sawPeakAfterStroke = false;
		float prevFbProg = 0.0f;
		float lastFbInt = 1.0f;
		const int steps = int(std::ceil((heavyDur + 0.1) / 0.02));
		for (int s = 0; s <= steps; ++s) {
			const double t = heavyStartT + double(s) * 0.02;
			const LightningFlash f = WeatherSystem::SampleLightningFlash(77777u, t, 0.90);
			if (!f.triggeredThisWindow || f.boltSeed != heavySeed)
				continue;
			if (f.leaderProgress < 0.99f) {
				CHECK(f.fireballIntensity == 0.0f);
				sawZeroBeforeStroke = true;
			} else {
				CHECK(f.fireballProgress >= prevFbProg - 1e-5f);
				prevFbProg = f.fireballProgress;
				if (f.fireballIntensity > 0.60f)
					sawPeakAfterStroke = true;
			}
			lastFbInt = f.fireballIntensity;
		}
		CHECK(sawZeroBeforeStroke);
		CHECK(sawPeakAfterStroke);
		CHECK(lastFbInt < 0.20f);
	}

	SUBCASE("Multi-altitude dynamic cloud decks respond to storms and aridity")
	{
		WeatherPlanetParams wetWorld = MakeEarthLikeParams(800.0, 0.90, 1.12);
		wetWorld.volatileLiquid = 0.80;

		double minStormLowAlt = 1e9;
		double maxClearLowAlt = 0.0;
		for (int i = 0; i < 64; ++i) {
			const double ang = double(i) * 0.41;
			const vector3d dir = vector3d(std::cos(ang), std::sin(ang * 0.5) * 0.6, std::sin(ang)).Normalized();
			wetWorld.seed = 3000u + uint32_t(i) * 6151u;
			const WeatherState w = WeatherSystem::SampleFromParams(wetWorld, dir * (wetWorld.planetRadius + 800.0), 400.0);
			CHECK(w.lowerCloudAltM >= 120.0);
			CHECK(w.upperCloudAltM >= w.lowerCloudAltM + 2000.0);
			CHECK(w.lowerCloudCover >= 0.0);
			CHECK(w.lowerCloudCover <= 1.0);
			CHECK(w.upperCloudCover >= 0.0);
			CHECK(w.upperCloudCover <= 1.0);
			if (w.stormIntensity > 0.55)
				minStormLowAlt = std::min(minStormLowAlt, w.lowerCloudAltM);
			else if (w.stormIntensity < 0.05 && w.cloudCover < 0.45)
				maxClearLowAlt = std::max(maxClearLowAlt, w.lowerCloudAltM);
		}
		CHECK(minStormLowAlt < maxClearLowAlt);

		// Arid worlds lift the cumulus condensation base compared to wet ocean worlds
		WeatherPlanetParams aridWorld = MakeEarthLikeParams(800.0, 0.90, 1.12);
		aridWorld.volatileLiquid = 0.0;
		const vector3d eqDir = vector3d(1.0, 0.0, 0.0);
		const WeatherState wetSample = WeatherSystem::SampleFromParams(wetWorld, eqDir * (wetWorld.planetRadius + 800.0), 400.0);
		const WeatherState aridSample = WeatherSystem::SampleFromParams(aridWorld, eqDir * (aridWorld.planetRadius + 800.0), 400.0);
		CHECK(aridSample.climateZone == ClimateZone::ARID);
		CHECK(aridSample.upperCloudAltM > aridSample.lowerCloudAltM);
		CHECK(aridSample.lowerCloudAltM > wetSample.lowerCloudAltM * 0.9);
	}

	SUBCASE("Orbital axial tilt drives opposing hemisphere seasons and temperatures")
	{
		WeatherPlanetParams northSummer = MakeEarthLikeParams(200.0, 0.98, 1.20);
		northSummer.axialTiltRad = 0.41; // ~23.5 deg Earth-like obliquity
		northSummer.seasonSubsolarLatRad = 0.38;
		northSummer.seasonSolarTrend = -0.01;

		const vector3d northMid = vector3d(0.7, 0.68, 0.21).Normalized() * (northSummer.planetRadius + 200.0);
		const vector3d southMid = vector3d(0.7, -0.68, 0.21).Normalized() * (northSummer.planetRadius + 200.0);

		const WeatherState nSummer = WeatherSystem::SampleFromParams(northSummer, northMid, 100.0);
		const WeatherState sWinter = WeatherSystem::SampleFromParams(northSummer, southMid, 100.0);
		CHECK(nSummer.season == SeasonPhase::SUMMER);
		CHECK(sWinter.season == SeasonPhase::WINTER);
		CHECK(nSummer.localTempK > sWinter.localTempK);

		WeatherPlanetParams southSummer = northSummer;
		southSummer.seasonSubsolarLatRad = -0.38;
		const WeatherState nWinter = WeatherSystem::SampleFromParams(southSummer, northMid, 100.0);
		const WeatherState sSummer = WeatherSystem::SampleFromParams(southSummer, southMid, 100.0);
		CHECK(nWinter.season == SeasonPhase::WINTER);
		CHECK(sSummer.season == SeasonPhase::SUMMER);
		CHECK(sSummer.localTempK > nWinter.localTempK);
	}

	SUBCASE("Terrain ray occlusion blocks sun glare behind mountains and below horizon")
	{
		const double R = 6371000.0;
		const double starDist = 1.5e11;
		const double angSun = 0.00465; // ~1 AU solar angular radius (~0.27 deg)

		// Camera at R + 100 m over north pole (+Y), sun in +Z/+Y plane
		const vector3d camPos(0.0, R + 100.0, 0.0);
		auto sunDirElevDeg = [](double deg) -> vector3d {
			const double rad = deg * (M_PI / 180.0);
			return vector3d(0.0, std::sin(rad), std::cos(rad)).Normalized();
		};

		// Mountain ridge rising to +3500 m centered 20 km ahead (+Z)
		auto mountainSampler = [&](const vector3d &u) -> double {
			const double arcDistM = std::atan2(u.z, u.y) * R;
			const double dz = (arcDistM - 20000.0) / 3500.0;
			return R + 3500.0 * std::exp(-dz * dz);
		};
		auto flatOceanSampler = [&](const vector3d &) -> double {
			return R;
		};

		// 1. Sun at +2.5 deg above horizontal is well above sea-level horizon, but hidden behind the 3.5 km mountain ridge
		CHECK(WeatherSystem::ComputeTerrainRayVisibility(
			camPos, sunDirElevDeg(2.5), starDist, R, R + 5000.0, angSun, mountainSampler) == 0.0f);

		// 2. Over flat ocean at the exact same +2.5 deg elevation, sun glare is fully visible
		CHECK(WeatherSystem::ComputeTerrainRayVisibility(
			camPos, sunDirElevDeg(2.5), starDist, R, R + 5000.0, angSun, flatOceanSampler) == 1.0f);

		// 3. Sun at -1.0 deg below horizon behind the mountain remains completely occluded (never re-appears)
		CHECK(WeatherSystem::ComputeTerrainRayVisibility(
			camPos, sunDirElevDeg(-1.0), starDist, R, R + 5000.0, angSun, mountainSampler) == 0.0f);

		// 4. Camera in a basin below nominal radius (R - 50 m) surrounded by +800 m hills 10 km away
		const vector3d valleyCam(0.0, R - 50.0, 0.0);
		auto valleyRimSampler = [&](const vector3d &u) -> double {
			const double arcDistM = std::atan2(u.z, u.y) * R;
			const double dz = (arcDistM - 10000.0) / 2500.0;
			return R - 60.0 + 860.0 * std::exp(-dz * dz);
		};
		CHECK(WeatherSystem::ComputeTerrainRayVisibility(
			valleyCam, sunDirElevDeg(1.0), starDist, R, R + 1200.0, angSun, valleyRimSampler) == 0.0f);
		CHECK(WeatherSystem::ComputeTerrainRayVisibility(
			valleyCam, sunDirElevDeg(20.0), starDist, R, R + 1200.0, angSun, valleyRimSampler) == 1.0f);

		// 5. Low-orbit view (R + 50 km) looking across a mountainous limb (peaks at R + 8 km)
		const double orbitR = R + 50000.0;
		const double limbDist = std::sqrt(orbitR * orbitR - R * R);
		const vector3d orbitCam(0.0, orbitR, 0.0);
		auto limbRidgeSampler = [&](const vector3d &u) -> double {
			// Limb tangent point lies near atan2(z, y) == acos(R / orbitR)
			const double limbAng = std::acos(R / orbitR);
			const double curAng = std::atan2(u.z, u.y);
			const double arcDiffM = (curAng - limbAng) * R;
			const double dz = arcDiffM / 15000.0;
			return R + 8000.0 * std::exp(-dz * dz);
		};
		const vector3d dir1kmBelowPeak = (vector3d(0.0, (R + 7000.0) * (R / orbitR), (R + 7000.0) * (limbDist / orbitR)) - orbitCam).Normalized();
		const vector3d dir2kmAbovePeak = (vector3d(0.0, (R + 10000.0) * (R / orbitR), (R + 10000.0) * (limbDist / orbitR)) - orbitCam).Normalized();
		CHECK(WeatherSystem::ComputeTerrainRayVisibility(
			orbitCam, dir1kmBelowPeak, starDist, R, R + 8500.0, 0.0005, limbRidgeSampler) == 0.0f);
		CHECK(WeatherSystem::ComputeTerrainRayVisibility(
			orbitCam, dir2kmAbovePeak, starDist, R, R + 8500.0, 0.0005, limbRidgeSampler) == 1.0f);
	}

	SUBCASE("Lightning timing is invariant to activity jitter and world strikes stay anchored")
	{
		// 1. At large gameTime (~year 3229), small perturbations in lightningActivity must not scrub slots
		double activeT = -1.0;
		LightningFlash baseFlash{};
		for (int i = 0; i < 4000; ++i) {
			const double t = 915000000.0 + double(i) * 0.05;
			const LightningFlash f = WeatherSystem::SampleLightningFlash(77777u, t, 0.78);
			if (f.triggeredThisWindow && f.strokeIntensity > 0.25f) {
				activeT = t;
				baseFlash = f;
				break;
			}
		}
		REQUIRE(activeT >= 0.0);

		const double epsilons[4] = { -1e-6, 1e-6, -1e-4, 1e-4 };
		for (double eps : epsilons) {
			const LightningFlash perturbed = WeatherSystem::SampleLightningFlash(77777u, activeT, 0.78 + eps);
			CHECK(perturbed.triggeredThisWindow);
			CHECK(perturbed.boltSeed == baseFlash.boltSeed);
			CHECK(perturbed.azimuthRad == baseFlash.azimuthRad);
			CHECK(perturbed.strikeType == baseFlash.strikeType);
			CHECK(perturbed.leaderProgress == baseFlash.leaderProgress);
		}

		// 2. World-anchored strikes must keep fixed planet-frame direction and bolt state when camera moves
		WeatherPlanetParams stormParams = MakeEarthLikeParams(0.0, 2.2, 2.2);
		stormParams.surfacePressureAtm = 2.2;
		stormParams.surfaceDensity = 2.2;
		stormParams.volatileLiquid = 0.95;

		vector3d refDir(0.0, 1.0, 0.0);
		double worldStrikeT = -1.0;
		WorldLightningStrike refStrike{};
		for (int latIdx = -4; latIdx <= 4 && worldStrikeT < 0.0; ++latIdx) {
			const double lat = double(latIdx) * 0.35;
			for (int lonIdx = 0; lonIdx < 12 && worldStrikeT < 0.0; ++lonIdx) {
				const double lon = double(lonIdx) * (M_PI / 6.0);
				const vector3d dir(std::cos(lat) * std::cos(lon), std::sin(lat), std::cos(lat) * std::sin(lon));
				const WeatherState ws = WeatherSystem::SampleFromParams(stormParams, dir * stormParams.planetRadius, 915000000.0);
				if (ws.lightningActivity <= 0.15)
					continue;
				for (int s = 0; s < 1200; ++s) {
					const double t = 915000000.0 + double(s) * 0.05;
					const auto strikes = WeatherSystem::SampleWorldLightningFromParams(stormParams, dir * stormParams.planetRadius, t);
					for (const WorldLightningStrike &st : strikes) {
						if (st.distanceFromRefM <= 7000.0 && st.distFade == 1.0f && st.flash.strokeIntensity > 0.25f) {
							refDir = dir;
							worldStrikeT = t;
							refStrike = st;
							break;
						}
					}
					if (worldStrikeT >= 0.0)
						break;
				}
			}
		}
		REQUIRE(worldStrikeT >= 0.0);

		vector3d east, north, up;
		WeatherSystem::BuildLocalENU(refDir, east, north, up);
		const double moveDists[4] = { 15.0, 250.0, 1000.0, 2500.0 };
		for (double moveM : moveDists) {
			const vector3d movedPos = (refDir * stormParams.planetRadius + east * moveM).Normalized() * stormParams.planetRadius;
			const vector3d movedDir = movedPos.Normalized();
			const auto movedStrikes = WeatherSystem::SampleWorldLightningFromParams(stormParams, movedPos, worldStrikeT);
			bool foundSameBolt = false;
			for (const WorldLightningStrike &st : movedStrikes) {
				if (st.flash.boltSeed == refStrike.flash.boltSeed) {
					foundSameBolt = true;
					CHECK((st.strikeDir - refStrike.strikeDir).Length() < 1e-12);
					CHECK(st.distFade == 1.0f);
					CHECK(st.flash.intensity == refStrike.flash.intensity);
					CHECK(st.flash.cloudFlashIntensity == refStrike.flash.cloudFlashIntensity);
					CHECK(st.flash.leaderProgress == refStrike.flash.leaderProgress);
					CHECK(st.flash.strokeIntensity == refStrike.flash.strokeIntensity);
					const double expectedDist = (st.strikeDir - movedDir).Length() * stormParams.planetRadius;
					CHECK(std::abs(st.distanceFromRefM - expectedDist) < 1e-6);
					break;
				}
			}
			CHECK(foundSameBolt);
		}
	}

	SUBCASE("Debug weather override forces atmospheric conditions and leaves airless worlds untouched")
	{
		WeatherDebugOverride ov;
		ov.enabled = true;
		ov.condition = WeatherCondition::SEVERE_STORM;
		WeatherSystem::SetDebugOverride(ov);

		const WeatherPlanetParams earthLike = MakeEarthLikeParams(200.0, 1.0, 1.225);
		const WeatherState forced = WeatherSystem::SampleFromParams(earthLike, vector3d(earthLike.planetRadius + 200.0, 0.0, 0.0), 120.0);
		CHECK(forced.hasAtmosphere);
		CHECK(forced.condition == WeatherCondition::SEVERE_STORM);
		CHECK(forced.stormIntensity >= 0.85);
		CHECK(forced.lightningActivity >= 0.85);
		CHECK(forced.precipType == PrecipitationType::RAIN);

		WeatherPlanetParams airless;
		airless.hasAtmosphere = false;
		airless.planetRadius = 1737400.0;
		airless.atmRadius = 0.0;
		const WeatherState airlessState = WeatherSystem::SampleFromParams(airless, vector3d(airless.planetRadius + 100.0, 0.0, 0.0), 120.0);
		CHECK_FALSE(airlessState.hasAtmosphere);
		CHECK(airlessState.stormIntensity == 0.0);
		CHECK(airlessState.precipType == PrecipitationType::NONE);
		CHECK(airlessState.lightningActivity == 0.0);
		CHECK(WeatherSystem::SampleWorldLightningFromParams(airless, vector3d(airless.planetRadius + 100.0, 0.0, 0.0), 120.0).empty());

		WeatherSystem::ClearDebugOverride();
		CHECK_FALSE(WeatherSystem::GetDebugOverride().enabled);

		// Natural jetstream wind exceeds lower cloud drift speed
		const WeatherState natural = WeatherSystem::SampleFromParams(earthLike, vector3d(earthLike.planetRadius + 200.0, 0.0, 0.0), 120.0);
		CHECK(natural.lowerCloudWindSpeed > 0.0);
		CHECK(natural.jetstreamWindSpeed > natural.lowerCloudWindSpeed);

		// Cloud altitude, jetstream, and precipitation intensity overrides
		WeatherDebugOverride cloudOv;
		cloudOv.enabled = true;
		cloudOv.condition = WeatherCondition::SNOW_STORM;
		cloudOv.overridePrecip = true;
		cloudOv.precipType = PrecipitationType::SNOW;
		cloudOv.overridePrecipIntensity = true;
		cloudOv.precipIntensity = 0.22f;
		cloudOv.overrideLowerCloudAlt = true;
		cloudOv.lowerCloudAltM = 90.0f;
		cloudOv.overrideUpperCloudAlt = true;
		cloudOv.upperCloudAltM = 11000.0f;
		cloudOv.overrideLowerCloudWind = true;
		cloudOv.lowerCloudWindSpeed = 4.0f;
		cloudOv.overrideJetstreamWind = true;
		cloudOv.jetstreamWindSpeed = 140.0f;
		WeatherSystem::SetDebugOverride(cloudOv);

		const WeatherState fogSnow = WeatherSystem::SampleFromParams(earthLike, vector3d(earthLike.planetRadius + 50.0, 0.0, 0.0), 120.0);
		CHECK(fogSnow.lowerCloudAltM == doctest::Approx(90.0));
		CHECK(fogSnow.upperCloudAltM == doctest::Approx(11000.0));
		CHECK(fogSnow.lowerCloudWindSpeed == doctest::Approx(4.0));
		CHECK(fogSnow.jetstreamWindSpeed == doctest::Approx(140.0));
		CHECK(fogSnow.precipType == PrecipitationType::SNOW);
		CHECK(fogSnow.precipIntensity == doctest::Approx(0.22));

		const WeatherState airlessIgnored = WeatherSystem::SampleFromParams(airless, vector3d(airless.planetRadius + 50.0, 0.0, 0.0), 120.0);
		CHECK_FALSE(airlessIgnored.hasAtmosphere);
		CHECK(airlessIgnored.lowerCloudAltM == 0.0);
		CHECK(airlessIgnored.jetstreamWindSpeed == 0.0);
		CHECK(airlessIgnored.precipType == PrecipitationType::NONE);

		WeatherSystem::ClearDebugOverride();
	}

	SUBCASE("Tenuous cryogenic atmospheres suppress natural cloud decks and storms")
	{
		WeatherPlanetParams europa;
		europa.hasAtmosphere = true;
		europa.planetRadius = 1560800.0;
		europa.atmRadius = 25000.0;
		europa.surfacePressureAtm = 0.025;
		europa.surfaceDensity = 0.086;
		europa.pressureAtAlt = 0.025;
		europa.densityAtAlt = 0.086;
		europa.averageTempK = 102.0;
		europa.volatileGas = 0.086;
		europa.volatileLiquid = 0.90;
		europa.volatileIces = 1.0;
		europa.rotationPeriodSec = 306822.0;
		europa.seed = 2102431459u;

		const WeatherState ew = WeatherSystem::SampleFromParams(europa, vector3d(europa.planetRadius + 200.0, 0.0, 0.0), 1000.0);
		CHECK(ew.hasAtmosphere);
		CHECK(ew.cloudCover == 0.0);
		CHECK(ew.lowerCloudCover == 0.0);
		CHECK(ew.upperCloudCover == 0.0);
		CHECK(ew.stormIntensity == 0.0);

		WeatherPlanetParams thinAtmo = MakeEarthLikeParams(200.0, 0.15, 0.22);
		thinAtmo.surfacePressureAtm = 0.15;
		thinAtmo.surfaceDensity = 0.22;
		const WeatherState tw = WeatherSystem::SampleFromParams(thinAtmo, vector3d(thinAtmo.planetRadius + 200.0, 0.0, 0.0), 1000.0);
		CHECK(tw.hasAtmosphere);
		CHECK(tw.upperCloudCover > 0.0);
		CHECK(tw.lowerCloudCover < tw.upperCloudCover);
	}
}
