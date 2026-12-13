// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "StationDayCycle.h"

#include "MathUtil.h"

#include <cmath>

namespace {

	inline float SmoothStep01(float edge0, float edge1, float x)
	{
		const float denom = edge1 - edge0;
		const float t = (std::abs(denom) > 1e-6f) ? Clamp((x - edge0) / denom, 0.0f, 1.0f) : 0.0f;
		return t * t * (3.0f - 2.0f * t);
	}

	inline float Lerp(float a, float b, float t)
	{
		return a + (b - a) * Clamp(t, 0.0f, 1.0f);
	}

	inline float BellBump(float h, float centerHour, float halfWidthH)
	{
		const float d = std::abs(h - centerHour);
		if (d >= halfWidthH)
			return 0.0f;
		const float u = 1.0f - (d / halfWidthH);
		return u * u * (3.0f - 2.0f * u);
	}

	// 16h two-shift stations (05:00-21:00 GMT, night starts at 21:00)
	float EvalTwoShiftWindows(float h)
	{
		// Pre-shift wake-up: 03:30 - 04:45
		if (h >= 3.50f && h < 4.75f)
			return Lerp(0.18f, 0.86f, SmoothStep01(3.50f, 4.75f, h));
		// Shift-1 commute settle: 04:45 - 06:00
		if (h >= 4.75f && h < 6.00f)
			return Lerp(0.86f, 0.54f, SmoothStep01(4.75f, 6.00f, h));
		// Mid-shift partly on: 06:00 - 19:45 (+ handover bump around 13:00)
		if (h >= 6.00f && h < 19.75f)
			return 0.54f + 0.14f * BellBump(h, 13.00f, 1.25f);
		// Evening / Shift-2 wrap-up peak: 19:45 - 20:45
		if (h >= 19.75f && h < 20.75f)
			return Lerp(0.54f, 0.92f, SmoothStep01(19.75f, 20.75f, h));
		// Evening peak before 9 PM sleep: 20:45 - 21:00
		if (h >= 20.75f && h < 21.00f)
			return 0.92f;
		// 9 PM bedtime sleep wind-down: 21:00 - 22:45
		if (h >= 21.00f && h < 22.75f)
			return Lerp(0.92f, 0.18f, SmoothStep01(21.00f, 22.75f, h));

		// Deep sleep baseline: 22:45 - 03:30 (wrapping across midnight)
		return 0.18f;
	}

	// 13h stations (05:00-18:00 GMT, evening 18:00-21:00, sleep starts at 21:00)
	float EvalSingleDayWindows(float h)
	{
		// Pre-shift wake-up: 03:30 - 04:45
		if (h >= 3.50f && h < 4.75f)
			return Lerp(0.18f, 0.84f, SmoothStep01(3.50f, 4.75f, h));
		// Morning commute settle: 04:45 - 06:00
		if (h >= 4.75f && h < 6.00f)
			return Lerp(0.84f, 0.54f, SmoothStep01(4.75f, 6.00f, h));
		// Daytime partly on: 06:00 - 17:45
		if (h >= 6.00f && h < 17.75f)
			return 0.54f;
		// Evening return home: 17:45 - 18:30
		if (h >= 17.75f && h < 18.50f)
			return Lerp(0.54f, 0.96f, SmoothStep01(17.75f, 18.50f, h));
		// Evening residences & commerce: 18:30 - 21:00
		if (h >= 18.50f && h < 21.00f)
			return 0.96f;
		// 9 PM bedtime sleep wind-down: 21:00 - 22:30
		if (h >= 21.00f && h < 22.50f)
			return Lerp(0.96f, 0.18f, SmoothStep01(21.00f, 22.50f, h));

		// Deep sleep baseline: 22:30 - 03:30 (wrapping across midnight)
		return 0.18f;
	}

} // namespace

namespace StationDayCycle {

	StationCycleProfile ProfileFromModelName(std::string_view modelName)
	{
		if (modelName == "orbital_station_agri")
			return StationCycleProfile::AGRICULTURAL;
		if (modelName == "orbital_station_industrial")
			return StationCycleProfile::INDUSTRIAL;
		if (modelName == "orbital_station_science")
			return StationCycleProfile::SCIENCE;
		if (modelName == "orbital_station_siphon")
			return StationCycleProfile::SIPHON;
		if (modelName == "orbital_station_penal")
			return StationCycleProfile::PENAL;
		return StationCycleProfile::COMMERCIAL;
	}

	double ComputeGalacticHour(double gameTimeSec)
	{
		double wrapped = std::fmod(gameTimeSec / 3600.0, 24.0);
		if (wrapped < 0.0)
			wrapped += 24.0;
		return wrapped;
	}

	StationCycleState Evaluate(StationCycleProfile profile, double gmtHour)
	{
		double wrapped = std::fmod(gmtHour, 24.0);
		if (wrapped < 0.0)
			wrapped += 24.0;
		const float h = float(wrapped);

		StationCycleState state;
		state.gmtHour = h;

		switch (profile) {
		case StationCycleProfile::AGRICULTURAL: {
			// 13h ON (05:00-18:00 GMT) / 11h OFF (completely dark + blackout glass)
			state.spectrumMode = 1.0f;
			if (h < 4.6667f || h >= 18.3333f)
				state.interiorLight = 0.0f;
			else if (h < 5.3333f)
				state.interiorLight = Lerp(0.0f, 1.0f, SmoothStep01(4.6667f, 5.3333f, h));
			else if (h < 17.6667f)
				state.interiorLight = 1.0f;
			else
				state.interiorLight = Lerp(1.0f, 0.0f, SmoothStep01(17.6667f, 18.3333f, h));

			state.windowActivity = EvalSingleDayWindows(h);
			break;
		}
		case StationCycleProfile::INDUSTRIAL:
		case StationCycleProfile::SIPHON: {
			// 16h ON (05:00-21:00 GMT) / 8h OFF (cold-white shuts off; shader fades in subdued red pinpoints)
			state.spectrumMode = 2.0f;
			if (h < 4.75f || h >= 21.25f)
				state.interiorLight = 0.0f;
			else if (h < 5.25f)
				state.interiorLight = Lerp(0.0f, 1.0f, SmoothStep01(4.75f, 5.25f, h));
			else if (h < 20.75f)
				state.interiorLight = 1.0f;
			else
				state.interiorLight = Lerp(1.0f, 0.0f, SmoothStep01(20.75f, 21.25f, h));

			state.windowActivity = EvalTwoShiftWindows(h);
			break;
		}
		case StationCycleProfile::SCIENCE: {
			// 16h ON (05:00-21:00 GMT) / 8h OFF (completely dark at night)
			state.spectrumMode = 3.0f;
			if (h < 4.75f || h >= 21.25f)
				state.interiorLight = 0.0f;
			else if (h < 5.25f)
				state.interiorLight = Lerp(0.0f, 1.0f, SmoothStep01(4.75f, 5.25f, h));
			else if (h < 20.75f)
				state.interiorLight = 1.0f;
			else
				state.interiorLight = Lerp(1.0f, 0.0f, SmoothStep01(20.75f, 21.25f, h));

			state.windowActivity = EvalTwoShiftWindows(h);
			break;
		}
		case StationCycleProfile::PENAL: {
			// 16h ON (05:00-21:00 GMT) / 8h dimmed cold-white at night
			state.spectrumMode = 4.0f;
			if (h < 4.75f || h >= 21.25f)
				state.interiorLight = 0.22f;
			else if (h < 5.25f)
				state.interiorLight = Lerp(0.22f, 1.0f, SmoothStep01(4.75f, 5.25f, h));
			else if (h < 20.75f)
				state.interiorLight = 1.0f;
			else
				state.interiorLight = Lerp(1.0f, 0.22f, SmoothStep01(20.75f, 21.25f, h));

			state.windowActivity = EvalTwoShiftWindows(h);
			break;
		}
		case StationCycleProfile::COMMERCIAL:
		default: {
			// 13h daylight (05:00-18:00 GMT) + evening promenade (18:00-21:00 GMT) + red night pinpoints
			state.spectrumMode = 0.0f;
			if (h < 4.6667f || h >= 21.50f)
				state.interiorLight = 0.0f;
			else if (h < 5.3333f)
				state.interiorLight = Lerp(0.0f, 1.0f, SmoothStep01(4.6667f, 5.3333f, h));
			else if (h < 17.6667f)
				state.interiorLight = 1.0f;
			else if (h < 18.4167f)
				state.interiorLight = Lerp(1.0f, 0.40f, SmoothStep01(17.6667f, 18.4167f, h));
			else if (h < 20.75f)
				state.interiorLight = 0.40f;
			else
				state.interiorLight = Lerp(0.40f, 0.0f, SmoothStep01(20.75f, 21.50f, h));

			state.windowActivity = EvalSingleDayWindows(h);
			break;
		}
		}

		return state;
	}

} // namespace StationDayCycle
