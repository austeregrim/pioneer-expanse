// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "doctest.h"
#include "Json.h"
#include "galaxy/Factions.h"
#include "galaxy/SystemPath.h"

TEST_CASE("DynamicFactions")
{
	SUBCASE("Faction effective radius delta and elimination clamping")
	{
		FactionsDatabase db(nullptr, "factions");

		Faction *ind = new Faction(nullptr);
		ind->name = "Independent";
		ind->foundingDate = 2900.0;
		ind->expansionRate = 2.0;
		ind->hasHomeworld = false;
		db.AddFaction(ind);

		Faction *rim = new Faction(nullptr);
		rim->name = "Test Rim Pact";
		rim->foundingDate = 3190.0; // base radius = (3200 - 3190) * 1.5 = 15.0 ly
		rim->expansionRate = 1.5;
		rim->hasHomeworld = true;
		rim->homeworld = SystemPath(-2, -26, -26, 0);
		rim->colour = Color(120, 200, 255, 255);
		rim->govtype_weights.push_back(std::make_pair(Polit::GOV_CISLIBDEM, 100));
		rim->govtype_weights_total = 100;
		db.AddFaction(rim);

		CHECK(rim->Radius() == doctest::Approx(15.0));

		// Expanding and contracting with 4.0 ly minimum clamp while active
		REQUIRE(db.AdjustFactionRadius("Test Rim Pact", 3.5));
		CHECK(rim->Radius() == doctest::Approx(18.5));

		REQUIRE(db.AdjustFactionRadius("Test Rim Pact", -50.0));
		CHECK(rim->Radius() == doctest::Approx(4.0));

		// Elimination zeroes effective radius without deleting Faction*
		REQUIRE(db.EliminateFaction("Test Rim Pact"));
		CHECK(rim->IsEliminated());
		CHECK(db.IsFactionEliminated("Test Rim Pact"));
		CHECK(rim->Radius() == doctest::Approx(0.0));
		CHECK(db.GetFaction("Test Rim Pact") == rim);
	}

	SUBCASE("Dynamic splinter creation, overrides, and JSON round-trip")
	{
		FactionsDatabase db(nullptr, "factions");

		Faction *ind = new Faction(nullptr);
		ind->name = "Independent";
		ind->hasHomeworld = false;
		db.AddFaction(ind);

		Faction *empire = new Faction(nullptr);
		empire->name = "Test Empire";
		empire->foundingDate = 3180.0;
		empire->expansionRate = 1.0;
		empire->hasHomeworld = true;
		empire->homeworld = SystemPath(5, 5, 5, 0);
		empire->govtype_weights.push_back(std::make_pair(Polit::GOV_EMPIRERULE, 100));
		empire->govtype_weights_total = 100;
		db.AddFaction(empire);

		const SystemPath rebelWorld(6, 5, 5, 2);
		const Faction *splinter = db.CreateDynamicFaction(
			"Free Horizon Coalition",
			rebelWorld,
			Color(80, 240, 160, 255),
			3.5,
			Polit::GOV_CISLIBDEM,
			"Free Horizon Fleet",
			"Free Horizon Patrol"
		);
		REQUIRE(splinter != nullptr);
		CHECK(splinter->IsDynamic());
		CHECK(splinter->Radius() == doctest::Approx(3.5));

		const SystemPath annexedWorld(7, 5, 5, 1);
		REQUIRE(db.SetSystemFactionOverride(annexedWorld, "Test Empire"));

		auto empireOverrides = db.GetOverriddenSystemsForFaction("Test Empire");
		REQUIRE(empireOverrides.size() == 1);
		CHECK(empireOverrides[0].IsSameSystem(annexedWorld));

		REQUIRE(db.AdjustFactionRadius("Test Empire", 2.0));
		REQUIRE(db.EliminateFaction("Test Empire"));

		// Overrides belonging to eliminated faction revert cleanly to Independent
		CHECK(db.GetOverriddenSystemsForFaction("Test Empire").empty());
		CHECK(db.GetOverriddenSystemsForFaction("Independent").size() == 1);

		Json saved = Json::object();
		db.ToJson(saved);

		// Restore into a fresh FactionsDatabase containing the same static factions
		FactionsDatabase db2(nullptr, "factions");
		Faction *ind2 = new Faction(nullptr);
		ind2->name = "Independent";
		ind2->hasHomeworld = false;
		db2.AddFaction(ind2);

		Faction *empire2 = new Faction(nullptr);
		empire2->name = "Test Empire";
		empire2->foundingDate = 3180.0;
		empire2->expansionRate = 1.0;
		empire2->hasHomeworld = true;
		empire2->homeworld = SystemPath(5, 5, 5, 0);
		empire2->govtype_weights.push_back(std::make_pair(Polit::GOV_EMPIRERULE, 100));
		empire2->govtype_weights_total = 100;
		db2.AddFaction(empire2);

		db2.FromJson(saved);

		CHECK(db2.IsFactionEliminated("Test Empire"));
		const Faction *restoredSplinter = db2.GetFaction("Free Horizon Coalition");
		REQUIRE(restoredSplinter != nullptr);
		CHECK(restoredSplinter->IsValid());
		CHECK(restoredSplinter->IsDynamic());
		CHECK(restoredSplinter->Radius() == doctest::Approx(3.5));
		CHECK(db2.GetOverriddenSystemsForFaction("Free Horizon Coalition").size() == 1);
		CHECK(db2.GetOverriddenSystemsForFaction("Independent").size() == 1);

		// Two-tier hierarchy persistence & reset
		REQUIRE(db2.SetFactionHierarchy("Test Empire", true, ""));
		REQUIRE(db2.GetFaction("Test Empire")->IsMajor());
		const Faction *nestedMinor = db2.CreateDynamicFaction(
			"Border Vassal",
			SystemPath(5, 6, 5, 0),
			Color(150, 180, 220, 255),
			4.0,
			Polit::GOV_CISLIBDEM,
			"Vassal Guard",
			"Vassal Patrol",
			false,
			"Test Empire"
		);
		REQUIRE(nestedMinor != nullptr);
		CHECK(!nestedMinor->IsMajor());
		CHECK(nestedMinor->GetParentFaction() == "Test Empire");

		// ResetDynamicState restores static factions, clears overrides/deltas/hierarchy, and retires dynamic factions
		db2.ResetDynamicState();
		CHECK(!db2.IsFactionEliminated("Test Empire"));
		CHECK(db2.GetFaction("Test Empire")->Radius() == doctest::Approx(20.0));
		CHECK(db2.GetFaction("Test Empire")->GetParentFaction().empty());
		CHECK(!db2.GetFaction("Free Horizon Coalition")->IsValid());
		CHECK(!db2.GetFaction("Border Vassal")->IsValid());
		CHECK(db2.GetOverriddenSystemsForFaction("Independent").empty());
	}

	SUBCASE("Constructed stations registry, elimination transfer, JSON round-trip, and reset")
	{
		FactionsDatabase db(nullptr, "factions");

		Faction *ind = new Faction(nullptr);
		ind->name = "Independent";
		ind->hasHomeworld = false;
		db.AddFaction(ind);

		Faction *pioneer = new Faction(nullptr);
		pioneer->name = "Test Pioneers";
		pioneer->foundingDate = 3185.0;
		pioneer->expansionRate = 1.0;
		pioneer->hasHomeworld = true;
		pioneer->homeworld = SystemPath(3, 4, -2, 0);
		pioneer->govtype_weights.push_back(std::make_pair(Polit::GOV_CISLIBDEM, 100));
		pioneer->govtype_weights_total = 100;
		db.AddFaction(pioneer);

		const SystemPath frontierSys(4, 4, -2, 1, 5);
		FactionsDatabase::ConstructedStationRecord orbRec;
		orbRec.systemPath = frontierSys;
		orbRec.parentBodyIndex = 2;
		orbRec.stationType = "orbital";
		orbRec.modelName = "orbital_station_outpost";
		orbRec.stationName = "Kepler Observatory";
		orbRec.ownerFaction = "Test Pioneers";
		orbRec.createdTime = 123456.0;

		REQUIRE(db.RegisterConstructedStation(orbRec));
		// Duplicate station name in the same system is rejected
		CHECK(!db.RegisterConstructedStation(orbRec));

		FactionsDatabase::ConstructedStationRecord surfRec;
		surfRec.systemPath = frontierSys.SystemOnly();
		surfRec.parentBodyIndex = 3;
		surfRec.stationType = "surface";
		surfRec.modelName = "";
		surfRec.stationName = "New Haven Landing";
		surfRec.ownerFaction = "Test Pioneers";
		surfRec.createdTime = 234567.0;
		REQUIRE(db.RegisterConstructedStation(surfRec));

		CHECK(db.HasConstructedStations(frontierSys));
		CHECK(db.GetConstructedStationsForSystem(frontierSys).size() == 2);
		CHECK(db.GetAllConstructedStations().size() == 2);
		CHECK(db.GetOverriddenSystemsForFaction("Test Pioneers").size() == 1);

		Json saved = Json::object();
		db.ToJson(saved);

		// Eliminating owner transfers constructed stations to Independent
		REQUIRE(db.EliminateFaction("Test Pioneers"));
		auto afterElim = db.GetConstructedStationsForSystem(frontierSys);
		REQUIRE(afterElim.size() == 2);
		CHECK(afterElim[0].ownerFaction == "Independent");
		CHECK(afterElim[1].ownerFaction == "Independent");

		// JSON round-trip into a fresh FactionsDatabase
		FactionsDatabase db2(nullptr, "factions");
		Faction *ind2 = new Faction(nullptr);
		ind2->name = "Independent";
		ind2->hasHomeworld = false;
		db2.AddFaction(ind2);

		Faction *pioneer2 = new Faction(nullptr);
		pioneer2->name = "Test Pioneers";
		pioneer2->foundingDate = 3185.0;
		pioneer2->expansionRate = 1.0;
		pioneer2->hasHomeworld = true;
		pioneer2->homeworld = SystemPath(3, 4, -2, 0);
		pioneer2->govtype_weights.push_back(std::make_pair(Polit::GOV_CISLIBDEM, 100));
		pioneer2->govtype_weights_total = 100;
		db2.AddFaction(pioneer2);

		db2.FromJson(saved);
		CHECK(db2.HasConstructedStations(frontierSys));
		auto restored = db2.GetConstructedStationsForSystem(frontierSys);
		REQUIRE(restored.size() == 2);
		CHECK(restored[0].stationName == "Kepler Observatory");
		CHECK(restored[0].modelName == "orbital_station_outpost");
		CHECK(restored[0].stationType == "orbital");
		CHECK(restored[0].parentBodyIndex == 2);
		CHECK(restored[0].ownerFaction == "Test Pioneers");
		CHECK(restored[0].createdTime == doctest::Approx(123456.0));
		CHECK(restored[1].stationName == "New Haven Landing");
		CHECK(restored[1].stationType == "surface");
		CHECK(restored[1].parentBodyIndex == 3);

		db2.ResetDynamicState();
		CHECK(!db2.HasConstructedStations(frontierSys));
		CHECK(db2.GetAllConstructedStations().empty());
	}
}
