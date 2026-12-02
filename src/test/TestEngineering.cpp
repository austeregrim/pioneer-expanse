// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "doctest.h"
#include "Json.h"
#include "MaterialsInventory.h"
#include "ship/SublightBooster.h"

TEST_CASE("MaterialsInventory add, cap, consume, consumables, and JSON persistence")
{
	MaterialsInventory inv;

	CHECK(inv.Get("deuterium_slush") == 0);
	CHECK(inv.Add("deuterium_slush", 10) == 10);
	CHECK(inv.Get("deuterium_slush") == 10);
	CHECK(inv.Has("deuterium_slush", 10));
	CHECK(!inv.Has("deuterium_slush", 11));

	// Cap clamping
	CHECK(inv.Add("deuterium_slush", 300, 250) == 240);
	CHECK(inv.Get("deuterium_slush") == 250);
	CHECK(inv.Add("deuterium_slush", 5, 250) == 0);

	// Consume
	CHECK(!inv.Consume("deuterium_slush", 251));
	CHECK(inv.Consume("deuterium_slush", 50));
	CHECK(inv.Get("deuterium_slush") == 200);

	// Consumables
	CHECK(inv.AddConsumable("overdrive_boost_cell", 3) == 3);
	CHECK(inv.GetConsumable("overdrive_boost_cell") == 3);
	CHECK(inv.ConsumeConsumable("overdrive_boost_cell", 1));
	CHECK(inv.GetConsumable("overdrive_boost_cell") == 2);

	// JSON round-trip
	Json root = Json::object();
	inv.SaveToJson(root);

	MaterialsInventory loaded;
	loaded.LoadFromJson(root);
	CHECK(loaded.Get("deuterium_slush") == 200);
	CHECK(loaded.GetConsumable("overdrive_boost_cell") == 2);
	CHECK(loaded.Get("rare_isotopes") == 0);
}

TEST_CASE("SublightBooster state machine, tuning multipliers, overheat, and Boost Cell overdrive")
{
	SublightBooster stock;
	double accelMult = 0.0;

	// Stock boost engages and drains capacitor + builds heat
	stock.StepState(1.0f, true, true, accelMult);
	CHECK(stock.IsActive());
	CHECK(accelMult == doctest::Approx(1.0));
	CHECK(stock.GetCapacitor() < 1.0f);
	CHECK(stock.GetHeat() > 0.0f);

	// Releasing boost allows cooldown and recharge after delay
	const float capBefore = stock.GetCapacitor();
	const float heatBefore = stock.GetHeat();
	stock.StepState(1.5f, false, true, accelMult);
	CHECK(!stock.IsActive());
	CHECK(accelMult == 0.0);
	CHECK(stock.GetCapacitor() > capBefore);
	CHECK(stock.GetHeat() < heatBefore);

	// Overheating latches until heat cools below OVERHEAT_CLEAR_THRESHOLD
	SublightBooster hot;
	for (int i = 0; i < 6; ++i) {
		hot.StepState(1.0f, true, true, accelMult);
	}
	CHECK(hot.IsOverheated());
	CHECK(!hot.IsActive());

	// TriggerBoostCell clears overheat, refills cap, and grants overdrive
	CHECK(hot.TriggerBoostCell());
	CHECK(!hot.IsOverheated());
	CHECK(hot.GetCapacitor() == doctest::Approx(1.0f));
	CHECK(hot.GetHeat() == doctest::Approx(0.0f));
	CHECK(hot.GetOverdriveTimer() == doctest::Approx(SublightBooster::OVERDRIVE_DURATION));

	hot.StepState(0.5f, true, true, accelMult);
	CHECK(hot.IsActive());
	CHECK(accelMult == doctest::Approx(SublightBooster::OVERDRIVE_ACCEL_MULT));

	// Boost Longer (longerMult) burns longer; Boost Quicker (quickerMult) yields higher accel & faster recharge
	SublightBooster tuned;
	tuned.SetTuning(1.85f, 1.50f);
	SublightBooster baseline;

	tuned.StepState(1.0f, true, true, accelMult);
	const double tunedAccel = accelMult;
	baseline.StepState(1.0f, true, true, accelMult);
	const double baseAccel = accelMult;

	CHECK(tunedAccel > baseAccel);
	CHECK(tuned.GetCapacitor() > baseline.GetCapacitor());
	CHECK(tuned.GetHeat() < baseline.GetHeat());

	// Tuned sub-light booster acceleration envelope (~300 m/s in 1-2s)
	CHECK(SublightBooster::MIN_ACCEL < SublightBooster::BASE_ACCEL);
	CHECK(SublightBooster::BASE_ACCEL < SublightBooster::MAX_ACCEL);
	const double timeTo300 = 300.0 / SublightBooster::BASE_ACCEL;
	CHECK(timeTo300 >= 1.0);
	CHECK(timeTo300 <= 2.5);
}
