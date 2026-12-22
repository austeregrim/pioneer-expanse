// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "doctest.h"
#include "Input.h"
#include "InputBindings.h"
#include "ship/PlayerShipController.h"
#include "ship/SublightBooster.h"

#include <sstream>
#include <string>
#include <string_view>

using namespace InputBindings;

namespace {
	static std::string serialize(const KeyBinding &kb)
	{
		std::ostringstream os;
		os << kb;
		return os.str();
	}
	static std::string serialize(const JoyAxis &ax)
	{
		std::ostringstream os;
		os << ax;
		return os.str();
	}
	static std::string serialize(const Action &act)
	{
		std::ostringstream os;
		os << act;
		return os.str();
	}
	static std::string serialize(const Axis &ax)
	{
		std::ostringstream os;
		os << ax;
		return os.str();
	}
} // namespace

TEST_CASE("Gamepad positional button and axis round-trip serialization")
{
	SUBCASE("Buttons and virtual triggers")
	{
		const GamepadButtonId buttons[] = {
			GamepadButtonId::South, GamepadButtonId::East,
			GamepadButtonId::West, GamepadButtonId::North,
			GamepadButtonId::Select, GamepadButtonId::Start,
			GamepadButtonId::L3, GamepadButtonId::R3,
			GamepadButtonId::L1, GamepadButtonId::R1,
			GamepadButtonId::L2, GamepadButtonId::R2,
			GamepadButtonId::DpadUp, GamepadButtonId::DpadDown,
			GamepadButtonId::DpadLeft, GamepadButtonId::DpadRight,
		};
		for (auto b : buttons) {
			KeyBinding orig = KeyBinding::Gamepad(b);
			const std::string s = serialize(orig);
			CHECK(!s.empty());
			std::string_view sv(s);
			KeyBinding parsed;
			sv >> parsed;
			CHECK(parsed == orig);
		}
	}

	SUBCASE("Canonical positional axes")
	{
		JoyAxis lx = JoyAxis::Gamepad(GamepadAxisId::LeftX, 1);
		JoyAxis lyNeg = JoyAxis::Gamepad(GamepadAxisId::LeftY, -1);
		CHECK(serialize(lx) == "PadLeftX");
		CHECK(serialize(lyNeg) == "-PadLeftY");

		std::string_view sv1("PadRightX");
		JoyAxis p1;
		sv1 >> p1;
		CHECK(p1.IsGamepad());
		CHECK(p1.padAxis == GamepadAxisId::RightX);
		CHECK(p1.direction == 1);

		std::string_view sv2("-PadTriggerLeft");
		JoyAxis p2;
		sv2 >> p2;
		CHECK(p2.IsGamepad());
		CHECK(p2.padAxis == GamepadAxisId::TriggerLeft);
		CHECK(p2.direction == -1);
	}
}

TEST_CASE("Action and Axis coexistence slots preserve legacy configs")
{
	SUBCASE("Legacy 2-arg Action preserves default padBinding")
	{
		Action act({ SDLK_y }, {}, { KeyBinding::Gamepad(GamepadButtonId::South) });
		std::string_view legacy("InputAction(KeyChord(Key121), disabled)");
		legacy >> act;
		CHECK(act.binding.activator.keycode == SDLK_y);
		CHECK(!act.m_padExplicit);
		CHECK(act.padBinding.activator == KeyBinding::Gamepad(GamepadButtonId::South));
	}

	SUBCASE("Explicit 3-arg Action with disabled clears default padBinding")
	{
		Action act({ SDLK_y }, {}, { KeyBinding::Gamepad(GamepadButtonId::South) });
		std::string_view explicitOff("InputAction(KeyChord(Key121), disabled, disabled)");
		explicitOff >> act;
		CHECK(act.m_padExplicit);
		CHECK(!act.padBinding.Enabled());
		CHECK(serialize(act) == "InputAction(KeyChord(Key121), disabled, disabled)");
	}

	SUBCASE("3-arg Action chord round-trips cleanly")
	{
		Action act({ SDLK_n }, {}, { KeyBinding::Gamepad(GamepadButtonId::DpadDown), KeyBinding::Gamepad(GamepadButtonId::East) });
		const std::string s = serialize(act);
		Action parsed;
		std::string_view sv(s);
		sv >> parsed;
		CHECK(parsed.binding.activator.keycode == SDLK_n);
		CHECK(parsed.padBinding.activator == KeyBinding::Gamepad(GamepadButtonId::DpadDown));
		CHECK(parsed.padBinding.modifier1 == KeyBinding::Gamepad(GamepadButtonId::East));
	}

	SUBCASE("Legacy 3-arg Axis preserves default padAxis")
	{
		Axis ax(JoyAxis{}, KeyChord(SDLK_i), KeyChord(SDLK_k));
		ax.WithPad(JoyAxis::Gamepad(GamepadAxisId::LeftY, 1));
		std::string_view legacy("InputAxis(disabled, KeyChord(Key107), KeyChord(Key105))");
		legacy >> ax;
		CHECK(!ax.m_padExplicit);
		CHECK(ax.padAxis.IsGamepad());
		CHECK(ax.padAxis.padAxis == GamepadAxisId::LeftY);
	}

	SUBCASE("6-arg Axis preserves KB + Gamepad coexistence")
	{
		Axis ax(JoyAxis{}, KeyChord(SDLK_i), KeyChord(SDLK_k));
		ax.WithPad(JoyAxis::Gamepad(GamepadAxisId::LeftY, -1));
		const std::string s = serialize(ax);
		Axis parsed;
		std::string_view sv(s);
		sv >> parsed;
		CHECK(parsed.positive.activator.keycode == SDLK_i);
		CHECK(parsed.negative.activator.keycode == SDLK_k);
		CHECK(parsed.padAxis.IsGamepad());
		CHECK(parsed.padAxis.padAxis == GamepadAxisId::LeftY);
		CHECK(parsed.padAxis.direction == -1);
	}
}

TEST_CASE("Virtual analog trigger hysteresis")
{
	CHECK(!Input::Manager::StepTriggerHysteresis(false, 0.0f));
	CHECK(!Input::Manager::StepTriggerHysteresis(false, 0.34f));
	CHECK(Input::Manager::StepTriggerHysteresis(false, 0.35f));
	CHECK(Input::Manager::StepTriggerHysteresis(true, 0.30f)); // held in deadband
	CHECK(Input::Manager::StepTriggerHysteresis(true, 0.26f));
	CHECK(!Input::Manager::StepTriggerHysteresis(true, 0.25f));
}

TEST_CASE("Modifier-agnostic tap-vs-hold chord disambiguation")
{
	Input::Manager mgr(nullptr, nullptr);
	Input::BindingGroup *grp = mgr.GetBindingPage("Test")->GetBindingGroup("Chords");

	auto *soloEast = mgr.AddActionBinding("TestSoloEast", grp, Action({}, {}, { KeyBinding::Gamepad(GamepadButtonId::East) }));
	auto *chordGear = mgr.AddActionBinding("TestChordGear", grp, Action({}, {}, { KeyBinding::Gamepad(GamepadButtonId::DpadDown), KeyBinding::Gamepad(GamepadButtonId::East) }));
	auto *soloL3 = mgr.AddActionBinding("TestSoloL3", grp, Action({}, {}, { KeyBinding::Gamepad(GamepadButtonId::L3) }));
	auto *chordCustom = mgr.AddActionBinding("TestCustomMod", grp, Action({}, {}, { KeyBinding::Gamepad(GamepadButtonId::DpadUp), KeyBinding::Gamepad(GamepadButtonId::L3) }));

	Input::InputFrame frame(&mgr, false, "TestFrame");
	frame.AddAction(soloEast);
	frame.AddAction(chordGear);
	frame.AddAction(soloL3);
	frame.AddAction(chordCustom);
	mgr.AddInputFrame(&frame);

	int eastPressed = 0, eastReleased = 0, gearPressed = 0, l3Pressed = 0, customPressed = 0;
	soloEast->onPressed.connect([&]() { eastPressed++; });
	soloEast->onReleased.connect([&]() { eastReleased++; });
	chordGear->onPressed.connect([&]() { gearPressed++; });
	soloL3->onPressed.connect([&]() { l3Pressed++; });
	chordCustom->onPressed.connect([&]() { customPressed++; });

	const KeyBinding kbEast = KeyBinding::Gamepad(GamepadButtonId::East);
	const KeyBinding kbDown = KeyBinding::Gamepad(GamepadButtonId::DpadDown);
	const KeyBinding kbL3 = KeyBinding::Gamepad(GamepadButtonId::L3);
	const KeyBinding kbUp = KeyBinding::Gamepad(GamepadButtonId::DpadUp);

	SUBCASE("Short solo tap fires 1-frame press+release pulse on release")
	{
		mgr.ProcessBindingTransition(kbEast, Response::Pressed, 1.00);
		mgr.DispatchEvents();
		CHECK(eastPressed == 0); // deferred while held

		mgr.ProcessBindingTransition(kbEast, Response::Released, 1.12);
		mgr.DispatchEvents();
		CHECK(eastPressed == 1);
		CHECK(eastReleased == 1);
	}

	SUBCASE("Chord suppresses solo modifier tap completely")
	{
		mgr.ProcessBindingTransition(kbEast, Response::Pressed, 2.00);
		mgr.DispatchEvents();
		mgr.ProcessBindingTransition(kbDown, Response::Pressed, 2.10);
		mgr.DispatchEvents();
		CHECK(gearPressed == 1);
		CHECK(eastPressed == 0);

		std::string lastId;
		double age = 0.0;
		CHECK(mgr.GetLastChordFired(lastId, age, 2.15));
		CHECK(lastId == "TestChordGear");

		mgr.ProcessBindingTransition(kbDown, Response::Released, 2.18);
		mgr.ProcessBindingTransition(kbEast, Response::Released, 2.22);
		mgr.DispatchEvents();
		CHECK(eastPressed == 0);
	}

	SUBCASE("Long peek-and-release fires nothing")
	{
		mgr.ProcessBindingTransition(kbEast, Response::Pressed, 3.00);
		Input::Manager::HeldChordInfo info;
		CHECK(mgr.GetHeldChordInfo(info, 3.30));
		CHECK(info.modifier == kbEast);
		CHECK(info.holdDuration == doctest::Approx(0.30));
		CHECK(info.slots.size() == 1);
		CHECK(info.slots[0].actionId == "TestChordGear");

		mgr.ProcessBindingTransition(kbEast, Response::Released, 3.55); // > 0.35s tapMaxDuration
		mgr.DispatchEvents();
		CHECK(eastPressed == 0);
		CHECK(gearPressed == 0);
	}

	SUBCASE("Non-face custom modifier (L3) behaves identically")
	{
		mgr.ProcessBindingTransition(kbL3, Response::Pressed, 4.00);
		mgr.DispatchEvents();
		CHECK(l3Pressed == 0);

		mgr.ProcessBindingTransition(kbUp, Response::Pressed, 4.10);
		mgr.DispatchEvents();
		CHECK(customPressed == 1);

		mgr.ProcessBindingTransition(kbUp, Response::Released, 4.15);
		mgr.ProcessBindingTransition(kbL3, Response::Released, 4.18);
		mgr.DispatchEvents();
		CHECK(l3Pressed == 0);
	}
}

TEST_CASE("Sublight boost latch auto-unlatches on exhaustion and overheat")
{
	CHECK(PlayerShipController::StepBoostLatch(true, true, false, false, 0.5f, 0.0f));
	CHECK(!PlayerShipController::StepBoostLatch(true, true, false, false, 0.0f, 0.0f));  // exhausted
	CHECK(PlayerShipController::StepBoostLatch(true, true, false, false, 0.0f, 1.5f));   // overdrive active
	CHECK(!PlayerShipController::StepBoostLatch(true, true, false, true, 0.8f, 0.0f));   // overheated
	CHECK(!PlayerShipController::StepBoostLatch(true, false, false, false, 0.8f, 0.0f)); // not flying (SC/docked)
	CHECK(!PlayerShipController::StepBoostLatch(true, true, true, false, 0.8f, 0.0f));   // autopilot active
}

TEST_CASE("Continuous axis hold buttons are never deferred as chord modifiers")
{
	Input::Manager mgr(nullptr, nullptr);
	Input::BindingGroup *grp = mgr.GetBindingPage("Test")->GetBindingGroup("Throttle");

	auto *speedAxis = mgr.AddAxisBinding("TestSpeedControl", grp,
		Axis().WithPad({}, KeyChord(KeyBinding::Gamepad(GamepadButtonId::R1)), KeyChord(KeyBinding::Gamepad(GamepadButtonId::L1))));
	auto *otherChord = mgr.AddActionBinding("TestL1Chord", grp,
		Action({}, {}, { KeyBinding::Gamepad(GamepadButtonId::R1), KeyBinding::Gamepad(GamepadButtonId::L1) }));

	Input::InputFrame frame(&mgr, false, "TestFrame");
	frame.AddAxis(speedAxis);
	frame.AddAction(otherChord);
	mgr.AddInputFrame(&frame);

	const KeyBinding kbL1 = KeyBinding::Gamepad(GamepadButtonId::L1);
	const KeyBinding kbR1 = KeyBinding::Gamepad(GamepadButtonId::R1);

	mgr.ProcessBindingTransition(kbL1, Response::Pressed, 1.00);
	mgr.DispatchEvents();
	CHECK(speedAxis->padNegative.IsActive());
	CHECK(speedAxis->GetValue() == doctest::Approx(-1.0f));

	mgr.ProcessBindingTransition(kbL1, Response::Released, 1.50);
	mgr.ProcessBindingTransition(kbR1, Response::Pressed, 2.00);
	mgr.DispatchEvents();
	CHECK(speedAxis->padPositive.IsActive());
	CHECK(speedAxis->GetValue() == doctest::Approx(1.0f));
}

TEST_CASE("GetHeldChordInfo reports solo tapActionId alongside hold chord slots")
{
	Input::Manager mgr(nullptr, nullptr);
	Input::BindingGroup *grp = mgr.GetBindingPage("Test")->GetBindingGroup("Targeting");

	auto *tapAct = mgr.AddActionBinding("TestTapAction", grp,
		Action({}, {}, { KeyBinding::Gamepad(GamepadButtonId::South) }));
	auto *holdAct = mgr.AddActionBinding("TestHoldChordAction", grp,
		Action({}, {}, { KeyBinding::Gamepad(GamepadButtonId::DpadLeft), KeyBinding::Gamepad(GamepadButtonId::South) }));

	Input::InputFrame frame(&mgr, false, "TestFrame");
	frame.AddAction(tapAct);
	frame.AddAction(holdAct);
	mgr.AddInputFrame(&frame);

	const KeyBinding kbSouth = KeyBinding::Gamepad(GamepadButtonId::South);
	mgr.ProcessBindingTransition(kbSouth, Response::Pressed, 1.00);

	Input::Manager::HeldChordInfo info;
	CHECK(mgr.GetHeldChordInfo(info, 3.20));
	CHECK(info.modifier == kbSouth);
	CHECK(info.tapActionId == "TestTapAction");
	REQUIRE(info.slots.size() == 1);
	CHECK(info.slots[0].actionId == "TestHoldChordAction");
}
