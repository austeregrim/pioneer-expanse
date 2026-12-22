// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "InputBindings.h"
#include "Input.h"
#include <SDL_events.h>
#include <SDL_gamecontroller.h>
#include <SDL_joystick.h>
#include "utils.h"

#include <ostream>
#include <regex>

using namespace InputBindings;

namespace Input {
	int JoystickFromGUIDString(const std::string &guid);
	std::string JoystickGUIDString(int joystickID);
} // namespace Input

const char *InputBindings::GamepadButtonToString(GamepadButtonId btn)
{
	switch (btn) {
	case GamepadButtonId::South: return "PadSouth";
	case GamepadButtonId::East: return "PadEast";
	case GamepadButtonId::West: return "PadWest";
	case GamepadButtonId::North: return "PadNorth";
	case GamepadButtonId::Select: return "PadSelect";
	case GamepadButtonId::Start: return "PadStart";
	case GamepadButtonId::L3: return "PadL3";
	case GamepadButtonId::R3: return "PadR3";
	case GamepadButtonId::L1: return "PadL1";
	case GamepadButtonId::R1: return "PadR1";
	case GamepadButtonId::DpadUp: return "PadDpadUp";
	case GamepadButtonId::DpadDown: return "PadDpadDown";
	case GamepadButtonId::DpadLeft: return "PadDpadLeft";
	case GamepadButtonId::DpadRight: return "PadDpadRight";
	case GamepadButtonId::L2: return "PadL2";
	case GamepadButtonId::R2: return "PadR2";
	default: return "";
	}
}

GamepadButtonId InputBindings::GamepadButtonFromString(std::string_view str)
{
	if (str == "PadSouth") return GamepadButtonId::South;
	if (str == "PadEast") return GamepadButtonId::East;
	if (str == "PadWest") return GamepadButtonId::West;
	if (str == "PadNorth") return GamepadButtonId::North;
	if (str == "PadSelect") return GamepadButtonId::Select;
	if (str == "PadStart") return GamepadButtonId::Start;
	if (str == "PadL3") return GamepadButtonId::L3;
	if (str == "PadR3") return GamepadButtonId::R3;
	if (str == "PadL1") return GamepadButtonId::L1;
	if (str == "PadR1") return GamepadButtonId::R1;
	if (str == "PadDpadUp") return GamepadButtonId::DpadUp;
	if (str == "PadDpadDown") return GamepadButtonId::DpadDown;
	if (str == "PadDpadLeft") return GamepadButtonId::DpadLeft;
	if (str == "PadDpadRight") return GamepadButtonId::DpadRight;
	if (str == "PadL2") return GamepadButtonId::L2;
	if (str == "PadR2") return GamepadButtonId::R2;
	return GamepadButtonId::Invalid;
}

GamepadButtonId InputBindings::GamepadButtonFromSDL(int sdlControllerButton)
{
	switch (sdlControllerButton) {
	case SDL_CONTROLLER_BUTTON_A: return GamepadButtonId::South;
	case SDL_CONTROLLER_BUTTON_B: return GamepadButtonId::East;
	case SDL_CONTROLLER_BUTTON_X: return GamepadButtonId::West;
	case SDL_CONTROLLER_BUTTON_Y: return GamepadButtonId::North;
	case SDL_CONTROLLER_BUTTON_BACK: return GamepadButtonId::Select;
	case SDL_CONTROLLER_BUTTON_START: return GamepadButtonId::Start;
	case SDL_CONTROLLER_BUTTON_LEFTSTICK: return GamepadButtonId::L3;
	case SDL_CONTROLLER_BUTTON_RIGHTSTICK: return GamepadButtonId::R3;
	case SDL_CONTROLLER_BUTTON_LEFTSHOULDER: return GamepadButtonId::L1;
	case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: return GamepadButtonId::R1;
	case SDL_CONTROLLER_BUTTON_DPAD_UP: return GamepadButtonId::DpadUp;
	case SDL_CONTROLLER_BUTTON_DPAD_DOWN: return GamepadButtonId::DpadDown;
	case SDL_CONTROLLER_BUTTON_DPAD_LEFT: return GamepadButtonId::DpadLeft;
	case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: return GamepadButtonId::DpadRight;
	default: return GamepadButtonId::Invalid;
	}
}

const char *InputBindings::GamepadAxisToString(GamepadAxisId axis)
{
	switch (axis) {
	case GamepadAxisId::LeftX: return "PadLeftX";
	case GamepadAxisId::LeftY: return "PadLeftY";
	case GamepadAxisId::RightX: return "PadRightX";
	case GamepadAxisId::RightY: return "PadRightY";
	case GamepadAxisId::TriggerLeft: return "PadTriggerLeft";
	case GamepadAxisId::TriggerRight: return "PadTriggerRight";
	default: return "";
	}
}

GamepadAxisId InputBindings::GamepadAxisFromString(std::string_view str)
{
	if (str == "PadLeftX") return GamepadAxisId::LeftX;
	if (str == "PadLeftY") return GamepadAxisId::LeftY;
	if (str == "PadRightX") return GamepadAxisId::RightX;
	if (str == "PadRightY") return GamepadAxisId::RightY;
	if (str == "PadTriggerLeft") return GamepadAxisId::TriggerLeft;
	if (str == "PadTriggerRight") return GamepadAxisId::TriggerRight;
	return GamepadAxisId::Invalid;
}

GamepadAxisId InputBindings::GamepadAxisFromSDL(int sdlControllerAxis)
{
	switch (sdlControllerAxis) {
	case SDL_CONTROLLER_AXIS_LEFTX: return GamepadAxisId::LeftX;
	case SDL_CONTROLLER_AXIS_LEFTY: return GamepadAxisId::LeftY;
	case SDL_CONTROLLER_AXIS_RIGHTX: return GamepadAxisId::RightX;
	case SDL_CONTROLLER_AXIS_RIGHTY: return GamepadAxisId::RightY;
	case SDL_CONTROLLER_AXIS_TRIGGERLEFT: return GamepadAxisId::TriggerLeft;
	case SDL_CONTROLLER_AXIS_TRIGGERRIGHT: return GamepadAxisId::TriggerRight;
	default: return GamepadAxisId::Invalid;
	}
}

// Helper function to early-out in Matches()
Response MatchType(const KeyBinding &k, const SDL_Event &ev)
{
	using Type = KeyBinding::Type;

	bool p = false;
	bool r = false;

	switch (k.type) {
	case Type::Disabled:
		return Response::Ignored;
	case Type::KeyboardKey:
		p = ev.type == SDL_KEYDOWN;
		r = ev.type == SDL_KEYUP;
		break;
	case Type::JoystickButton:
		p = ev.type == SDL_JOYBUTTONDOWN;
		r = ev.type == SDL_JOYBUTTONUP;
		break;
	case Type::JoystickHat:
		if (ev.type == SDL_JOYHATMOTION) {
			p = (ev.jhat.value & k.joystick.button) == k.joystick.button;
			r = !p;
		}
		break;
	case Type::MouseButton:
		p = ev.type == SDL_MOUSEBUTTONDOWN;
		r = ev.type == SDL_MOUSEBUTTONUP;
		break;
	case Type::GamepadButton:
		p = ev.type == SDL_CONTROLLERBUTTONDOWN;
		r = ev.type == SDL_CONTROLLERBUTTONUP;
		break;
	}

	return p ? Response::Pressed : r ? Response::Released : Response::Ignored;
}

Response KeyBinding::Matches(const SDL_Event &ev) const
{
	Response r = MatchType(*this, ev);
	if (r == Response::Ignored)
		return r;

	if (type == Type::KeyboardKey) {
		return (ev.key.keysym.sym == keycode) ? r : Response::Ignored;
	} else if (type == Type::JoystickButton) {
		bool cond = (joystick.id == Input::JoystickFromID(ev.jbutton.which) && joystick.button == ev.jbutton.button);
		return cond ? r : Response::Ignored;
	} else if (type == Type::JoystickHat) {
		bool cond = (joystick.id == Input::JoystickFromID(ev.jhat.which) && joystick.hat == ev.jhat.hat);
		return cond ? r : Response::Ignored;
	} else if (type == Type::MouseButton) {
		return (mouse.button == ev.button.button) ? r : Response::Ignored;
	} else if (type == Type::GamepadButton) {
		return (GamepadButtonFromSDL(ev.cbutton.button) == padButton) ? r : Response::Ignored;
	}

	return Response::Ignored;
}

bool KeyBinding::operator==(const KeyBinding &rhs) const
{
	if (type != rhs.type)
		return false;

	if (type == Type::KeyboardKey)
		return keycode == rhs.keycode;
	else if (type == Type::JoystickButton)
		return joystick.id == rhs.joystick.id && joystick.button == rhs.joystick.button;
	else if (type == Type::JoystickHat)
		return joystick.id == rhs.joystick.id && joystick.hat == rhs.joystick.hat && joystick.button == rhs.joystick.button;
	else if (type == Type::MouseButton)
		return mouse.button == rhs.mouse.button;
	else if (type == Type::GamepadButton)
		return padButton == rhs.padButton;
	else
		return true;
}

#define ret_if_different(val) \
	if (val != rhs.val) return val < rhs.val
bool KeyBinding::operator<(const KeyBinding &rhs) const
{
	ret_if_different(type);

	switch (type) {
	case Type::KeyboardKey:
		ret_if_different(keycode);
		break;
	case Type::JoystickButton:
		ret_if_different(joystick.id);
		ret_if_different(joystick.button);
		break;
	case Type::JoystickHat:
		ret_if_different(joystick.id);
		ret_if_different(joystick.hat);
		ret_if_different(joystick.button);
		break;
	case Type::MouseButton:
		ret_if_different(mouse.button);
		break;
	case Type::GamepadButton:
		ret_if_different(padButton);
		break;
	default:
		break;
	}
	// apparently they are the same
	return false;
}
#undef ret_if_different

Action &Action::operator=(const Action &rhs)
{
	binding = rhs.binding;
	binding2 = rhs.binding2;
	padBinding = rhs.padBinding;
	m_padExplicit = rhs.m_padExplicit;
	return *this;
}

Axis &Axis::operator=(const Axis &rhs)
{
	axis = rhs.axis;
	positive = rhs.positive;
	negative = rhs.negative;
	padAxis = rhs.padAxis;
	padPositive = rhs.padPositive;
	padNegative = rhs.padNegative;
	m_padExplicit = rhs.m_padExplicit;
	return *this;
}

// ============================================================================
//
// Config Loading
//
// ============================================================================

using smatch = std::match_results<std::string_view::const_iterator>;
static std::regex disabled_matcher("^disabled", std::regex::icase);

// Handle the fiddly bits of matching a regex and advancing the beginning of a string
bool consumeMatch(std::string_view &str, smatch &match_results, std::regex &reg)
{
	if (!std::regex_search(str.cbegin(), str.cend(), match_results, reg))
		return false;

	str.remove_prefix(std::distance(str.cbegin(), match_results[0].second));
	return true;
}

// Key54 | JoyGUID/B3 JoyGUID/H4/2 | Mouse5 | PadSouth
std::string_view &InputBindings::operator>>(std::string_view &str, KeyBinding &out)
{
	static std::regex key_matcher("^Key(\\d+)");
	static std::regex joystick_matcher("^Joy([^/]{32})");
	static std::regex joystick_button("^/B(\\d+)");
	static std::regex joystick_hat("^/H(\\d+)/(\\d+)");
	static std::regex mouse_matcher("^Mouse(\\d+)");
	static std::regex pad_matcher("^Pad([A-Za-z0-9]+)");

	const auto begin = str.cbegin();
	const auto end = str.cend();

	smatch match_results;
	if (std::regex_search(begin, end, match_results, key_matcher)) {
		out.type = KeyBinding::Type::KeyboardKey;
		out.keycode = std::stoi(match_results[1]);
	} else if (std::regex_search(begin, end, match_results, pad_matcher)) {
		const std::string token = match_results[0].str();
		const GamepadButtonId id = GamepadButtonFromString(token);
		if (id != GamepadButtonId::Invalid) {
			out.type = KeyBinding::Type::GamepadButton;
			out.padButton = id;
		} else {
			out.type = KeyBinding::Type::Disabled;
		}
	} else if (std::regex_search(begin, end, match_results, joystick_matcher)) {
		out.joystick.id = Input::JoystickFromGUIDString(match_results[1]);
		const auto start = match_results[0].second;
		if (std::regex_search(start, end, match_results, joystick_button)) {
			out.type = KeyBinding::Type::JoystickButton;
			out.joystick.button = std::stoi(match_results[1]);
			out.joystick.hat = 0;
		} else if (std::regex_search(start, end, match_results, joystick_hat)) {
			out.type = KeyBinding::Type::JoystickHat;
			out.joystick.hat = std::stoi(match_results[1]);
			out.joystick.button = std::stoi(match_results[2]);
		}
	} else if (std::regex_search(begin, end, match_results, mouse_matcher)) {
		out.type = KeyBinding::Type::MouseButton;
		out.mouse.button = std::stoi(match_results[1]);
	} else {
		out.type = KeyBinding::Type::Disabled;
		std::regex_search(begin, end, match_results, disabled_matcher);
	}

	if (!match_results.empty())
		str.remove_prefix(std::distance(begin, match_results[0].second));

	return str;
}

std::ostream &InputBindings::operator<<(std::ostream &str, const KeyBinding &in)
{
	switch (in.type) {
	case KeyBinding::Type::KeyboardKey:
		return str << "Key" << in.keycode;
	case KeyBinding::Type::JoystickButton:
		return str << "Joy" << Input::JoystickGUIDString(in.joystick.id)
				   << "/B" << int(in.joystick.button);
	case KeyBinding::Type::JoystickHat:
		return str << "Joy" << Input::JoystickGUIDString(in.joystick.id)
				   << "/H" << int(in.joystick.hat) << "/" << int(in.joystick.button);
	case KeyBinding::Type::MouseButton:
		return str << "Mouse" << int(in.mouse.button);
	case KeyBinding::Type::GamepadButton:
		return str << GamepadButtonToString(in.padButton);
	default:
		return str;
	}
}

// Match [-]JoyGUID/A4 | [-]PadLeftX
std::string_view &InputBindings::operator>>(std::string_view &str, JoyAxis &out)
{
	static std::regex joy_matcher("^Joy([^/]{32})/A(\\d+)");
	static std::regex pad_axis_matcher("^Pad(LeftX|LeftY|RightX|RightY|TriggerLeft|TriggerRight)");
	auto begin = str.cbegin();

	bool reverse = !str.empty() && str[0] == '-';
	if (reverse)
		++begin;

	smatch match_results;
	if (std::regex_search(begin, str.cend(), match_results, pad_axis_matcher)) {
		const GamepadAxisId id = GamepadAxisFromString(match_results[0].str());
		if (id != GamepadAxisId::Invalid) {
			out.padAxis = id;
			out.joystickId = 0;
			out.axis = 0;
			out.direction = reverse ? -1 : 1;
		} else {
			out.padAxis = GamepadAxisId::Invalid;
			out.direction = 0;
		}
	} else if (std::regex_search(begin, str.cend(), match_results, joy_matcher)) {
		out.padAxis = GamepadAxisId::Invalid;
		out.joystickId = Input::JoystickFromGUIDString(match_results[1]);
		out.axis = std::stoi(match_results[2]);
		out.direction = reverse ? -1 : 1;
	} else {
		out.padAxis = GamepadAxisId::Invalid;
		std::regex_search(str.cbegin(), str.cend(), match_results, std::regex("^disabled"));
		out.direction = 0;
	}

	if (!match_results.empty())
		str.remove_prefix(std::distance(str.cbegin(), match_results[0].second));

	return str;
}

// [-]JoyGUID/A4 | [-]PadLeftX
std::ostream &InputBindings::operator<<(std::ostream &str, const JoyAxis &in)
{
	if (!in.Enabled())
		return str << "disabled";

	if (in.IsGamepad())
		return str << (in.direction < 0 ? "-" : "") << GamepadAxisToString(in.padAxis);

	return str << (in.direction < 0 ? "-Joy" : "Joy")
			   << Input::JoystickGUIDString(in.joystickId)
			   << "/A" << int(in.axis);
}

// find a close paren, copy str into ret str, and return retstr
std::string_view &findCloseParen(std::string_view &str, std::string_view &retstr, smatch &match_results)
{
	if (std::regex_search(str.cbegin(), str.cend(), match_results, std::regex("\\)")))
		str.remove_prefix(std::distance(str.cbegin(), match_results[0].second));

	retstr = str;
	return retstr;
}

// Parse KeyChord(Key53 + JoyGUID/B3 + Mouse1) | KeyChord(PadDpadUp + PadSouth)
std::string_view &InputBindings::operator>>(std::string_view &str, KeyChord &out)
{
	static std::regex key_chord("^KeyChord\\(\\s*");
	static std::regex plus_sign("^\\s*\\+\\s*");
	smatch match_results;

	if (consumeMatch(str, match_results, disabled_matcher)) {
		out = KeyBinding{};
		return str;
	}

	std::string_view iterstr = str;
	if (!consumeMatch(iterstr, match_results, key_chord))
		return str;

	iterstr >> out.activator;
	if (!out.activator.Enabled() || !consumeMatch(iterstr, match_results, plus_sign))
		return findCloseParen(iterstr, str, match_results);

	iterstr >> out.modifier1;
	if (!out.modifier1.Enabled() || !consumeMatch(iterstr, match_results, plus_sign))
		return findCloseParen(iterstr, str, match_results);

	iterstr >> out.modifier2;

	return findCloseParen(iterstr, str, match_results);
}

std::ostream &InputBindings::operator<<(std::ostream &str, const KeyChord &in)
{
	if (!in.Enabled())
		return str << "disabled";

	str << "KeyChord(" << in.activator;
	if (in.modifier1.Enabled()) {
		str << " + " << in.modifier1;
		if (in.modifier2.Enabled())
			str << " + " << in.modifier2;
	}
	str << ")";

	return str;
}

// Parse 3-arg legacy InputAxis(axis, neg, pos) OR 6-arg InputAxis(axis, neg, pos, padAxis, padNeg, padPos)
std::string_view &InputBindings::operator>>(std::string_view &str, Axis &out)
{
	static std::regex input_axis("^InputAxis\\(\\s*");
	static std::regex comma_sep("^\\s*,\\s*");
	smatch match_results;

	auto iterstr = str;
	if (!consumeMatch(iterstr, match_results, input_axis))
		return str;
	iterstr >> out.axis;

	if (!consumeMatch(iterstr, match_results, comma_sep))
		return findCloseParen(iterstr, str, match_results);
	iterstr >> out.negative;

	if (!consumeMatch(iterstr, match_results, comma_sep))
		return findCloseParen(iterstr, str, match_results);
	iterstr >> out.positive;

	// Optional gamepad coexistence fields (preserve defaults on legacy 3-arg configs)
	if (!consumeMatch(iterstr, match_results, comma_sep))
		return findCloseParen(iterstr, str, match_results);
	out.m_padExplicit = true;
	iterstr >> out.padAxis;

	if (!consumeMatch(iterstr, match_results, comma_sep))
		return findCloseParen(iterstr, str, match_results);
	iterstr >> out.padNegative;

	if (!consumeMatch(iterstr, match_results, comma_sep))
		return findCloseParen(iterstr, str, match_results);
	iterstr >> out.padPositive;

	return findCloseParen(iterstr, str, match_results);
}

std::ostream &InputBindings::operator<<(std::ostream &str, const Axis &in)
{
	str << "InputAxis(" << in.axis << ", " << in.negative << ", " << in.positive;
	if (in.m_padExplicit || in.padAxis.Enabled() || in.padPositive.Enabled() || in.padNegative.Enabled()) {
		str << ", " << in.padAxis << ", " << in.padNegative << ", " << in.padPositive;
	}
	return str << ")";
}

// Parse 2-arg legacy InputAction(b1, b2) OR 3-arg InputAction(b1, b2, padBinding)
std::string_view &InputBindings::operator>>(std::string_view &str, Action &out)
{
	static std::regex input_action("^InputAction\\(\\s*");
	static std::regex comma_sep("^\\s*,\\s*");
	smatch match_results;

	auto iterstr = str;
	if (!consumeMatch(iterstr, match_results, input_action))
		return str;
	iterstr >> out.binding;

	if (!consumeMatch(iterstr, match_results, comma_sep))
		return findCloseParen(iterstr, str, match_results);
	iterstr >> out.binding2;

	// Optional gamepad coexistence slot (preserve defaults on legacy 2-arg configs)
	if (!consumeMatch(iterstr, match_results, comma_sep))
		return findCloseParen(iterstr, str, match_results);
	out.m_padExplicit = true;
	iterstr >> out.padBinding;

	return findCloseParen(iterstr, str, match_results);
}

std::ostream &InputBindings::operator<<(std::ostream &str, const Action &in)
{
	str << "InputAction(" << in.binding << ", " << in.binding2;
	if (in.m_padExplicit || in.padBinding.Enabled()) {
		str << ", " << in.padBinding;
	}
	return str << ")";
}
