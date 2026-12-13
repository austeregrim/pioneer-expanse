// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#ifndef _STATIONDAYCYCLE_H
#define _STATIONDAYCYCLE_H

#include <cstdint>
#include <string_view>

enum class StationCycleProfile : uint8_t {
	COMMERCIAL = 0,
	AGRICULTURAL,
	INDUSTRIAL,
	SCIENCE,
	SIPHON,
	PENAL
};

struct StationCycleState {
	float interiorLight = 1.0f;
	float windowActivity = 0.5f;
	float spectrumMode = 0.0f; // 0=commercial, 1=agri (yellow-white + red/UV + blackout glass at night), 2=industrial/siphon (cold-white + red night pinpoints), 3=science (cyan-white, dark at night), 4=penal (dimmed cold-white at night)
	float gmtHour = 12.0f;
};

namespace StationDayCycle {

	StationCycleProfile ProfileFromModelName(std::string_view modelName);
	double ComputeGalacticHour(double gameTimeSec);
	StationCycleState Evaluate(StationCycleProfile profile, double gmtHour);

} // namespace StationDayCycle

#endif /* _STATIONDAYCYCLE_H */
