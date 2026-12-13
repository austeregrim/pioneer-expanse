// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "doctest.h"
#include "StationDayCycle.h"

TEST_CASE("StationDayCycle")
{
	SUBCASE("Maps station model names to expected cycle profiles")
	{
		CHECK(StationDayCycle::ProfileFromModelName("orbital_station_agri") == StationCycleProfile::AGRICULTURAL);
		CHECK(StationDayCycle::ProfileFromModelName("orbital_station_industrial") == StationCycleProfile::INDUSTRIAL);
		CHECK(StationDayCycle::ProfileFromModelName("orbital_station_science") == StationCycleProfile::SCIENCE);
		CHECK(StationDayCycle::ProfileFromModelName("orbital_station_siphon") == StationCycleProfile::SIPHON);
		CHECK(StationDayCycle::ProfileFromModelName("orbital_station_penal") == StationCycleProfile::PENAL);
		CHECK(StationDayCycle::ProfileFromModelName("orbital_station_2-2k") == StationCycleProfile::COMMERCIAL);
		CHECK(StationDayCycle::ProfileFromModelName("orbital_station_2-10k") == StationCycleProfile::COMMERCIAL);
	}

	SUBCASE("ComputeGalacticHour aligns directly with Galactic Mean Time")
	{
		CHECK(StationDayCycle::ComputeGalacticHour(0.0) == doctest::Approx(0.0));
		CHECK(StationDayCycle::ComputeGalacticHour(5.0 * 3600.0) == doctest::Approx(5.0));
		CHECK(StationDayCycle::ComputeGalacticHour(21.0 * 3600.0) == doctest::Approx(21.0));
		CHECK(StationDayCycle::ComputeGalacticHour(29.0 * 3600.0) == doctest::Approx(5.0));
		CHECK(StationDayCycle::ComputeGalacticHour(-3.0 * 3600.0) == doctest::Approx(21.0));
	}

	SUBCASE("Agricultural 13h ON / 11h OFF GMT photoperiod (05:00-18:00) goes completely dark at night")
	{
		const auto earlyMorning = StationDayCycle::Evaluate(StationCycleProfile::AGRICULTURAL, 5.5);
		const auto noon = StationDayCycle::Evaluate(StationCycleProfile::AGRICULTURAL, 12.0);
		const auto lateAfternoon = StationDayCycle::Evaluate(StationCycleProfile::AGRICULTURAL, 17.5);
		const auto evening = StationDayCycle::Evaluate(StationCycleProfile::AGRICULTURAL, 18.5);
		const auto night9pm = StationDayCycle::Evaluate(StationCycleProfile::AGRICULTURAL, 21.0);
		const auto night2am = StationDayCycle::Evaluate(StationCycleProfile::AGRICULTURAL, 2.0);

		CHECK(earlyMorning.spectrumMode == doctest::Approx(1.0f));
		CHECK(earlyMorning.interiorLight == doctest::Approx(1.0f));
		CHECK(noon.interiorLight == doctest::Approx(1.0f));
		CHECK(lateAfternoon.interiorLight == doctest::Approx(1.0f));
		CHECK(evening.interiorLight == doctest::Approx(0.0f));
		CHECK(night9pm.interiorLight == doctest::Approx(0.0f));
		CHECK(night2am.interiorLight == doctest::Approx(0.0f));
	}

	SUBCASE("Industrial, Siphon, Science, and Penal 16h ON / 8h OFF GMT schedules (05:00-21:00)")
	{
		const auto indDay = StationDayCycle::Evaluate(StationCycleProfile::INDUSTRIAL, 5.5);
		const auto indNight = StationDayCycle::Evaluate(StationCycleProfile::INDUSTRIAL, 21.5);
		const auto sipNight = StationDayCycle::Evaluate(StationCycleProfile::SIPHON, 2.0);
		const auto sciDay = StationDayCycle::Evaluate(StationCycleProfile::SCIENCE, 13.0);
		const auto sciNight = StationDayCycle::Evaluate(StationCycleProfile::SCIENCE, 21.5);
		const auto penDay = StationDayCycle::Evaluate(StationCycleProfile::PENAL, 20.5);
		const auto penNight1 = StationDayCycle::Evaluate(StationCycleProfile::PENAL, 21.5);
		const auto penNight2 = StationDayCycle::Evaluate(StationCycleProfile::PENAL, 2.0);

		CHECK(indDay.spectrumMode == doctest::Approx(2.0f));
		CHECK(indDay.interiorLight == doctest::Approx(1.0f));
		CHECK(indNight.interiorLight == doctest::Approx(0.0f));
		CHECK(sipNight.spectrumMode == doctest::Approx(2.0f));
		CHECK(sipNight.interiorLight == doctest::Approx(0.0f));

		CHECK(sciDay.spectrumMode == doctest::Approx(3.0f));
		CHECK(sciDay.interiorLight == doctest::Approx(1.0f));
		CHECK(sciNight.interiorLight == doctest::Approx(0.0f));

		CHECK(penDay.spectrumMode == doctest::Approx(4.0f));
		CHECK(penDay.interiorLight == doctest::Approx(1.0f));
		CHECK(penNight1.interiorLight == doctest::Approx(0.22f));
		CHECK(penNight2.interiorLight == doctest::Approx(0.22f));
	}

	SUBCASE("Exterior windows and commercial decks wake before 5AM, peak before 9PM, and go to sleep at 9PM")
	{
		// 16h two-shift industrial station
		const auto indSleep = StationDayCycle::Evaluate(StationCycleProfile::INDUSTRIAL, 2.0);
		const auto indPreShift = StationDayCycle::Evaluate(StationCycleProfile::INDUSTRIAL, 4.5);
		const auto indWork = StationDayCycle::Evaluate(StationCycleProfile::INDUSTRIAL, 9.0);
		const auto indHandover = StationDayCycle::Evaluate(StationCycleProfile::INDUSTRIAL, 13.0);
		const auto indEvening = StationDayCycle::Evaluate(StationCycleProfile::INDUSTRIAL, 20.8);
		const auto indGoingToSleep = StationDayCycle::Evaluate(StationCycleProfile::INDUSTRIAL, 21.75);
		const auto indLateSleep = StationDayCycle::Evaluate(StationCycleProfile::INDUSTRIAL, 23.5);

		CHECK(indSleep.windowActivity <= 0.20f);
		CHECK(indPreShift.windowActivity > 0.70f);
		CHECK(indWork.windowActivity >= 0.50f);
		CHECK(indWork.windowActivity <= 0.60f);
		CHECK(indHandover.windowActivity > 0.62f);
		CHECK(indEvening.windowActivity > 0.88f);
		CHECK(indGoingToSleep.windowActivity > indSleep.windowActivity);
		CHECK(indGoingToSleep.windowActivity < indEvening.windowActivity);
		CHECK(indLateSleep.windowActivity <= 0.20f);

		// 13h commercial station
		const auto comSleep = StationDayCycle::Evaluate(StationCycleProfile::COMMERCIAL, 2.0);
		const auto comPreShift = StationDayCycle::Evaluate(StationCycleProfile::COMMERCIAL, 4.5);
		const auto comWork = StationDayCycle::Evaluate(StationCycleProfile::COMMERCIAL, 9.0);
		const auto comNoon = StationDayCycle::Evaluate(StationCycleProfile::COMMERCIAL, 12.0);
		const auto comPromenade = StationDayCycle::Evaluate(StationCycleProfile::COMMERCIAL, 19.5);
		const auto comEvening = StationDayCycle::Evaluate(StationCycleProfile::COMMERCIAL, 20.5);
		const auto comGoingToSleep = StationDayCycle::Evaluate(StationCycleProfile::COMMERCIAL, 21.75);
		const auto comLateSleep = StationDayCycle::Evaluate(StationCycleProfile::COMMERCIAL, 23.5);

		CHECK(comNoon.spectrumMode == doctest::Approx(0.0f));
		CHECK(comNoon.interiorLight == doctest::Approx(1.0f));
		CHECK(comPromenade.interiorLight == doctest::Approx(0.40f));
		CHECK(comGoingToSleep.interiorLight == doctest::Approx(0.0f));
		CHECK(comSleep.interiorLight == doctest::Approx(0.0f));

		CHECK(comSleep.windowActivity <= 0.20f);
		CHECK(comPreShift.windowActivity > 0.70f);
		CHECK(comWork.windowActivity >= 0.50f);
		CHECK(comWork.windowActivity <= 0.60f);
		CHECK(comEvening.windowActivity > 0.88f);
		CHECK(comGoingToSleep.windowActivity > comSleep.windowActivity);
		CHECK(comGoingToSleep.windowActivity < comEvening.windowActivity);
		CHECK(comLateSleep.windowActivity <= 0.20f);
	}
}
