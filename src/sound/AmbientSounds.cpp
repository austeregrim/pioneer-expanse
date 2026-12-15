// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "AmbientSounds.h"

#include "Frame.h"
#include "Game.h"
#include "Pi.h"
#include "Planet.h"
#include "Player.h"
#include "Sound.h"
#include "Space.h"
#include "SpaceStation.h"
#include "planet/AsteroidBeltField.h"
#include "WorldView.h"
#include "galaxy/RingStyle.h"
#include "galaxy/SystemBody.h"
#include "planet/WeatherSystem.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <vector>

enum EAtmosphereNoiseChannels {
	eAtmoNoise1 = 0,
	eAtmoNoise2,
	eAtmoNoise3,
	eAtmoNoise4,
	eMaxNumAtmosphereSounds
};

static const char *s_airflowTable[eMaxNumAtmosphereSounds] = {
	"airflow01",
	"airflow02",
	"airflow03",
	"airflow04"
};

//	start, inverse range
static const float s_rangeTable[eMaxNumAtmosphereSounds][2] = {
	{ 0.0f, 1.0f / (1.0f - 0.0f) }, // 1
	{ 1.0f, 1.0f / (3.0f - 1.0f) }, // 2
	{ 2.0f, 1.0f / (7.0f - 3.0f) }, // 4
	{ 4.0f, 1.0f / (15.0f - 7.0f) } // 8
};

static const Uint32 NUM_SURFACE_LIFE_SOUNDS = 5;
static const char *s_surfaceLifeSounds[NUM_SURFACE_LIFE_SOUNDS] = {
	"River", "RainForestIntroducedNight", "RainForestIntroduced",
	"NormalForestIntroduced", "RainForestIndigeniusNight"
};

static const Uint32 NUM_STATION_SOUNDS = 3;
static const char *s_stationNoiseSounds[NUM_STATION_SOUNDS] = {
	"Large_Station_ambient",
	"Medium_Station_ambient",
	"Small_Station_ambient"
};

static int astroNoiseSeed;
static Sound::Event s_stationNoise;
static Sound::Event s_starNoise;
static Sound::Event s_atmosphereNoises[eMaxNumAtmosphereSounds];
static Sound::Event s_planetSurfaceNoise;
static Sound::Event s_weatherWindNoise;
static Sound::Event s_weatherStormNoise;
static Sound::Event s_hullPrecipNoise;
static Sound::Event s_hullReentryNoise;
static float s_nextShieldGulpSec = 0.6f;
static float s_nextHullTickSec = 0.1f;
static float s_nextHullClackSec = 0.25f;
static float s_nextHullThudSec = 0.8f;
static int s_lastGulpIdx = -1;
static int s_lastTickIdx = -1;
static int s_lastClackIdx = -1;
static int s_lastThudIdx = -1;
static std::string s_activeWeatherStormSample;
static std::string s_activeHullPrecipSample;
static double s_lastHullCreakTime = -100.0;
struct PendingThunder {
	float delaySec = 0.0f;
	float volL = 0.0f;
	float volR = 0.0f;
	const char *sampleName = "Thunder_1";
	float pitch = 1.0f;
	float lowPassHF = 1.0f;
};

static std::array<uint32_t, 8> s_recentLightningSeeds{};
static size_t s_recentLightningCursor = 0;
static std::vector<PendingThunder> s_pendingThunders;
static sigc::connection onChangeCamTypeConnection;

static void FadeOutWeatherSounds()
{
	if (s_weatherWindNoise.IsPlaying()) {
		s_weatherWindNoise.FadeOut(1.0f, Sound::OP_REPEAT);
	}
	if (s_weatherStormNoise.IsPlaying()) {
		s_weatherStormNoise.FadeOut(1.0f, Sound::OP_REPEAT);
	}
	if (s_hullPrecipNoise.IsPlaying()) {
		s_hullPrecipNoise.FadeOut(1.0f, Sound::OP_REPEAT);
	}
	if (s_hullReentryNoise.IsPlaying()) {
		s_hullReentryNoise.FadeOut(1.0f, Sound::OP_REPEAT);
	}
	s_activeWeatherStormSample.clear();
	s_activeHullPrecipSample.clear();
	s_pendingThunders.clear();
}

static void UpdateLoopingSound(Sound::Event &ev, std::string *activeSample, const char *sampleName, float targetVol, float rate)
{
	if (targetVol > 0.01f && sampleName) {
		if (ev.IsPlaying() && activeSample && *activeSample != sampleName) {
			ev.Stop();
			*activeSample = sampleName;
			ev.Play(sampleName, targetVol, targetVol, Sound::OP_REPEAT);
		} else if (ev.IsPlaying()) {
			ev.VolumeAnimate(targetVol, targetVol, rate, rate);
		} else {
			if (activeSample)
				*activeSample = sampleName;
			ev.Play(sampleName, targetVol, targetVol, Sound::OP_REPEAT);
		}
	} else if (ev.IsPlaying()) {
		ev.FadeOut(1.0f, Sound::OP_REPEAT);
		if (activeSample)
			activeSample->clear();
	}
}

static void UpdateWeatherSounds(float v_env, bool isExterior)
{
	if (!Pi::player || !Pi::game) {
		FadeOutWeatherSounds();
		return;
	}

	const Ship::FlightState fs = Pi::player->GetFlightState();
	if (fs == Ship::SUPERCRUISE || fs == Ship::HYPERSPACE) {
		FadeOutWeatherSounds();
		return;
	}

	if (fs == Ship::DOCKED) {
		const SpaceStation *station = Pi::player->GetDockedWith();
		if (!station || !station->IsGroundStation()) {
			FadeOutWeatherSounds();
			return;
		}
	}

	Frame *playerFrame = Frame::GetFrame(Pi::player->GetFrame());
	const Body *astro = (playerFrame && playerFrame->IsRotFrame()) ? playerFrame->GetBody() : nullptr;
	if (!astro || !astro->IsType(ObjectType::PLANET)) {
		FadeOutWeatherSounds();
		return;
	}

	const Planet *planet = static_cast<const Planet *>(astro);
	const double gameTime = Pi::game->GetTime();
	const WeatherState weather = planet->GetWeatherState(Pi::player->GetPosition(), gameTime);
	if (!weather.hasAtmosphere || weather.densityKgM3 <= 0.005) {
		FadeOutWeatherSounds();
		return;
	}

	const SystemBody *sbody = planet->GetSystemBody();
	const double cloudCeiling = (weather.upperCloudAltM > 100.0)
		? weather.upperCloudAltM
		: (sbody ? Clamp(sbody->GetRadius() * 0.0022, 6500.0, 14000.0) : 10000.0);
	const float altFade = 1.0f - float(Clamp((weather.altitudeM - cloudCeiling * 0.75) / std::max(1.0, cloudCeiling * 0.65), 0.0, 1.0));
	const float densityGain = float(Clamp(weather.densityKgM3 / 1.225, 0.05, 1.35));

	const float windNorm = float(Clamp((weather.totalWindSpeed - 3.0) / 36.0 + 0.35 * weather.turbulence, 0.0, 1.0));
	const float targetWindVol = Clamp(windNorm * densityGain * altFade * 0.50f, 0.0f, 0.60f) * v_env;
	if (targetWindVol > 0.01f) {
		if (s_weatherWindNoise.IsPlaying()) {
			s_weatherWindNoise.VolumeAnimate(targetWindVol, targetWindVol, 0.6f, 0.6f);
		} else {
			s_weatherWindNoise.Play("Wind", targetWindVol, targetWindVol, Sound::OP_REPEAT);
		}
	} else if (s_weatherWindNoise.IsPlaying()) {
		s_weatherWindNoise.FadeOut(1.0f, Sound::OP_REPEAT);
	}

	const float precipDrive = (weather.precipType != PrecipitationType::NONE) ? float(weather.precipIntensity) : 0.0f;
	const float stormNorm = std::max(precipDrive, float(Clamp((weather.stormIntensity - 0.25) / 0.75, 0.0, 1.0)));
	const float targetStormVol = Clamp(stormNorm * densityGain * altFade * 0.38f, 0.0f, 0.45f) * v_env;
	const char *wantedSample = (weather.precipType == PrecipitationType::RAIN && weather.stormIntensity < 0.42) ? "Rain_Light" : "Storm";

	if (targetStormVol > 0.01f) {
		if (s_weatherStormNoise.IsPlaying() && s_activeWeatherStormSample != wantedSample) {
			s_weatherStormNoise.Stop();
			s_activeWeatherStormSample = wantedSample;
			s_weatherStormNoise.Play(wantedSample, targetStormVol, targetStormVol, Sound::OP_REPEAT);
		} else if (s_weatherStormNoise.IsPlaying()) {
			s_weatherStormNoise.VolumeAnimate(targetStormVol, targetStormVol, 0.5f, 0.5f);
		} else {
			s_activeWeatherStormSample = wantedSample;
			s_weatherStormNoise.Play(wantedSample, targetStormVol, targetStormVol, Sound::OP_REPEAT);
		}
	} else if (s_weatherStormNoise.IsPlaying()) {
		s_weatherStormNoise.FadeOut(1.0f, Sound::OP_REPEAT);
		s_activeWeatherStormSample.clear();
	}

	// Situational hull precipitation soundscape (canopy raindrops vs. sand/ash abrasion, louder inside cockpit)
	const float cockpitGain = (isExterior ? 0.30f : 0.85f) * Sound::GetSfxVolume();
	const char *wantedHullPrecip = nullptr;
	if (weather.precipType == PrecipitationType::RAIN) {
		wantedHullPrecip = "hull_rain_canopy";
	} else if (weather.precipType == PrecipitationType::DUST || weather.precipType == PrecipitationType::ASH) {
		wantedHullPrecip = "hull_sand_ash";
	}
	const float targetHullPrecipVol = wantedHullPrecip
		? Clamp(float(weather.precipIntensity) * densityGain * altFade * 0.42f, 0.0f, 0.50f) * cockpitGain
		: 0.0f;
	UpdateLoopingSound(s_hullPrecipNoise, &s_activeHullPrecipSample, wantedHullPrecip, targetHullPrecipVol, 0.6f);

	// Reentry plasma & aerodynamic hull roar when entering atmosphere at speed or thermal load
	float targetReentryVol = 0.0f;
	if (fs == Ship::FLYING && weather.densityKgM3 > 0.002) {
		const float speedNorm = Clamp((float(Pi::player->GetVelocity().Length()) - 450.0f) / 2600.0f, 0.0f, 1.0f);
		const float heatNorm = Clamp((float(Pi::player->GetHullTemperature()) - 0.12f) / 0.65f, 0.0f, 1.0f);
		const float entryDrive = std::max(speedNorm * Clamp(float(weather.densityKgM3 / 0.25), 0.1f, 1.0f), heatNorm);
		targetReentryVol = Clamp(entryDrive * 0.52f, 0.0f, 0.55f) * cockpitGain;
	}
	UpdateLoopingSound(s_hullReentryNoise, nullptr, "hull_reentry_roar", targetReentryVol, 0.8f);

	// High-G / thermal hull structural creak one-shots
	if (fs == Ship::FLYING && !Pi::game->IsPaused() && (gameTime - s_lastHullCreakTime) >= 7.0) {
		const double accelG = Pi::player->GetLastForce().Length() / (std::max(1.0, Pi::player->GetMass()) * 9.81);
		const double hullTemp = Pi::player->GetHullTemperature();
		if (accelG > 5.5 || hullTemp > 0.62 || weather.turbulence > 0.72) {
			const float creakVol = Clamp(0.28f * cockpitGain, 0.08f, 0.45f);
			Sound::PlaySfx("hull_creak_stress", creakVol, creakVol, 0);
			s_lastHullCreakTime = gameTime;
		}
	}

	if (sbody && altFade > 0.05f && !Pi::game->IsPaused()) {
		const auto strikes = WeatherSystem::SampleWorldLightning(sbody, Pi::player->GetPosition(), gameTime);
		for (const WorldLightningStrike &strike : strikes) {
			const LightningFlash &flash = strike.flash;
			const bool isHeavy = (flash.strikeType != LightningStrikeType::STANDARD_DOWNWARD);
			const bool readyToThunder = flash.triggeredThisWindow && flash.boltSeed != 0 &&
				(!isHeavy || flash.strokeIntensity >= 0.20f);
			if (!readyToThunder)
				continue;

			const bool alreadyQueued = std::find(s_recentLightningSeeds.begin(), s_recentLightningSeeds.end(), flash.boltSeed) != s_recentLightningSeeds.end();
			if (alreadyQueued)
				continue;

			s_recentLightningSeeds[s_recentLightningCursor % s_recentLightningSeeds.size()] = flash.boltSeed;
			++s_recentLightningCursor;

			const size_t maxQueued = (Pi::game->GetTimeAccel() > Game::TIMEACCEL_1X) ? 1u : 12u;
			if (s_pendingThunders.size() < maxQueued) {
				const vector3d playerPos = Pi::player->GetPosition();
				const vector3d playerUp = playerPos.NormalizedSafe();
				vector3d toStrike = strike.strikeDir - playerUp * strike.strikeDir.Dot(playerUp);
				const vector3d strikeDirHoriz = (toStrike.LengthSqr() > 1e-10) ? toStrike.Normalized() : Pi::player->GetOrient().VectorZ();
				const vector3d shipRight = Pi::player->GetOrient().VectorX();
				const float distM = float(strike.distanceFromRefM);
				const float delaySec = (distM <= 2000.0f)
					? Clamp(distM / 340.0f, 0.08f, 5.88f)
					: Clamp((2000.0f / 340.0f) + (distM - 2000.0f) / 1150.0f, 5.88f, 16.0f);
				const float seedFrac = float((flash.boltSeed >> 8) & 0xFFu) / 255.0f;

				const char *mainSample = "Thunder_1";
				float mainPitch = 1.0f;
				float mainLowPassHF = 1.0f;
				float panScale = 0.45f;
				float distAtten = 0.8f;

				if (distM < 2500.0f) {
					// Near direct boom / sharp crack
					mainSample = (distM < 1400.0f || (flash.boltSeed & 1u) != 0u) ? "Thunder_2" : "Thunder_4";
					mainPitch = ((distM < 1400.0f) ? 1.01f : 0.96f) + 0.09f * seedFrac;
					mainLowPassHF = 1.0f;
					panScale = 0.65f;
					distAtten = Clamp(1.45f - (distM / 3600.0f), 0.90f, 1.45f);
				} else if (distM < 5500.0f) {
					// Mid-range heavy boom transitioning into rolling tail
					mainSample = ((flash.boltSeed & 1u) == 0u) ? "Thunder_4" : "Thunder_3";
					mainPitch = 0.86f + 0.10f * seedFrac;
					mainLowPassHF = 0.55f;
					panScale = 0.45f;
					distAtten = Clamp(1.18f - ((distM - 2500.0f) / 3000.0f) * 0.26f, 0.90f, 1.18f);
				} else {
					// Distant long rolling rumble (deep, low-pass muffled, moderately strong)
					mainSample = "Thunder_1";
					mainPitch = 0.70f + 0.10f * seedFrac;
					mainLowPassHF = (distM >= 9000.0f) ? 0.12f : 0.24f;
					panScale = 0.25f;
					distAtten = Clamp(1.05f - ((distM - 5500.0f) / 7500.0f) * 0.38f, 0.65f, 1.05f) * (0.58f + 0.42f * strike.distFade);
				}

				const float pan = Clamp(float(strikeDirHoriz.Dot(shipRight)) * panScale, -panScale, panScale);
				const float hullScale = isExterior ? 1.0f : 0.86f;
				const float strengthGain = Clamp(flash.peakStrength, 0.45f, 1.60f);
				const float densityFactor = Clamp(densityGain, 0.45f, 1.30f);
				// Note: Sound::PlaySfxFiltered already scales by Sound::GetSfxVolume() inside the backend
				const float baseVol = Clamp(distAtten * strengthGain * densityFactor * altFade * hullScale, 0.18f, 2.35f);
				const float volL = Clamp(baseVol * (1.0f - pan * 0.45f), 0.10f, 2.35f);
				const float volR = Clamp(baseVol * (1.0f + pan * 0.45f), 0.10f, 2.35f);

				auto queueLayered = [&](float delayOffset, float scale, const char *sample, float pitch, float lowPass) {
					if (s_pendingThunders.size() < maxQueued) {
						s_pendingThunders.push_back({
							delaySec + delayOffset,
							Clamp(volL * scale, 0.08f, 2.35f),
							Clamp(volR * scale, 0.08f, 2.35f),
							sample, pitch, lowPass
						});
					}
				};

				queueLayered(0.0f, 1.0f, mainSample, mainPitch, mainLowPassHF);

				if (distM < 1400.0f) {
					// Very close shockwave sub-bass boom layer
					queueLayered(0.03f, isHeavy ? 0.78f : 0.62f, "Thunder_4", 0.86f, 0.55f);
				} else if (distM >= 2500.0f && distM < 5500.0f) {
					// Mid-range deep rolling tail
					queueLayered(0.18f, 0.60f, "Thunder_1", 0.80f + 0.06f * seedFrac, 0.24f);
				}

				// Match every visual restrike flash with its own corresponding boom/surge
				if (isHeavy && flash.restrikeCount >= 2) {
					if (distM < 2500.0f) {
						const float gap = std::max(0.26f, flash.restrikeGapSec);
						for (int r = 1; r < int(flash.restrikeCount); ++r) {
							const char *restrikeSample = (((flash.boltSeed + uint32_t(r)) & 1u) == 0u) ? "Thunder_4" : "Thunder_2";
							const float decay = (r == 1) ? 0.88f : 0.72f;
							queueLayered(float(r) * gap, decay, restrikeSample, mainPitch * (1.0f - 0.04f * float(r)), 1.0f);
						}
					} else if (distM < 5500.0f) {
						const float gap = std::max(0.28f, flash.restrikeGapSec);
						for (int r = 1; r < int(flash.restrikeCount); ++r) {
							const float decay = (r == 1) ? 0.84f : 0.68f;
							queueLayered(float(r) * gap, decay, "Thunder_4", 0.85f - 0.04f * float(r), 0.55f);
						}
					} else {
						const float gap = std::max(0.28f, flash.restrikeGapSec);
						for (int r = 0; r < int(flash.restrikeCount); ++r) {
							const float decay = (r == 0) ? 0.72f : ((r == 1) ? 0.64f : 0.52f);
							queueLayered(float(r) * gap, decay, "Thunder_4", 0.68f - 0.03f * float(r), 0.12f);
						}
					}
				}

				if (isHeavy && s_pendingThunders.size() < maxQueued) {
					const LightningPalette palette = WeatherSystem::ComputeLightningPalette(
						sbody->GetAtmosOxidizing(), sbody->GetAtmSurfaceDensity(), sbody->GetAtmSurfacePressure(),
						double(sbody->GetAverageTemp()), sbody->GetVolcanicity(), strike.precipType);
					if (palette.fireballStrength >= 0.35f) {
						const float expGain = Clamp(0.72f * palette.fireballStrength, 0.25f, 0.85f);
						const float expPitch = (distM < 3000.0f) ? 1.0f : 0.80f;
						const float expLowPass = (distM < 3000.0f) ? 1.0f : 0.24f;
						queueLayered(0.0f, expGain, "Explosion_1", expPitch, expLowPass);
					}
				}
			}
		}
	}

	if (!Pi::game->IsPaused() && !s_pendingThunders.empty()) {
		const float dt = std::max(0.0f, Pi::GetFrameTime());
		for (auto it = s_pendingThunders.begin(); it != s_pendingThunders.end();) {
			it->delaySec -= dt;
			if (it->delaySec <= 0.0f) {
				Sound::PlaySfxFiltered(it->sampleName, it->volL, it->volR, 0, it->pitch, it->lowPassHF);
				it = s_pendingThunders.erase(it);
			} else {
				++it;
			}
		}
	}
}

void AmbientSounds::Init()
{
	onChangeCamTypeConnection = Pi::game->GetWorldView()->shipView->onChangeCamType.connect(sigc::ptr_fun(&AmbientSounds::UpdateForCamType));
	s_nextShieldGulpSec = 0.6f;
	s_nextHullTickSec = 0.1f;
	s_nextHullClackSec = 0.25f;
	s_nextHullThudSec = 0.8f;
	s_lastGulpIdx = s_lastTickIdx = s_lastClackIdx = s_lastThudIdx = -1;
}

void AmbientSounds::Uninit()
{
	onChangeCamTypeConnection.disconnect();
	FadeOutWeatherSounds();
	s_nextShieldGulpSec = 0.6f;
	s_nextHullTickSec = 0.1f;
	s_nextHullClackSec = 0.25f;
	s_nextHullThudSec = 0.8f;
	s_lastGulpIdx = s_lastTickIdx = s_lastClackIdx = s_lastThudIdx = -1;
	s_recentLightningSeeds.fill(0u);
	s_recentLightningCursor = 0;
	s_lastHullCreakTime = -100.0;
}

void AmbientSounds::Update()
{
	const bool isExterior = Pi::game->GetWorldView()->shipView->IsExteriorView();
	const float v_env = (isExterior ? 1.0f : 0.5f) * Sound::GetSfxVolume();
	UpdateWeatherSounds(v_env, isExterior);

	// Ring & belt micro-debris audio: muted electrostatic static while shields are up,
	// controlled bare-hull grit/rock racket when shields are down or absent.
	float debrisIntensity = 0.0f;
	if (Pi::player && Pi::player->GetFlightState() == Ship::FLYING) {
		const float speedNorm = Clamp(float(Pi::player->GetVelocity().Length()) / 350.0f, 0.08f, 1.0f);
		if (Frame *pf = Frame::GetFrame(Pi::player->GetFrame())) {
			Frame *orbFrame = Frame::GetFrame(pf->GetNonRotFrame());
			const Body *astro = orbFrame ? orbFrame->GetBody() : pf->GetBody();
			if (astro && astro->IsType(ObjectType::PLANET)) {
				const SystemBody *sb = astro->GetSystemBody();
				if (sb && sb->HasRings()) {
					const RingStyle &rings = sb->GetRings();
					const double planetRad = std::max(1.0, sb->GetRadius());
					const matrix3x3d axialInv = matrix3x3d::RotateX(sb->GetAxialTilt()).Transpose();
					const vector3d relOrb = Pi::player->GetPositionRelTo(astro);
					const vector3d inRing = axialInv * relOrb;
					const double r = std::hypot(inRing.x, inRing.z);
					const double minR = rings.minRadius.ToDouble() * planetRad;
					const double maxR = rings.maxRadius.ToDouble() * planetRad;
					const double halfThick = std::max(900.0, rings.thickness.ToDouble() * 1.5);
					if (r >= minR && r <= maxR && std::abs(inRing.y) <= halfThick) {
						debrisIntensity = speedNorm;
					}
				}
			}
		}
		if (debrisIntensity <= 0.0f && Pi::game && Pi::game->GetSpace() && Pi::game->GetSpace()->HasAsteroidBelts()) {
			if (const AsteroidBeltField *beltField = Pi::game->GetSpace()->GetAsteroidBeltField()) {
				const AsteroidBeltField::BeltProximityInfo prox = beltField->EvaluateProximity(Pi::player->GetFrame(), Pi::player->GetPosition());
				if (prox.inBelt && prox.immersion > 0.01) {
					debrisIntensity = float(prox.immersion) * speedNorm;
				}
			}
		}
	}

	if (debrisIntensity > 0.0f && Pi::player && !Pi::game->IsPaused()) {
		const float dt = Clamp(Pi::GetFrameTime(), 0.0f, 0.1f);
		auto expDelay = [](float meanSec, float minSec, float maxSec) -> float {
			const float u = std::max(1e-4f, float(Pi::rng.Double()));
			return Clamp(-std::log(u) * meanSec, minSec, maxSec);
		};
		auto pickNoRepeat = [](int count, int &lastIdx) -> int {
			int idx = int(Pi::rng.Int32(count));
			if (count > 1 && idx == lastIdx)
				idx = (idx + 1 + int(Pi::rng.Int32(count - 1))) % count;
			lastIdx = idx;
			return idx;
		};
		auto playPanned = [](const char *fx, float baseVol, float maxPan) {
			const float pan = float(Pi::rng.Double(-maxPan, maxPan));
			const float volL = Clamp(baseVol * std::cos((pan + 1.0f) * 0.25f * float(M_PI)) * 1.4142f, 0.005f, 0.85f);
			const float volR = Clamp(baseVol * std::sin((pan + 1.0f) * 0.25f * float(M_PI)) * 1.4142f, 0.005f, 0.85f);
			Sound::PlaySfx(fx, volL, volR, 0);
		};

		const shipstats_t &shipStats = Pi::player->GetStats();
		const bool shieldsUp = (shipStats.shield_mass > 0.0f && shipStats.shield_mass_left > 0.01f);
		if (shieldsUp) {
			s_nextShieldGulpSec -= dt;
			if (s_nextShieldGulpSec <= 0.0f) {
				static const char *const s_gulpSamples[6] = {
					"shield_debris_gulp_1", "shield_debris_gulp_2", "shield_debris_gulp_3",
					"shield_debris_gulp_4", "shield_debris_gulp_5", "shield_debris_gulp_6"
				};
				const int idx = pickNoRepeat(6, s_lastGulpIdx);
				const float vol = (isExterior ? 0.025f : 0.14f) *
					(0.55f + 0.45f * float(Pi::rng.Double())) *
					Clamp(0.45f + 0.55f * debrisIntensity, 0.35f, 1.0f);
				playPanned(s_gulpSamples[idx], vol, 0.72f);
				const float mean = Clamp(4.6f - 3.2f * debrisIntensity, 0.45f, 7.5f);
				s_nextShieldGulpSec = expDelay(mean, 0.45f, 7.5f);
			}
			s_nextHullTickSec = 0.08f;
			s_nextHullClackSec = 0.25f;
			s_nextHullThudSec = 0.75f;
		} else {
			s_nextHullTickSec -= dt;
			if (s_nextHullTickSec <= 0.0f) {
				static const char *const s_tickSamples[5] = {
					"hull_debris_tick_1", "hull_debris_tick_2", "hull_debris_tick_3",
					"hull_debris_tick_4", "hull_debris_tick_5"
				};
				const int idx = pickNoRepeat(5, s_lastTickIdx);
				const float vol = (isExterior ? 0.055f : 0.20f) * (0.45f + 0.55f * float(Pi::rng.Double()));
				playPanned(s_tickSamples[idx], vol, 0.90f);
				const float mean = Clamp(0.40f - 0.335f * debrisIntensity, 0.035f, 0.85f);
				s_nextHullTickSec = expDelay(mean, 0.035f, 0.85f);
			}

			s_nextHullClackSec -= dt;
			if (s_nextHullClackSec <= 0.0f) {
				static const char *const s_clackSamples[4] = {
					"hull_debris_clack_1", "hull_debris_clack_2", "hull_debris_clack_3", "hull_debris_clack_4"
				};
				const int idx = pickNoRepeat(4, s_lastClackIdx);
				const float vol = (isExterior ? 0.075f : 0.26f) * (0.50f + 0.50f * float(Pi::rng.Double()));
				playPanned(s_clackSamples[idx], vol, 0.85f);
				const float mean = Clamp(1.20f - 0.98f * debrisIntensity, 0.10f, 2.20f);
				s_nextHullClackSec = expDelay(mean, 0.10f, 2.20f);
			}

			s_nextHullThudSec -= dt;
			if (s_nextHullThudSec <= 0.0f) {
				static const char *const s_thudSamples[3] = {
					"hull_debris_thud_1", "hull_debris_thud_2", "hull_debris_thud_3"
				};
				const int idx = pickNoRepeat(3, s_lastThudIdx);
				const float vol = (isExterior ? 0.095f : 0.32f) * (0.55f + 0.45f * float(Pi::rng.Double()));
				playPanned(s_thudSamples[idx], vol, 0.70f);
				const float mean = Clamp(3.50f - 2.65f * debrisIntensity, 0.35f, 5.50f);
				s_nextHullThudSec = expDelay(mean, 0.35f, 5.50f);
			}
			s_nextShieldGulpSec = 0.5f;
		}
	}

	if (Pi::player->GetFlightState() == Ship::DOCKED) {
		if (s_starNoise.IsPlaying()) {
			s_starNoise.FadeOut(1.0f, Sound::OP_REPEAT);
		}
		for (int i = 0; i < eMaxNumAtmosphereSounds; i++) {
			if (s_atmosphereNoises[i].IsPlaying()) {
				s_atmosphereNoises[i].FadeOut(1.0f, Sound::OP_REPEAT);
			}
		}
		if (s_planetSurfaceNoise.IsPlaying()) {
			s_planetSurfaceNoise.FadeOut(1.0f, Sound::OP_REPEAT);
		}

		if (!s_stationNoise.IsPlaying()) {
			// just use a random station noise until we have a
			// concept of 'station size'
			s_stationNoise.Play(s_stationNoiseSounds[Pi::player->GetDockedWith()->GetSystemBody()->GetSeed() % NUM_STATION_SOUNDS],
				0.3f * v_env, 0.3f * v_env, Sound::OP_REPEAT);
		}
	} else if (Pi::player->GetFlightState() == Ship::LANDED) {
		/* Planet surface noise on rough-landing */
		if (s_starNoise.IsPlaying()) {
			s_starNoise.FadeOut(1.0f, Sound::OP_REPEAT);
		}
		for (int i = 0; i < eMaxNumAtmosphereSounds; i++) {
			if (s_atmosphereNoises[i].IsPlaying()) {
				s_atmosphereNoises[i].FadeOut(1.0f, Sound::OP_REPEAT);
			}
		}
		if (s_stationNoise.IsPlaying()) {
			s_stationNoise.FadeOut(1.0f, Sound::OP_REPEAT);
		}

		// Dynamic weather sounds (Wind, Rain_Light, Storm, Thunder_1..4) are handled by UpdateWeatherSounds().
		if (!s_planetSurfaceNoise.IsPlaying()) {
			Frame *pFrame = Frame::GetFrame(Pi::player->GetFrame());
			const SystemBody *sbody = pFrame ? pFrame->GetSystemBody() : nullptr;
			if (!sbody) return;
			const char *sample = nullptr;

			if (sbody->GetLifeAsFixed() > fixed(1, 5)) {
				sample = s_surfaceLifeSounds[sbody->GetSeed() % NUM_SURFACE_LIFE_SOUNDS];
			}

			if (sample) {
				s_planetSurfaceNoise.Play(sample, 0.3f * v_env, 0.3f * v_env, Sound::OP_REPEAT);
			}
		}
	} else if (s_planetSurfaceNoise.IsPlaying()) {
		// s_planetSurfaceNoise.IsPlaying() - if player is no longer on the ground then stop playing
		Frame *playerFrame = Frame::GetFrame(Pi::player->GetFrame());
		if (playerFrame && playerFrame->IsRotFrame()) {
			const Body *astro = playerFrame->GetBody();
			if (astro && astro->IsType(ObjectType::PLANET)) {
				const double dist = Pi::player->GetPosition().Length();
				double pressure, density;
				static_cast<const Planet *>(astro)->GetAtmosphericState(dist, &pressure, &density);
				if (Pi::player->GetFlightState() != Ship::LANDED) {
					// Stop playing surface noise once the ship is off the ground
					s_planetSurfaceNoise.Stop();
				}
			}
		} else if (Pi::game->IsHyperspace()) {
			s_planetSurfaceNoise.Stop();
		}
	} else {
		if (s_stationNoise.IsPlaying()) {
			s_stationNoise.FadeOut(1.0f, Sound::OP_REPEAT);
		}
		if (Pi::game->IsNormalSpace()) {
			StarSystem *s = Pi::game->GetSpace()->GetStarSystem().Get();
			if (astroNoiseSeed != s->GetSeed()) {
				// change sound!
				astroNoiseSeed = s->GetSeed();
				s_starNoise.FadeOut(0.1f, Sound::OP_REPEAT);
				// XXX the way Sound::Event works isn't totally obvious.
				// to destroy the object doesn't stop the sound. it is
				// really just a sound event reference
				s_starNoise = Sound::Event();
			}
		}
		// when all the sounds are in we can use the body we are in frame of reference to
		if (!s_starNoise.IsPlaying()) {
			Frame *f = Frame::GetFrame(Pi::player->GetFrame());
			if (!f) return; // When player has no frame (game abort) then get outta here!!
			const SystemBody *sbody = f->GetSystemBody();
			const char *sample = 0;
			for (; sbody && !sample; sbody = f->GetSystemBody()) {
				switch (sbody->GetType()) {
				case SystemBody::TYPE_BROWN_DWARF: sample = "Brown_Dwarf_Substellar_Object"; break;
				case SystemBody::TYPE_STAR_M: sample = "M_Red_Star"; break;
				case SystemBody::TYPE_STAR_K: sample = "K_Star"; break;
				case SystemBody::TYPE_WHITE_DWARF: sample = "White_Dwarf_Star"; break;
				case SystemBody::TYPE_STAR_G: sample = "G_Star"; break;
				case SystemBody::TYPE_STAR_F: sample = "F_Star"; break;
				case SystemBody::TYPE_STAR_A: sample = "A_Star"; break;
				case SystemBody::TYPE_STAR_B: sample = "B_Hot_Blue_STAR"; break;
				case SystemBody::TYPE_STAR_O: sample = "Blue_Super_Giant"; break;
				case SystemBody::TYPE_PLANET_GAS_GIANT: {
					if (sbody->GetMassAsFixed() > fixed(400, 1)) {
						sample = "Very_Large_Gas_Giant";
					} else if (sbody->GetMassAsFixed() > fixed(80, 1)) {
						sample = "Large_Gas_Giant";
					} else if (sbody->GetMassAsFixed() > fixed(20, 1)) {
						sample = "Medium_Gas_Giant";
					} else {
						sample = "Small_Gas_Giant";
					}
				} break;
				default: sample = 0; break;
				}
				if (sample) {
					s_starNoise.Play(sample, 0.0f, 0.0f, Sound::OP_REPEAT);
					s_starNoise.VolumeAnimate(.3f * v_env, .3f * v_env, .05f, .05f);
				} else {
					// go up orbital hierarchy tree to see if we can find a sound
					FrameId parent = f->GetParent();
					f = Frame::GetFrame(parent);
					if (f == nullptr) break;
				}
			}
		}

		Frame *playerFrame = Frame::GetFrame(Pi::player->GetFrame());
		const Body *astro = playerFrame->GetBody();
		if (astro && playerFrame->IsRotFrame() && (astro->IsType(ObjectType::PLANET))) {
			double dist = Pi::player->GetPosition().Length();
			double pressure, density;
			static_cast<const Planet *>(astro)->GetAtmosphericState(dist, &pressure, &density);
			// maximum volume at around 2km/sec at earth density, pressure
			const float pressureVolume = float(density * Pi::player->GetVelocity().Length() * 0.0005);
			//volume = Clamp(volume, 0.0f, 1.0f) * v_env;
			float volumes[eMaxNumAtmosphereSounds];
			for (int i = 0; i < eMaxNumAtmosphereSounds; i++) {
				const float beg = s_rangeTable[i][0];
				const float inv = s_rangeTable[i][1];
				volumes[i] = Clamp((pressureVolume - beg) * inv, 0.0f, 1.0f) * v_env;
			}

			for (int i = 0; i < eMaxNumAtmosphereSounds; i++) {
				const float volume = volumes[i];
				if (s_atmosphereNoises[i].IsPlaying()) {
					const float target[2] = { volume, volume };
					const float dv_dt[2] = { 1.0f, 1.0f };
					s_atmosphereNoises[i].VolumeAnimate(target, dv_dt);
				} else {
					s_atmosphereNoises[i].Play(s_airflowTable[i], volume, volume, Sound::OP_REPEAT);
				}
			}
		} else {
			for (int i = 0; i < eMaxNumAtmosphereSounds; i++) {
				s_atmosphereNoises[i].FadeOut(1.0f, Sound::OP_REPEAT);
			}
		}
	}
}

void AmbientSounds::UpdateForCamType()
{
	const ShipViewController::CamType cam = Pi::game->GetWorldView()->shipView->GetCamType();
	float v_env = (cam == ShipViewController::CAM_EXTERNAL ? 1.0f : 0.5f) * Sound::GetSfxVolume();

	if (s_stationNoise.IsPlaying())
		s_stationNoise.SetVolume(0.3f * v_env, 0.3f * v_env);
	if (s_starNoise.IsPlaying())
		s_starNoise.SetVolume(0.3f * v_env, 0.3f * v_env);
	if (s_planetSurfaceNoise.IsPlaying())
		s_planetSurfaceNoise.SetVolume(0.3f * v_env, 0.3f * v_env);
}
