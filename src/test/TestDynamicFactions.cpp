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
	}
}
