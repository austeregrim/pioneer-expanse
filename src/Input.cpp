// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "Input.h"
#include "AnimationCurves.h"
#include "GameConfig.h"
#include "InputBindings.h"
#include "Pi.h"
#include "utils.h"

#include <SDL.h>
#include <SDL_events.h>
#include <SDL_gamecontroller.h>
#include <SDL_joystick.h>
#include <SDL_mouse.h>
#include <SDL_timer.h>

#include <algorithm>
#include <array>
#include <regex>
#include <unordered_set>
#include <sstream>
#include <type_traits>

using namespace Input;

static const char *s_InputIniSection = "Input";

namespace Input {
	std::vector<sigc::slot<void, Input::Manager *>> *m_registrations;

	std::vector<sigc::slot<void, Input::Manager *>> &GetBindingRegistration()
	{
		return *m_registrations;
	}

	bool AddBindingRegistrar(sigc::slot<void, Input::Manager *> &&fn)
	{
		static std::vector<sigc::slot<void, Input::Manager *>> registrations;
		m_registrations = &registrations;

		registrations.push_back(fn);
		return true;
	}
} // namespace Input

/*

	STATIC JOYSTICK HANDLING

*/

namespace Input {
	// mapping SDL instance ID of joystick to internal ID
	std::vector<uint32_t> m_joyIDs;
	std::vector<JoystickInfo> m_joysticks;

	InputBindings::Action nullAction;
	InputBindings::Axis nullAxis;
} // namespace Input

std::string Input::JoystickName(int joystick)
{
	return m_joysticks[joystick].name;
}

std::string Input::JoystickGUIDString(int joystick)
{
	const int guidBufferLen = 33; // as documented by SDL
	char guidBuffer[guidBufferLen];

	SDL_JoystickGetGUIDString(m_joysticks[joystick].guid, guidBuffer, guidBufferLen);
	return std::string(guidBuffer);
}

// convenience version of JoystickFromGUID below that handles the string mangling.
int Input::JoystickFromGUIDString(const std::string &guid)
{
	return JoystickFromGUIDString(guid.c_str());
}

// convenience version of JoystickFromGUID below that handles the string mangling.
int Input::JoystickFromGUIDString(const char *guid)
{
	return JoystickFromGUID(SDL_JoystickGetGUIDFromString(guid));
}

// return the internal ID of the stated joystick guid.
// returns -1 if we couldn't find the joystick in question.
int Input::JoystickFromGUID(SDL_JoystickGUID guid)
{
	const int guidLength = 16; // as defined
	for (unsigned i = 0; i < m_joysticks.size(); ++i) {
		auto &state = m_joysticks[i];
		if (0 == memcmp(state.guid.data, guid.data, guidLength)) {
			return i;
		}
	}
	return -1;
}

int Input::JoystickFromID(SDL_JoystickID id)
{
	assert(id >= 0 && "this ID means no joystick");
	assert(static_cast<unsigned>(id) < m_joyIDs.size() && "there is no internal ID for this SDL ID");
	return m_joyIDs[id];
}

SDL_JoystickGUID Input::JoystickGUID(int joystick)
{
	return m_joysticks[joystick].guid;
}

static std::string saveAxisConfig(const Input::JoystickInfo::Axis &axis)
{
	return fmt::format("DZ{:.2f} CV{:.2f}{}", axis.deadzone, axis.curve, (axis.zeroToOne ? " Half" : ""));
}

static void loadAxisConfig(const std::string &str, Input::JoystickInfo::Axis &outAxis)
{
	std::regex matcher("DZ([\\d\\.]+)\\s*(?:CV(-?[\\d\\.]+))?\\s*(Half)?", std::regex::icase);
	std::smatch match_results;
	if (std::regex_search(str, match_results, matcher)) {
		outAxis.deadzone = std::stof(match_results[1].str());
		outAxis.curve = match_results[2].matched ? std::stof(match_results[2].str()) : 1.0;
		outAxis.zeroToOne = match_results[3].matched;
	}
	outAxis.value = 0;
}

static JoystickInfo loadJoystick(SDL_Joystick *joystick, const IniConfig *config)
{
	JoystickInfo state;
	state.joystick = joystick;
	state.name = SDL_JoystickName(state.joystick);
	state.guid = SDL_JoystickGetGUID(state.joystick);
	state.axes.resize(SDL_JoystickNumAxes(state.joystick));
	state.buttons.resize(SDL_JoystickNumButtons(state.joystick));
	state.hats.resize(SDL_JoystickNumHats(state.joystick));

	std::array<char, 33> joystickGUIDName;
	SDL_JoystickGetGUIDString(state.guid, joystickGUIDName.data(), joystickGUIDName.size());
	Log::Info("Found joystick '{}' (GUID: {})\n", SDL_JoystickName(state.joystick), joystickGUIDName.data());
	Log::Info("  - {} axes, {} buttons, {} hats\n", state.axes.size(), state.buttons.size(), state.hats.size());

	std::string joystickName = "Joystick." + std::string(joystickGUIDName.data());

	for (size_t i = 0; i < state.axes.size(); i++) {
		std::string axisName = "Axis" + std::to_string(i);
		if (!config->HasEntry(joystickName, axisName)) {
			state.axes[i] = JoystickInfo::Axis {};
			continue;
		}

		loadAxisConfig(config->String(joystickName, axisName, ""), state.axes[i]);
		Log::Info("  - axis {}: deadzone {:.2f}, curve: {:.2f}, half-axis mode: {}\n",
			i, state.axes[i].deadzone, state.axes[i].curve, state.axes[i].zeroToOne);
	}
	return state;
}

void Input::SaveJoystickConfig(uint32_t joystick, IniConfig *config)
{
	if (joystick > GetJoysticks().size())
		return;

	JoystickInfo &state = GetJoysticks()[joystick];

	std::array<char, 33> joystickGUIDName;
	SDL_JoystickGetGUIDString(state.guid, joystickGUIDName.data(), joystickGUIDName.size());

	std::string joystickName = "Joystick." + std::string(joystickGUIDName.data());
	config->SetString(joystickName, "Name", state.name);

	for (size_t i = 0; i < state.axes.size(); i++) {
		std::string axisName = "Axis" + std::to_string(i);
		config->SetString(joystickName, axisName, saveAxisConfig(state.axes[i]));
	}
}

void Input::AddJoystickID(SDL_JoystickID sdl_id, uint32_t internal_id)
{
	assert(sdl_id < 1000 && "SDL IDs seem to be big enough to use vector as map");
	assert(sdl_id >= 0 && "attempt to add absent ID");
	if (m_joyIDs.size() <= static_cast<unsigned>(sdl_id))
		m_joyIDs.resize(sdl_id + 1);
	m_joyIDs[sdl_id] = internal_id;
}

void Input::InitJoysticks(IniConfig *config)
{
	PROFILE_SCOPED()
	SDL_SetHint(SDL_HINT_GAMECONTROLLER_USE_BUTTON_LABELS, "0");
	SDL_Init(SDL_INIT_JOYSTICK | SDL_INIT_GAMECONTROLLER);

	int joy_count = SDL_NumJoysticks();
	Output("Initializing joystick subsystem.\n");

	for (int n = 0; n < joy_count; n++) {

		SDL_Joystick *joystick = SDL_JoystickOpen(n);
		if (!joystick) {
			Warning("SDL_JoystickOpen(%i): %s\n", n, SDL_GetError());
			continue;
		}

		JoystickInfo state = loadJoystick(joystick, config);

		SDL_JoystickID instance_id = SDL_JoystickInstanceID(state.joystick);
		AddJoystickID(instance_id, m_joysticks.size());
		m_joysticks.push_back(state);
	}

	for (size_t joystick = 0; joystick < m_joysticks.size(); joystick++) {
		SaveJoystickConfig(joystick, config);
	}

	config->Save();

	// now let's look for joysticks that are in the config, but not connected
	for (auto &section : config->GetSections()) {
		if (section.first.find("Joystick.") != 0) continue;
		auto guid = section.first.substr(9);
		if (JoystickFromGUIDString(guid.c_str()) >= 0) continue; // already connected
		// create unconnected joystick
		JoystickInfo state;
		state.joystick = nullptr;
		state.name = section.second["Name"];
		state.guid = SDL_JoystickGetGUIDFromString(guid.c_str());
		state.axes.resize(section.second.size());
		for (auto &param : section.second) {
			if (param.first.find("Axis") != 0) continue;
			int i = std::stoi(param.first.substr(4));
			loadAxisConfig(param.second, state.axes[i]);
		}
		m_joysticks.push_back(state);
	}
}

std::vector<JoystickInfo> &Input::GetJoysticks()
{
	return m_joysticks;
}

/*

	INPUT MANAGER INITIALIZATION

*/

Manager::Manager(IniConfig *config, SDL_Window *window) :
	m_window(window),
	m_config(config),
	keyModState(0),
	mouseButton(),
	mouseMotion(),
	mouseWheel(0),
	m_capturingMouse(false),
	m_heldMouseButtons(0),
	m_mouseGrabbed(false),
	joystickEnabled(true),
	mouseYInvert(false),
	m_enableBindings(true),
	m_frameListChanged(false)
{
	if (m_config) {
		joystickEnabled = (m_config->Int("EnableJoystick")) ? true : false;
		mouseYInvert = (m_config->Int("InvertMouseY")) ? true : false;
		m_gamepadDeadzone = Clamp(m_config->Float("GamepadDeadzone", 0.15f), 0.0f, 0.6f);
		m_gamepadCurve = Clamp(m_config->Float("GamepadCurve", 1.4f), 0.5f, 3.0f);
		m_chordOverlayDelay = Clamp(m_config->Float("GamepadChordOverlayDelay", 2.0f), 0.0f, 5.0f);
		m_tapMaxDuration = Clamp(m_config->Float("GamepadTapMaxDuration", 0.35f), 0.15f, 0.8f);
		m_gamepadLandingOverride = m_config->Int("GamepadLandingOverride", 1) != 0;
		m_gamepadSwapConfirmCancel = m_config->Int("GamepadSwapConfirmCancel", 0) != 0;
		m_gamepadSwapFaceAB = m_config->Int("GamepadSwapFaceAB", 0) != 0;
		m_gamepadSwapFaceXY = m_config->Int("GamepadSwapFaceXY", 0) != 0;
		m_gamepadInvertPitch = m_config->Int("GamepadInvertPitch", 0) != 0;
		m_gamepadInvertYaw = m_config->Int("GamepadInvertYaw", 0) != 0;
		m_gamepadInvertRoll = m_config->Int("GamepadInvertRoll", 0) != 0;
		m_gamepadInvertHeadlook = m_config->Int("GamepadInvertHeadlook", 0) != 0;

		Input::InitJoysticks(m_config);

		const int joyCount = SDL_NumJoysticks();
		for (int i = 0; i < joyCount; ++i) {
			if (SDL_IsGameController(i))
				OpenGameController(i);
		}
	}
}

Manager::~Manager()
{
	for (auto &pair : m_gameControllers) {
		if (pair.second)
			SDL_GameControllerClose(pair.second);
	}
	m_gameControllers.clear();
}

void Manager::OpenGameController(int deviceIndex)
{
	if (!SDL_IsGameController(deviceIndex))
		return;
	SDL_GameController *gc = SDL_GameControllerOpen(deviceIndex);
	if (!gc)
		return;
	SDL_Joystick *js = SDL_GameControllerGetJoystick(gc);
	if (!js) {
		SDL_GameControllerClose(gc);
		return;
	}
	SDL_JoystickID id = SDL_JoystickInstanceID(js);
	auto it = m_gameControllers.find(id);
	if (it != m_gameControllers.end() && it->second != gc)
		SDL_GameControllerClose(it->second);
	m_gameControllers[id] = gc;
	Log::Info("Opened positional game controller '{}' (instance {})\n", SDL_GameControllerName(gc), id);
}

void Manager::CloseGameController(SDL_JoystickID instanceId)
{
	auto it = m_gameControllers.find(instanceId);
	if (it != m_gameControllers.end()) {
		if (it->second)
			SDL_GameControllerClose(it->second);
		m_gameControllers.erase(it);
	}
	m_padButtons.fill(false);
	m_padAxes.fill(0.0f);
	m_padAxesRaw.fill(0.0f);
}

double Manager::CurrentTimeSec() const
{
	return double(SDL_GetTicks64()) * 0.001;
}

void Manager::InitGame()
{
	//reset input states
	keyState.clear();
	keyModState = 0;
	ClearMouse();
	EnableBindings(true);
	m_padButtons.fill(false);
	m_padAxes.fill(0.0f);
	m_padAxesRaw.fill(0.0f);
	m_modifierHolds.clear();

	// Force a rebuild of key chords and modifier state
	m_frameListChanged = true;

	for (auto &state : Input::GetJoysticks()) {
		std::fill(state.buttons.begin(), state.buttons.end(), false);
		std::fill(state.hats.begin(), state.hats.end(), 0);
		for (auto &ax : state.axes) {
			ax.value = 0.0;
		}
	}
}

/*

	BINDING AND INPUT FRAME HANDLING

*/

InputBindings::Action *InputFrame::AddAction(const std::string &id)
{
	auto *action = manager->GetActionBinding(id);
	if (!action)
		throw std::runtime_error("Adding unknown action binding to InputFrame, id: " + id);

	actions.push_back(action);
	return action;
}

InputBindings::Axis *InputFrame::AddAxis(const std::string &id)
{
	auto *axis = manager->GetAxisBinding(id);
	if (!axis)
		throw std::runtime_error("Adding unknown axis binding to an InputFrame, id: " + id);

	axes.push_back(axis);
	return axis;
}

InputBindings::Action *InputFrame::AddAction(Action *action)
{
	assert(action && "Cannot register a null InputAction");
	actions.push_back(action);
	return action;
}

InputBindings::Axis *InputFrame::AddAxis(Axis *axis)
{
	assert(axis && "Cannot register a null InputAxis");
	axes.push_back(axis);
	return axis;
}

bool Manager::AddInputFrame(InputFrame *frame)
{
	auto iter = std::find(m_inputFrames.begin(), m_inputFrames.end(), frame);
	if (iter != m_inputFrames.end()) {
		m_inputFrames.erase(iter);
	}

	m_inputFrames.push_back(frame);
	frame->active = true;
	m_frameListChanged = true;

	return true;
}

// When an input frame is removed or masked by a modal frame,
// its actions and axes are no longer active and bindings need
// to be cleared to avoid orphaned state.
void ClearInputFrameState(InputFrame *frame)
{
	for (auto *action : frame->actions) {
		action->binding.m_active = false;
		action->binding.m_queuedEvents = 0;
		action->binding2.m_active = false;
		action->binding2.m_queuedEvents = 0;
		action->padBinding.m_active = false;
		action->padBinding.m_queuedEvents = 0;

		if (action->m_active) {
			action->m_active = false;
			action->onReleased.emit();
		}
	}

	for (auto *axis : frame->axes) {
		axis->negative.m_active = false;
		axis->negative.m_queuedEvents = false;
		axis->positive.m_active = false;
		axis->positive.m_queuedEvents = false;
		axis->padNegative.m_active = false;
		axis->padNegative.m_queuedEvents = false;
		axis->padPositive.m_active = false;
		axis->padPositive.m_queuedEvents = false;

		if (axis->m_value != 0.0) {
			axis->m_value = 0.0;
			axis->onAxisValue.emit(0.0);
		}
	}
}

bool Manager::HasInputFrame(InputFrame *frame)
{
	return std::count(m_inputFrames.begin(), m_inputFrames.end(), frame) > 0;
}

void Manager::RemoveInputFrame(InputFrame *frame)
{
	auto it = std::find(m_inputFrames.begin(), m_inputFrames.end(), frame);
	if (it != m_inputFrames.end()) {
		m_inputFrames.erase(it);

		ClearInputFrameState(frame);
		frame->active = false;
		m_frameListChanged = true;
	}
}

InputBindings::Action *Manager::AddActionBinding(const std::string &id, BindingGroup *group, InputBindings::Action &&binding)
{
	// throw an error if we attempt to bind an action onto an already-bound axis in the same group.
	if (group->bindings.count(id) && group->bindings[id] != BindingGroup::ENTRY_ACTION)
		Error("Attempt to bind already-registered axis %s as an action.\n", id.c_str());

	group->bindings[id] = BindingGroup::ENTRY_ACTION;

	// Load from the config (if present)
	if (m_config) {
		std::string config_str = m_config->String(s_InputIniSection, id.c_str(), "");
		if (!config_str.empty()) {
			std::string_view str(config_str);
			str >> binding;
		}
	}

	// Auto-migrate legacy BindThrottleZeroOr75 (PadR1 + PadL1) to PadL2 + PadNorth so
	// L1 reverse throttle is never hijacked as a deferred dual-role chord modifier.
	if (id == "BindThrottleZeroOr75") {
		using B = InputBindings::GamepadButtonId;
		const auto &pb = binding.padBinding;
		if (pb.activator == InputBindings::KeyBinding::Gamepad(B::R1) &&
			pb.modifier1 == InputBindings::KeyBinding::Gamepad(B::L1) &&
			!pb.modifier2.Enabled()) {
			binding.padBinding = InputBindings::KeyChord(InputBindings::KeyBinding::Gamepad(B::L2), InputBindings::KeyBinding::Gamepad(B::North));
			binding.m_padExplicit = true;
			SaveActionBinding(&binding, id);
		}
	}

	return &(actionBindings[id] = binding);
}

InputBindings::Axis *Manager::AddAxisBinding(const std::string &id, BindingGroup *group, InputBindings::Axis &&binding)
{
	// throw an error if we attempt to bind an axis onto an already-bound action in the same group.
	if (group->bindings.count(id) && group->bindings[id] != BindingGroup::ENTRY_AXIS)
		Error("Attempt to bind already-registered action %s as an axis.\n", id.c_str());

	group->bindings[id] = BindingGroup::ENTRY_AXIS;

	// Load from the config (if present)
	if (m_config) {
		std::string config_str = m_config->String(s_InputIniSection, id.c_str(), "");
		if (!config_str.empty()) {
			std::string_view str(config_str);
			str >> binding;
		}
	}

	return &(axisBindings[id] = binding);
}

InputBindings::Action *Manager::GetActionBinding(const std::string &id)
{
	return actionBindings.count(id) ? &actionBindings[id] : &Input::nullAction;
}

InputBindings::Axis *Manager::GetAxisBinding(const std::string &id)
{
	return axisBindings.count(id) ? &axisBindings[id] : &Input::nullAxis;
}

bool Manager::HasActionBinding(const std::string &id) const
{
	return actionBindings.count(id) > 0;
}

bool Manager::HasAxisBinding(const std::string &id) const
{
	return axisBindings.count(id) > 0;
}

void Manager::SaveActionBinding(InputBindings::Action *action, const std::string &id)
{
	if (!m_config)
		return;
	std::ostringstream buffer;
	buffer << *action;

	m_config->SetString(s_InputIniSection, id, buffer.str());

	if (m_config->HasUnsavedChanges())
		m_config->Save();
}

void Manager::SaveAxisBinding(InputBindings::Axis *axis, const std::string &id)
{
	if (!m_config)
		return;
	std::ostringstream buffer;
	buffer << *axis;

	m_config->SetString(s_InputIniSection, id, buffer.str());

	if (m_config->HasUnsavedChanges())
		m_config->Save();
}

/*

	STATE MANAGEMENT

*/

bool Manager::GetBindingState(InputBindings::KeyBinding &key)
{
	using Type = InputBindings::KeyBinding::Type;

	switch (key.type) {
	case Type::Disabled:
		return false;
	case Type::KeyboardKey:
		return KeyState(key.keycode);
	case Type::JoystickButton:
		return JoystickButtonState(key.joystick.id, key.joystick.button);
	case Type::JoystickHat:
		return (JoystickHatState(key.joystick.id, key.joystick.hat) & key.joystick.button) == key.joystick.button;
	case Type::MouseButton:
		return MouseButtonState(key.mouse.button);
	case Type::GamepadButton:
		return GetGamepadButtonState(key.padButton);
	default:
		return false;
	}
}

float Manager::GetAxisState(InputBindings::JoyAxis &axis)
{
	if (axis.direction == 0)
		return 0.0f; // disabled

	if (axis.IsGamepad())
		return GetGamepadAxisValue(axis.padAxis) * float(axis.direction);

	return JoystickAxisState(axis.joystickId, axis.axis) * float(axis.direction);
}

bool Manager::GetGamepadButtonState(InputBindings::GamepadButtonId btn) const
{
	const size_t idx = size_t(btn);
	if (idx == 0 || idx >= m_padButtons.size())
		return false;
	return m_padButtons[idx];
}

float Manager::GetGamepadAxisValue(InputBindings::GamepadAxisId axis) const
{
	const size_t idx = size_t(axis);
	if (idx == 0 || idx >= m_padAxes.size())
		return 0.0f;
	return m_padAxes[idx];
}

float Manager::GetGamepadAxisRaw(InputBindings::GamepadAxisId axis) const
{
	const size_t idx = size_t(axis);
	if (idx == 0 || idx >= m_padAxesRaw.size())
		return 0.0f;
	return m_padAxesRaw[idx];
}

void Manager::SetGamepadDeadzone(float dz)
{
	m_gamepadDeadzone = Clamp(dz, 0.0f, 0.6f);
	if (m_config) {
		m_config->SetFloat("GamepadDeadzone", m_gamepadDeadzone);
		m_config->Save();
	}
	UpdateGamepadAxes();
}

void Manager::SetGamepadCurve(float curve)
{
	m_gamepadCurve = Clamp(curve, 0.5f, 3.0f);
	if (m_config) {
		m_config->SetFloat("GamepadCurve", m_gamepadCurve);
		m_config->Save();
	}
	UpdateGamepadAxes();
}

void Manager::SetGamepadChordOverlayDelay(float delay)
{
	m_chordOverlayDelay = Clamp(delay, 0.0f, 5.0f);
	if (m_config) {
		m_config->SetFloat("GamepadChordOverlayDelay", m_chordOverlayDelay);
		m_config->Save();
	}
}

void Manager::SetGamepadTapMaxDuration(float dur)
{
	m_tapMaxDuration = Clamp(dur, 0.15f, 0.8f);
	if (m_config) {
		m_config->SetFloat("GamepadTapMaxDuration", m_tapMaxDuration);
		m_config->Save();
	}
}

void Manager::SetGamepadLandingOverride(bool enabled)
{
	m_gamepadLandingOverride = enabled;
	if (m_config) {
		m_config->SetInt("GamepadLandingOverride", enabled ? 1 : 0);
		m_config->Save();
	}
}

void Manager::SyncUiConfirmCancelBindings()
{
	using B = InputBindings::GamepadButtonId;
	if (auto *confirm = GetActionBinding("BindUiConfirm"); confirm != &Input::nullAction) {
		confirm->padBinding = InputBindings::KeyChord(InputBindings::KeyBinding::Gamepad(m_gamepadSwapConfirmCancel ? B::East : B::South));
		confirm->m_padExplicit = true;
		SaveActionBinding(confirm, "BindUiConfirm");
	}
	if (auto *cancel = GetActionBinding("BindUiCancel"); cancel != &Input::nullAction) {
		cancel->padBinding = InputBindings::KeyChord(InputBindings::KeyBinding::Gamepad(m_gamepadSwapConfirmCancel ? B::South : B::East));
		cancel->m_padExplicit = true;
		SaveActionBinding(cancel, "BindUiCancel");
	}
	MarkBindingsDirty();
}

void Manager::SetGamepadSwapConfirmCancel(bool swap)
{
	m_gamepadSwapConfirmCancel = swap;
	if (m_config) {
		m_config->SetInt("GamepadSwapConfirmCancel", swap ? 1 : 0);
		m_config->Save();
	}
	SyncUiConfirmCancelBindings();
}

InputBindings::GamepadButtonId Manager::TranslateGamepadButton(int sdlControllerButton) const
{
	using B = InputBindings::GamepadButtonId;
	B btn = InputBindings::GamepadButtonFromSDL(sdlControllerButton);
	if (m_gamepadSwapFaceAB) {
		if (btn == B::South) btn = B::East;
		else if (btn == B::East) btn = B::South;
	}
	if (m_gamepadSwapFaceXY) {
		if (btn == B::West) btn = B::North;
		else if (btn == B::North) btn = B::West;
	}
	return btn;
}

void Manager::SetGamepadSwapFaceAB(bool swap)
{
	m_gamepadSwapFaceAB = swap;
	if (m_config) {
		m_config->SetInt("GamepadSwapFaceAB", swap ? 1 : 0);
		m_config->Save();
	}
	m_padButtons.fill(false);
	ClearHeldChordModifiers();
}

void Manager::SetGamepadSwapFaceXY(bool swap)
{
	m_gamepadSwapFaceXY = swap;
	if (m_config) {
		m_config->SetInt("GamepadSwapFaceXY", swap ? 1 : 0);
		m_config->Save();
	}
	m_padButtons.fill(false);
	ClearHeldChordModifiers();
}

bool Manager::GetGamepadInvertAxis(const std::string &axisName) const
{
	if (axisName == "pitch") return m_gamepadInvertPitch;
	if (axisName == "yaw") return m_gamepadInvertYaw;
	if (axisName == "roll") return m_gamepadInvertRoll;
	if (axisName == "headlook") return m_gamepadInvertHeadlook;
	return false;
}

void Manager::SetGamepadInvertAxis(const std::string &axisName, bool invert)
{
	if (axisName == "pitch") {
		m_gamepadInvertPitch = invert;
		if (m_config) m_config->SetInt("GamepadInvertPitch", invert ? 1 : 0);
	} else if (axisName == "yaw") {
		m_gamepadInvertYaw = invert;
		if (m_config) m_config->SetInt("GamepadInvertYaw", invert ? 1 : 0);
	} else if (axisName == "roll") {
		m_gamepadInvertRoll = invert;
		if (m_config) m_config->SetInt("GamepadInvertRoll", invert ? 1 : 0);
	} else if (axisName == "headlook") {
		m_gamepadInvertHeadlook = invert;
		if (m_config) m_config->SetInt("GamepadInvertHeadlook", invert ? 1 : 0);
	}
	if (m_config) m_config->Save();
}

bool Manager::GetModifierState(InputBindings::KeyChord *chord)
{
	bool mod1 = chord->modifier1.Enabled() ? m_modifiers[chord->modifier1] : true;
	bool mod2 = chord->modifier2.Enabled() ? m_modifiers[chord->modifier2] : true;
	return mod1 && mod2;
}

int Manager::JoystickButtonState(int joystick, int button)
{
	if (!joystickEnabled) return 0;
	if (joystick < 0 || joystick >= int(GetJoysticks().size()))
		return 0;

	if (button < 0 || button >= int(GetJoysticks()[joystick].buttons.size()))
		return 0;

	return GetJoysticks()[joystick].buttons[button];
}

int Manager::JoystickHatState(int joystick, int hat)
{
	if (!joystickEnabled) return 0;
	if (joystick < 0 || joystick >= int(GetJoysticks().size()))
		return 0;

	if (hat < 0 || hat >= int(GetJoysticks()[joystick].hats.size()))
		return 0;

	return GetJoysticks()[joystick].hats[hat];
}

float Manager::JoystickAxisState(int joystick, int axis)
{
	if (!joystickEnabled) return 0;
	if (joystick < 0 || joystick >= int(GetJoysticks().size()))
		return 0;

	if (axis < 0 || axis >= int(GetJoysticks()[joystick].axes.size()))
		return 0;

	return GetJoysticks()[joystick].axes[axis].value;
}

void Manager::SetJoystickEnabled(bool state)
{
	joystickEnabled = state;
	m_config->SetInt("EnableJoystick", joystickEnabled);
}

void Manager::SetMouseYInvert(bool state)
{
	mouseYInvert = state;
	m_config->SetInt("InvertMouseY", mouseYInvert);
}

void Manager::GetMousePosition(int position[2])
{
	SDL_GetMouseState(&position[0], &position[1]);
}

/*

	FRAME AND EVENT HANDLING

*/

void Manager::NewFrame()
{
	mouseMotion.fill(0);
	mouseWheel = 0;

	for (char &m : mouseButton) {
		if (m == 1) // if we were just pressed last frame, migrate to held state
			m = 2;
		if (m == 4) // if we were just released last frame, migrate to empty state
			m = 0;
	}

	for (auto &k : keyState) {
		auto &val = keyState[k.first];
		switch (k.second) {
		case 1: // if we were just pressed last frame, migrate to held state
			val = 2;
			break;
		case 4: // if we were just released last frame, migrate to empty state
			val = 0;
			break;
		default: // otherwise, no need to do anything
			break;
		}
	}

	if (m_frameListChanged) {
		RebuildInputFrames();
	}
}

void Manager::RebuildInputFrames()
{
	// Reset the list of active chords.
	m_chords.clear();
	m_chordActionIds.clear();
	m_activeActions.clear();
	m_activeAxes.clear();
	m_dualRoleModifiers.clear();

	bool hasModal = false;
	std::unordered_set<InputBindings::Action *> seenActions;
	std::unordered_set<InputBindings::Axis *> seenAxes;
	std::unordered_set<InputBindings::KeyChord *> seenChords;
	auto pushChord = [&](InputBindings::KeyChord *c, const std::string &id) {
		if (!c || !c->Enabled()) return;
		if (seenChords.insert(c).second) {
			m_chords.push_back(c);
			m_chordActionIds[c] = id;
		}
	};

	for (auto *frame : reverse_container(m_inputFrames)) {
		// Disable all frames that are masked by a modal frame
		frame->active = !hasModal;
		if (hasModal) {
			ClearInputFrameState(frame);
			continue;
		}

		auto lookupActionId = [this](const InputBindings::Action *target) -> std::string {
			for (const auto &kv : actionBindings) {
				if (&kv.second == target)
					return kv.first;
			}
			return {};
		};
		auto lookupAxisId = [this](const InputBindings::Axis *target) -> std::string {
			for (const auto &kv : axisBindings) {
				if (&kv.second == target)
					return kv.first;
			}
			return {};
		};

		// Push all enabled key chords onto the key chord stack (deduplicated across shared frames).
		for (auto *action : frame->actions) {
			if (!action->Enabled())
				continue;
			if (!seenActions.insert(action).second)
				continue;

			m_activeActions.push_back(action);
			assert(m_activeActions.back() == action);
			const std::string actionId = lookupActionId(action);
			pushChord(&action->binding, actionId);
			pushChord(&action->binding2, actionId);
			pushChord(&action->padBinding, actionId);
		}

		for (auto *axis : frame->axes) {
			if (!axis->Enabled())
				continue;
			if (!seenAxes.insert(axis).second)
				continue;

			m_activeAxes.push_back(axis);
			const std::string axisId = lookupAxisId(axis);
			pushChord(&axis->positive, axisId + "+");
			pushChord(&axis->negative, axisId + "-");
			pushChord(&axis->padPositive, axisId + "+");
			pushChord(&axis->padNegative, axisId + "-");
		}

		// If we have a modal frame, it prevents input from passing through it to frames below
		if (frame->modal) {
			hasModal = true;
		}
	}

	// Group all chords with the same number of modifiers together, in descending order.
	std::sort(m_chords.begin(), m_chords.end(), [](const InputBindings::KeyChord *a, const InputBindings::KeyChord *b) { return *a < *b; });

	// Reinitialize the modifier list (preserving held state) and collect dual-role modifiers.
	// Any KeyBinding used as modifier1/modifier2 of ANY active chord is treated as a chord modifier,
	// EXCEPT bindings used as continuous axis holds (e.g. L1/R1 throttle) which must never be deferred.
	std::set<InputBindings::KeyBinding> axisHoldBindings;
	for (auto *axis : m_activeAxes) {
		if (axis->positive.Enabled() && !axis->positive.modifier1.Enabled()) axisHoldBindings.insert(axis->positive.activator);
		if (axis->negative.Enabled() && !axis->negative.modifier1.Enabled()) axisHoldBindings.insert(axis->negative.activator);
		if (axis->padPositive.Enabled() && !axis->padPositive.modifier1.Enabled()) axisHoldBindings.insert(axis->padPositive.activator);
		if (axis->padNegative.Enabled() && !axis->padNegative.modifier1.Enabled()) axisHoldBindings.insert(axis->padNegative.activator);
	}
	m_modifiers.clear();
	for (auto *chord : m_chords) {
		if (chord->modifier1.Enabled()) {
			m_modifiers.emplace(chord->modifier1, GetBindingState(chord->modifier1));
			if (!axisHoldBindings.count(chord->modifier1))
				m_dualRoleModifiers.insert(chord->modifier1);
		}
		if (chord->modifier2.Enabled()) {
			m_modifiers.emplace(chord->modifier2, GetBindingState(chord->modifier2));
			if (!axisHoldBindings.count(chord->modifier2))
				m_dualRoleModifiers.insert(chord->modifier2);
		}
	}

	m_frameListChanged = false;
}

static int8_t keys_in_chord(InputBindings::KeyChord *chord)
{
	return chord->activator.Enabled() + chord->modifier1.Enabled() + chord->modifier2.Enabled();
}

static float applyDeadzoneAndCurve(const JoystickInfo::Axis &axis, float value)
{
	float absVal = std::fabs(value);
	float sign = value < 0.0 ? -1.0 : 1.0;
	if (absVal < axis.deadzone) return 0.0f;
	// renormalize value to 0..1 after deadzone
	absVal = (absVal - axis.deadzone) * (1.0 / (1.0 - axis.deadzone));
	return AnimationCurves::SmoothEasing(absVal, axis.curve) * sign;
}

static float applyGamepadDeadzoneAndCurve(float value, float deadzone, float curve, bool trigger)
{
	if (trigger) {
		float v = Clamp(value, 0.0f, 1.0f);
		if (v < 0.02f) return 0.0f;
		return v;
	}
	float absVal = std::fabs(value);
	float sign = value < 0.0f ? -1.0f : 1.0f;
	if (absVal < deadzone) return 0.0f;
	const float denom = std::max(0.01f, 1.0f - deadzone);
	absVal = Clamp((absVal - deadzone) / denom, 0.0f, 1.0f);
	return std::pow(absVal, curve) * sign;
}

void Manager::UpdateGamepadAxes()
{
	using A = InputBindings::GamepadAxisId;
	for (size_t i = 1; i < size_t(A::COUNT); ++i) {
		const bool isTrigger = (A(i) == A::TriggerLeft || A(i) == A::TriggerRight);
		m_padAxes[i] = applyGamepadDeadzoneAndCurve(m_padAxesRaw[i], m_gamepadDeadzone, m_gamepadCurve, isTrigger);
	}
}

void Manager::ProcessBindingTransition(const InputBindings::KeyBinding &kb, InputBindings::Response r, double nowSec)
{
	using namespace InputBindings;
	if (!kb.Enabled() || r == Response::Ignored)
		return;

	if (m_frameListChanged)
		RebuildInputFrames();

	// 1. Update modifier held state first (unless we're checking whether a solo tap is dual-role)
	auto modIt = m_modifiers.find(kb);
	if (modIt != m_modifiers.end()) {
		modIt->second = (r == Response::Pressed);
	}

	const bool isDualRoleMod = m_dualRoleModifiers.count(kb) > 0;
	bool hasSoloChordForKb = false;
	if (isDualRoleMod) {
		for (auto *chord : m_chords) {
			if (chord->activator == kb && !chord->modifier1.Enabled() && !chord->modifier2.Enabled()) {
				hasSoloChordForKb = true;
				break;
			}
		}
	}

	if (r == Response::Pressed) {
		// Record hold start for dual-role chord modifiers so tap-vs-hold disambiguates cleanly.
		if (isDualRoleMod) {
			m_modifierHolds[kb] = { nowSec, /*chordConsumed=*/false, /*held=*/true, /*suppressOverlay=*/false };
		}

		// Evaluate chords in descending modifier count order.
		// If kb is a dual-role modifier with a solo action, we still let multi-button chords
		// where kb is the activator (while another modifier is held) fire immediately!
		int num_keys_in_chord = 0;
		for (auto *chord : m_chords) {
			if (chord->activator != kb)
				continue;

			const int nKeys = keys_in_chord(chord);
			if (nKeys == 1 && isDualRoleMod && hasSoloChordForKb) {
				// Defer solo action of dual-role modifier until release.
				continue;
			}

			if (chord->IsActive()) {
				break;
			}

			if (nKeys < num_keys_in_chord)
				break;

			bool mod1 = chord->modifier1.Enabled() ? m_modifiers[chord->modifier1] : true;
			bool mod2 = chord->modifier2.Enabled() ? m_modifiers[chord->modifier2] : true;
			if (mod1 && mod2) {
				chord->m_active = true;
				chord->m_queuedEvents |= 1;
				num_keys_in_chord = nKeys;

				if (chord->modifier1.Enabled()) {
					auto &mh = m_modifierHolds[chord->modifier1];
					if (!mh.chordConsumed && (nowSec - mh.pressTimeSec) < double(m_chordOverlayDelay))
						mh.suppressOverlay = true;
					mh.chordConsumed = true;
				}
				if (chord->modifier2.Enabled()) {
					auto &mh = m_modifierHolds[chord->modifier2];
					if (!mh.chordConsumed && (nowSec - mh.pressTimeSec) < double(m_chordOverlayDelay))
						mh.suppressOverlay = true;
					mh.chordConsumed = true;
				}

				if (nKeys > 1) {
					auto idIt = m_chordActionIds.find(chord);
					if (idIt != m_chordActionIds.end() && !idIt->second.empty()) {
						m_lastChordFiredId = idIt->second;
						m_lastChordFiredTime = nowSec;
					}
				}
			}
		}
	} else { // Released
		for (auto *chord : m_chords) {
			if (chord->activator == kb && chord->IsActive()) {
				chord->m_active = false;
				chord->m_queuedEvents |= 2;
			}
		}

		if (isDualRoleMod) {
			auto holdIt = m_modifierHolds.find(kb);
			if (holdIt != m_modifierHolds.end() && holdIt->second.held) {
				const bool consumed = holdIt->second.chordConsumed;
				const double heldDur = nowSec - holdIt->second.pressTimeSec;
				holdIt->second.held = false;

				if (!consumed && hasSoloChordForKb && heldDur < m_tapMaxDuration) {
					// Clean solo tap: synthesize a 1-frame Pressed + Released pulse.
					for (auto *chord : m_chords) {
						if (chord->activator == kb && !chord->modifier1.Enabled() && !chord->modifier2.Enabled()) {
							chord->m_active = false;
							chord->m_queuedEvents |= 3;
						}
					}
				}
			}
		}
	}
}

bool Manager::GetHeldChordInfo(HeldChordInfo &out, double nowSec) const
{
	if (nowSec < 0.0)
		nowSec = CurrentTimeSec();

	const InputBindings::KeyBinding *bestMod = nullptr;
	double bestDur = -1.0;

	for (const auto &kv : m_modifierHolds) {
		if (!kv.second.held || kv.second.suppressOverlay)
			continue;
		const double dur = std::max(0.0, nowSec - kv.second.pressTimeSec);
		if (dur > bestDur) {
			bestDur = dur;
			bestMod = &kv.first;
		}
	}

	if (!bestMod)
		return false;

	out.modifier = *bestMod;
	out.tapActionId.clear();
	out.holdDuration = bestDur;
	out.slots.clear();

	for (auto *chord : m_chords) {
		if (out.tapActionId.empty() && chord->activator == *bestMod && !chord->modifier1.Enabled() && !chord->modifier2.Enabled()) {
			auto idIt = m_chordActionIds.find(chord);
			if (idIt != m_chordActionIds.end() && !idIt->second.empty())
				out.tapActionId = idIt->second;
		}
		const bool matchM1 = chord->modifier1.Enabled() && (chord->modifier1 == *bestMod);
		const bool matchM2 = chord->modifier2.Enabled() && (chord->modifier2 == *bestMod);
		if (!matchM1 && !matchM2)
			continue;

		HeldChordSlot slot;
		auto idIt = m_chordActionIds.find(chord);
		if (idIt != m_chordActionIds.end())
			slot.actionId = idIt->second;
		slot.activator = chord->activator;
		if (matchM1 && chord->modifier2.Enabled())
			slot.extraModifier = chord->modifier2;
		else if (matchM2 && chord->modifier1.Enabled())
			slot.extraModifier = chord->modifier1;

		bool duplicate = false;
		for (const auto &existing : out.slots) {
			if (existing.actionId == slot.actionId &&
				existing.activator == slot.activator &&
				existing.extraModifier == slot.extraModifier) {
				duplicate = true;
				break;
			}
		}
		if (!duplicate)
			out.slots.push_back(std::move(slot));
	}

	return !out.slots.empty();
}

bool Manager::GetLastChordFired(std::string &outActionId, double &outAgeSec, double nowSec) const
{
	if (m_lastChordFiredId.empty())
		return false;
	if (nowSec < 0.0)
		nowSec = CurrentTimeSec();
	outAgeSec = nowSec - m_lastChordFiredTime;
	if (outAgeSec < 0.0 || outAgeSec > 1.0)
		return false;
	outActionId = m_lastChordFiredId;
	return true;
}

void Manager::ClearHeldChordModifiers()
{
	for (auto &kv : m_modifierHolds) {
		kv.second.held = false;
		kv.second.chordConsumed = true;
	}
	for (auto &kv : m_modifiers) {
		if (kv.first.type == InputBindings::KeyBinding::Type::GamepadButton) {
			kv.second = false;
		}
	}
}

void Manager::HandleGamepadStateOnly(const SDL_Event &event)
{
	using namespace InputBindings;
	switch (event.type) {
	case SDL_CONTROLLERDEVICEADDED:
		OpenGameController(event.cdevice.which);
		break;
	case SDL_CONTROLLERDEVICEREMOVED:
		CloseGameController(event.cdevice.which);
		break;
	case SDL_CONTROLLERBUTTONDOWN:
	case SDL_CONTROLLERBUTTONUP: {
		if (!joystickEnabled) return;
		const GamepadButtonId btn = TranslateGamepadButton(event.cbutton.button);
		if (btn == GamepadButtonId::Invalid) return;
		const bool pressed = (event.type == SDL_CONTROLLERBUTTONDOWN);
		m_padButtons[size_t(btn)] = pressed;
		if (pressed) {
			m_lastInputDevice = LastInputDevice::Gamepad;
			m_accumMouseMotionForSwitch = 0;
		} else {
			const KeyBinding kb = KeyBinding::Gamepad(btn);
			auto modIt = m_modifiers.find(kb);
			if (modIt != m_modifiers.end())
				modIt->second = false;
			auto holdIt = m_modifierHolds.find(kb);
			if (holdIt != m_modifierHolds.end()) {
				holdIt->second.held = false;
				holdIt->second.chordConsumed = true;
			}
		}
		break;
	}
	case SDL_CONTROLLERAXISMOTION: {
		if (!joystickEnabled) return;
		const GamepadAxisId axId = GamepadAxisFromSDL(event.caxis.axis);
		if (axId == GamepadAxisId::Invalid) return;
		const bool isTrigger = (axId == GamepadAxisId::TriggerLeft || axId == GamepadAxisId::TriggerRight);
		float norm = (event.caxis.value == -32768) ? -1.0f : (float(event.caxis.value) / 32767.0f);
		norm = isTrigger ? Clamp(norm, 0.0f, 1.0f) : -norm;
		m_padAxesRaw[size_t(axId)] = norm;
		const float processed = applyGamepadDeadzoneAndCurve(norm, m_gamepadDeadzone, m_gamepadCurve, isTrigger);
		m_padAxes[size_t(axId)] = processed;
		if (std::fabs(processed) > 0.25f) {
			m_lastInputDevice = LastInputDevice::Gamepad;
			m_accumMouseMotionForSwitch = 0;
		}
		if (isTrigger) {
			const GamepadButtonId trigBtn = (axId == GamepadAxisId::TriggerLeft) ? GamepadButtonId::L2 : GamepadButtonId::R2;
			const bool wasDown = m_padButtons[size_t(trigBtn)];
			const bool isDown = StepTriggerHysteresis(wasDown, processed);
			m_padButtons[size_t(trigBtn)] = isDown;
			if (isDown && !wasDown) {
				m_lastInputDevice = LastInputDevice::Gamepad;
				m_accumMouseMotionForSwitch = 0;
			}
		}
		break;
	}
	default:
		break;
	}
}

bool Manager::NotifyRawEventForDeviceSwitch(const SDL_Event &event)
{
	switch (event.type) {
	case SDL_MOUSEBUTTONDOWN:
	case SDL_MOUSEWHEEL:
	case SDL_KEYDOWN:
	case SDL_FINGERDOWN:
	case SDL_FINGERMOTION:
	case SDL_FINGERUP: {
		const bool wasGamepad = (m_lastInputDevice == LastInputDevice::Gamepad);
		m_lastInputDevice = LastInputDevice::MouseKeyboard;
		m_accumMouseMotionForSwitch = 0;
		return wasGamepad;
	}
	case SDL_MOUSEMOTION: {
		if (m_lastInputDevice == LastInputDevice::Gamepad) {
			m_accumMouseMotionForSwitch += std::abs(event.motion.xrel) + std::abs(event.motion.yrel);
			if (m_accumMouseMotionForSwitch > 4) {
				m_lastInputDevice = LastInputDevice::MouseKeyboard;
				m_accumMouseMotionForSwitch = 0;
				return true;
			}
		}
		return false;
	}
	default:
		return false;
	}
}

void Manager::HandleSDLEvent(SDL_Event &event)
{
	using namespace InputBindings;

	const double nowSec = CurrentTimeSec();

	switch (event.type) {
	case SDL_FINGERDOWN:
		m_lastInputDevice = LastInputDevice::MouseKeyboard;
		m_accumMouseMotionForSwitch = 0;
		break;
	case SDL_KEYDOWN:
		keyState[event.key.keysym.sym] = 1;
		keyModState = event.key.keysym.mod;
		m_lastInputDevice = LastInputDevice::MouseKeyboard;
		m_accumMouseMotionForSwitch = 0;
		onKeyPress.emit(&event.key.keysym);
		break;
	case SDL_KEYUP:
		keyState[event.key.keysym.sym] = 4;
		keyModState = event.key.keysym.mod;
		onKeyRelease.emit(&event.key.keysym);
		break;
	case SDL_MOUSEBUTTONDOWN:
		if (event.button.button < mouseButton.size()) {
			mouseButton[event.button.button] = 1;
			m_lastInputDevice = LastInputDevice::MouseKeyboard;
			m_accumMouseMotionForSwitch = 0;
			onMouseButtonDown.emit(event.button.button,
				event.button.x, event.button.y);
		}
		break;
	case SDL_MOUSEBUTTONUP:
		if (event.button.button < mouseButton.size()) {
			mouseButton[event.button.button] = 4;
			onMouseButtonUp.emit(event.button.button,
				event.button.x, event.button.y);
		}
		break;
	case SDL_MOUSEWHEEL:
		if (event.wheel.y != 0) {
			mouseWheel = event.wheel.y;
			m_lastInputDevice = LastInputDevice::MouseKeyboard;
			onMouseWheel.emit(event.wheel.y > 0);
		}
		break;
	case SDL_MOUSEMOTION:
		mouseMotion[0] += event.motion.xrel;
		mouseMotion[1] += event.motion.yrel;
		if (m_lastInputDevice == LastInputDevice::Gamepad) {
			m_accumMouseMotionForSwitch += std::abs(event.motion.xrel) + std::abs(event.motion.yrel);
			if (m_accumMouseMotionForSwitch > 8) {
				m_lastInputDevice = LastInputDevice::MouseKeyboard;
				m_accumMouseMotionForSwitch = 0;
			}
		}
		break;
	case SDL_CONTROLLERDEVICEADDED:
		OpenGameController(event.cdevice.which);
		return;
	case SDL_CONTROLLERDEVICEREMOVED:
		CloseGameController(event.cdevice.which);
		return;
	case SDL_CONTROLLERBUTTONDOWN:
	case SDL_CONTROLLERBUTTONUP: {
		if (!joystickEnabled)
			return;
		const GamepadButtonId btn = TranslateGamepadButton(event.cbutton.button);
		if (btn == GamepadButtonId::Invalid)
			return;
		const bool pressed = (event.type == SDL_CONTROLLERBUTTONDOWN);
		m_padButtons[size_t(btn)] = pressed;
		if (pressed) {
			m_lastInputDevice = LastInputDevice::Gamepad;
			m_accumMouseMotionForSwitch = 0;
		}
		if (m_enableBindings)
			ProcessBindingTransition(KeyBinding::Gamepad(btn), pressed ? Response::Pressed : Response::Released, nowSec);
		return;
	}
	case SDL_CONTROLLERAXISMOTION: {
		if (!joystickEnabled)
			return;
		const GamepadAxisId axId = GamepadAxisFromSDL(event.caxis.axis);
		if (axId == GamepadAxisId::Invalid)
			return;
		const bool isTrigger = (axId == GamepadAxisId::TriggerLeft || axId == GamepadAxisId::TriggerRight);
		float norm = (event.caxis.value == -32768) ? -1.0f : (float(event.caxis.value) / 32767.0f);
		if (isTrigger) {
			norm = Clamp(norm, 0.0f, 1.0f);
		} else {
			// Match Pioneer axis sign convention: left/up = positive, right/down = negative
			norm = -norm;
		}
		m_padAxesRaw[size_t(axId)] = norm;
		const float processed = applyGamepadDeadzoneAndCurve(norm, m_gamepadDeadzone, m_gamepadCurve, isTrigger);
		m_padAxes[size_t(axId)] = processed;
		if (std::fabs(processed) > 0.25f) {
			m_lastInputDevice = LastInputDevice::Gamepad;
			m_accumMouseMotionForSwitch = 0;
		}
		if (isTrigger) {
			const GamepadButtonId trigBtn = (axId == GamepadAxisId::TriggerLeft) ? GamepadButtonId::L2 : GamepadButtonId::R2;
			const bool wasDown = m_padButtons[size_t(trigBtn)];
			const bool isDown = StepTriggerHysteresis(wasDown, processed);
			if (isDown != wasDown) {
				m_padButtons[size_t(trigBtn)] = isDown;
				if (isDown) {
					m_lastInputDevice = LastInputDevice::Gamepad;
					m_accumMouseMotionForSwitch = 0;
				}
				if (m_enableBindings)
					ProcessBindingTransition(KeyBinding::Gamepad(trigBtn), isDown ? Response::Pressed : Response::Released, nowSec);
			}
		}
		return;
	}
	case SDL_JOYAXISMOTION: {
		if (IsManagedGameController(event.jaxis.which))
			return; // Avoid double-dispatch on Linux for canonical game controllers
		if (!GetJoysticks()[Input::JoystickFromID(event.jaxis.which)].joystick)
			break;
		auto &axis = GetJoysticks()[Input::JoystickFromID(event.jaxis.which)].axes[event.jaxis.axis];
		float value = (event.jaxis.value == -32768 ? -1.f : event.jaxis.value / 32767.f);

		if (axis.zeroToOne)
			axis.value = applyDeadzoneAndCurve(axis, std::abs((value + 1.0f) * 0.5f));
		else
			axis.value = applyDeadzoneAndCurve(axis, -value);
		if (std::fabs(axis.value) > 0.25f) {
			m_lastInputDevice = LastInputDevice::Gamepad;
			m_accumMouseMotionForSwitch = 0;
		}
	} break;
	case SDL_JOYBUTTONUP:
	case SDL_JOYBUTTONDOWN:
		if (IsManagedGameController(event.jbutton.which))
			return;
		if (!GetJoysticks()[Input::JoystickFromID(event.jbutton.which)].joystick)
			break;
		GetJoysticks()[Input::JoystickFromID(event.jbutton.which)].buttons[event.jbutton.button] = event.jbutton.state != 0;
		if (event.type == SDL_JOYBUTTONDOWN) {
			m_lastInputDevice = LastInputDevice::Gamepad;
			m_accumMouseMotionForSwitch = 0;
		}
		break;
	case SDL_JOYHATMOTION:
		if (IsManagedGameController(event.jhat.which))
			return;
		if (!GetJoysticks()[Input::JoystickFromID(event.jhat.which)].joystick)
			break;
		GetJoysticks()[Input::JoystickFromID(event.jhat.which)].hats[event.jhat.hat] = event.jhat.value;
		if (event.jhat.value != SDL_HAT_CENTERED) {
			m_lastInputDevice = LastInputDevice::Gamepad;
			m_accumMouseMotionForSwitch = 0;
		}
		break;
	case SDL_JOYDEVICEADDED: {
		int device_id = event.jdevice.which;
		SDL_Joystick *newJoystick = SDL_JoystickOpen(device_id);
		if (!newJoystick) {
			Warning("SDL_JoystickOpen(%i): %s\n", device_id, SDL_GetError());
			break;
		}
		int id = JoystickFromGUID(SDL_JoystickGetGUID(newJoystick));
		if (id >= 0) {
			JoystickInfo &state = GetJoysticks()[id];
			state.joystick = newJoystick;
			state.buttons.resize(SDL_JoystickNumButtons(state.joystick));
			state.hats.resize(SDL_JoystickNumHats(state.joystick));
			int instance_id = SDL_JoystickInstanceID(state.joystick);
			AddJoystickID(instance_id, id);
		} else {
			JoystickInfo state = loadJoystick(newJoystick, Pi::config);
			int instance_id = SDL_JoystickInstanceID(state.joystick);
			AddJoystickID(instance_id, m_joysticks.size());
			m_joysticks.push_back(state);
		}
		break;
	}
	case SDL_JOYDEVICEREMOVED: {
		int id = JoystickFromID(event.jdevice.which);
		GetJoysticks()[id].joystick = nullptr;
	} break;
	default:
		return;
	}

	if (!m_enableBindings)
		return;

	// Update modifiers and chords for keyboard/mouse/raw-joystick events via the same engine.
	for (auto &pair : m_modifiers) {
		auto r = pair.first.Matches(event);
		if (r != Response::Ignored) {
			ProcessBindingTransition(pair.first, r, nowSec);
			return;
		}
	}
	for (auto *chord : m_chords) {
		auto r = chord->activator.Matches(event);
		if (r != Response::Ignored) {
			ProcessBindingTransition(chord->activator, r, nowSec);
			return;
		}
	}
}

void Manager::DispatchEvents()
{
	// Chords which have had their modifier keys released this frame get updated all at once
	for (auto *chord : m_chords) {
		if (chord->IsActive() && !GetModifierState(chord)) {
			chord->m_active = false;
			chord->m_queuedEvents |= 2;
		}
	}

	for (auto *action : m_activeActions) {
		uint8_t queued = action->binding.m_queuedEvents | action->binding2.m_queuedEvents | action->padBinding.m_queuedEvents;
		if (queued) {
			bool wasActive = action->m_active;
			bool nowActive = action->binding.IsActive() || action->binding2.IsActive() || action->padBinding.IsActive();
			action->m_active = nowActive;

			// Handle synthetic 1-frame tap pulse (queued has both press and release bits)
			if ((queued & 1) && (queued & 2) && !wasActive && !nowActive) {
				action->onPressed.emit();
				action->onReleased.emit();
			} else {
				if ((queued & 1) && !wasActive)
					action->onPressed.emit();
				if ((queued & 2) && !nowActive)
					action->onReleased.emit();
			}

			action->binding.m_queuedEvents = action->binding2.m_queuedEvents = action->padBinding.m_queuedEvents = 0;
		}
	}

	for (auto *axis : m_activeAxes) {
		float value = GetAxisState(axis->axis) + GetAxisState(axis->padAxis);

		value += axis->positive.IsActive();
		value -= axis->negative.IsActive();
		value += axis->padPositive.IsActive();
		value -= axis->padNegative.IsActive();
		value += axis->m_manualValue;

		value = Clamp(value, -1.0f, 1.0f);
		if (value != 0.0f || axis->m_value != 0.0f) {
			axis->m_value = value;
			axis->onAxisValue.emit(value);
		}
	}
}

void Manager::ApplyGamepadPreset(const std::string &presetName)
{
	using B = InputBindings::GamepadButtonId;
	using A = InputBindings::GamepadAxisId;
	using KB = InputBindings::KeyBinding;
	using KC = InputBindings::KeyChord;
	using JA = InputBindings::JoyAxis;

	auto setActPad = [this](const std::string &id, KC chord) {
		auto it = actionBindings.find(id);
		if (it == actionBindings.end()) return;
		it->second.padBinding = chord;
		it->second.m_padExplicit = true;
		SaveActionBinding(&it->second, id);
	};
	auto setAxPad = [this](const std::string &id, JA ax, KC pos = {}, KC neg = {}) {
		auto it = axisBindings.find(id);
		if (it == axisBindings.end()) return;
		it->second.padAxis = ax;
		it->second.padPositive = pos;
		it->second.padNegative = neg;
		it->second.m_padExplicit = true;
		SaveAxisBinding(&it->second, id);
	};

	if (presetName == "clear_gamepad") {
		for (auto &kv : actionBindings) {
			kv.second.padBinding = {};
			kv.second.m_padExplicit = true;
			SaveActionBinding(&kv.second, kv.first);
		}
		for (auto &kv : axisBindings) {
			kv.second.padAxis = {};
			kv.second.padPositive = {};
			kv.second.padNegative = {};
			kv.second.m_padExplicit = true;
			SaveAxisBinding(&kv.second, kv.first);
		}
		MarkBindingsDirty();
		return;
	}

	if (presetName == "elite_expanse" || presetName == "classic_pitch_roll" || presetName == "reset_all") {
		const bool classic = (presetName == "classic_pitch_roll");
		SetGamepadInvertAxis("pitch", false);
		if (classic) {
			setAxPad("BindAxisPitch", JA::Gamepad(A::LeftY, -1));
			setAxPad("BindAxisRoll", JA::Gamepad(A::LeftX, 1));
			setAxPad("BindAxisYaw", JA::Gamepad(A::RightX, 1));
			setAxPad("BindAxisThrustUp", JA::Gamepad(A::RightY, 1));
		} else {
			setAxPad("BindAxisPitch", JA::Gamepad(A::LeftY, -1));
			setAxPad("BindAxisYaw", JA::Gamepad(A::LeftX, 1));
			setAxPad("BindAxisRoll", JA::Gamepad(A::RightX, 1));
			setAxPad("BindAxisThrustUp", JA::Gamepad(A::RightY, 1));
		}
		setAxPad("BindLandingThrustLeft", JA::Gamepad(A::RightX, 1));
		setAxPad("BindLandingThrustUp", JA::Gamepad(A::RightY, 1));
		setAxPad("BindSpeedControl", {}, KC(KB::Gamepad(B::R1)), KC(KB::Gamepad(B::L1)));
		setAxPad("BindMapViewMoveUp", {}, KC(KB::Gamepad(B::R1)), KC(KB::Gamepad(B::L1)));

		setActPad("BindPrimaryFire", KC(KB::Gamepad(B::R2)));
		setActPad("BindSecondaryFire", KC(KB::Gamepad(B::L2)));
		setActPad("BindThrottleZeroOr75", KC(KB::Gamepad(B::L2), KB::Gamepad(B::North)));

		setActPad("BindToggleCruise", KC(KB::Gamepad(B::DpadUp)));
		setActPad("BindKillRot", KC(KB::Gamepad(B::DpadDown)));
		setActPad("BindDecreaseTimeAcceleration", KC(KB::Gamepad(B::DpadLeft)));
		setActPad("BindIncreaseTimeAcceleration", KC(KB::Gamepad(B::DpadRight)));
		setActPad("BindDeployChaff", KC(KB::Gamepad(B::L2), KB::Gamepad(B::East)));
		setActPad("BindDeployHeatSink", KC(KB::Gamepad(B::R2), KB::Gamepad(B::East)));
		setActPad("BindTargetRadial", KC(KB::Gamepad(B::L2), KB::Gamepad(B::South)));
		setActPad("BindSmartAutopilot", KC(KB::Gamepad(B::R2), KB::Gamepad(B::North)));

		setActPad("BindTargetObject", KC(KB::Gamepad(B::South)));
		setActPad("BindSublightBoostToggle", KC(KB::Gamepad(B::East)));
		setActPad("BindToggleHardpoints", KC(KB::Gamepad(B::West)));
		setActPad("BindFrameShiftDrive", KC(KB::Gamepad(B::North)));

		setActPad("BindCycleSubsystemsNext", KC(KB::Gamepad(B::DpadUp), KB::Gamepad(B::South)));
		setActPad("BindSelectHighestThreat", KC(KB::Gamepad(B::DpadDown), KB::Gamepad(B::South)));
		setActPad("BindCycleTargetsNext", KC(KB::Gamepad(B::DpadLeft), KB::Gamepad(B::South)));
		setActPad("BindCycleHostiles", KC(KB::Gamepad(B::DpadRight), KB::Gamepad(B::South)));
		setActPad("BindRadarZoomIn", KC(KB::Gamepad(B::L1), KB::Gamepad(B::South)));
		setActPad("BindRadarZoomOut", KC(KB::Gamepad(B::R1), KB::Gamepad(B::South)));

		setActPad("BindToggleTransponder", KC(KB::Gamepad(B::L1), KB::Gamepad(B::East)));
		setActPad("BindTriggerECM", KC(KB::Gamepad(B::R1), KB::Gamepad(B::East)));
		setActPad("BindToggleRotationDamping", KC(KB::Gamepad(B::DpadUp), KB::Gamepad(B::East)));
		setActPad("BindToggleLandingGear", KC(KB::Gamepad(B::DpadDown), KB::Gamepad(B::East)));
		setActPad("BindToggleShipLights", KC(KB::Gamepad(B::DpadLeft), KB::Gamepad(B::East)));
		setActPad("BindCycleCameraMode", KC(KB::Gamepad(B::DpadRight), KB::Gamepad(B::East)));

		setActPad("BindCycleFireGroupPrev", KC(KB::Gamepad(B::L1), KB::Gamepad(B::West)));
		setActPad("BindCycleFireGroupNext", KC(KB::Gamepad(B::R1), KB::Gamepad(B::West)));
		setActPad("BindOpenCommsOrStation", KC(KB::Gamepad(B::DpadUp), KB::Gamepad(B::West)));
		setActPad("BindOpenInfoView", KC(KB::Gamepad(B::DpadDown), KB::Gamepad(B::West)));
		setActPad("BindFocusLeftSidebar", KC(KB::Gamepad(B::DpadLeft), KB::Gamepad(B::West)));
		setActPad("BindFocusRightSidebar", KC(KB::Gamepad(B::DpadRight), KB::Gamepad(B::West)));

		setActPad("BindDiscoveryScan", KC(KB::Gamepad(B::L1), KB::Gamepad(B::North)));
		setActPad("BindOpenSurfaceOrScanner", KC(KB::Gamepad(B::R1), KB::Gamepad(B::North)));
		setActPad("BindToggleSupercruise", KC(KB::Gamepad(B::DpadDown), KB::Gamepad(B::North)));
		setActPad("BindOpenSectorMap", KC(KB::Gamepad(B::DpadLeft), KB::Gamepad(B::North)));
		setActPad("BindOpenSystemMap", KC(KB::Gamepad(B::DpadRight), KB::Gamepad(B::North)));

		setActPad("BindToggleHeadlook", KC(KB::Gamepad(B::R3)));
		setActPad("BindToggleShipInternals", KC(KB::Gamepad(B::Select)));
		setActPad("BindOpenGameMenu", KC(KB::Gamepad(B::Start)));

		setActPad("BindUiConfirm", KC(KB::Gamepad(m_gamepadSwapConfirmCancel ? B::East : B::South)));
		setActPad("BindUiCancel", KC(KB::Gamepad(m_gamepadSwapConfirmCancel ? B::South : B::East)));
		setActPad("BindUiTabPrev", KC(KB::Gamepad(B::L1)));
		setActPad("BindUiTabNext", KC(KB::Gamepad(B::R1)));
		setActPad("BindUiPanePrev", KC(KB::Gamepad(B::L2)));
		setActPad("BindUiPaneNext", KC(KB::Gamepad(B::R2)));
		setActPad("BindUiSecondary", KC(KB::Gamepad(B::West)));
		setActPad("BindUiQuickAction", KC(KB::Gamepad(B::North)));
		setActPad("BindUiMenu", KC(KB::Gamepad(B::Start)));

		if (m_config) {
			m_config->SetString("GamepadPreset", presetName);
			m_config->Save();
		}
		MarkBindingsDirty();
	}
}

/*

	INPUT DEVICE MANAGEMENT ROUTINES

*/

void Manager::UpdateMouseGrab()
{
	if (!m_window)
		return;
	const bool shouldGrab = m_capturingMouse || (m_heldMouseButtons != 0);
	if (shouldGrab != m_mouseGrabbed) {
		SDL_SetWindowMouseGrab(m_window, shouldGrab ? SDL_TRUE : SDL_FALSE);
		m_mouseGrabbed = shouldGrab;
	}
}

void Manager::HandleRawMouseButton(const SDL_MouseButtonEvent &ev)
{
	if (ev.button >= 32)
		return;
	const uint32_t mask = (1u << ev.button);
	if (ev.type == SDL_MOUSEBUTTONDOWN) {
		m_heldMouseButtons |= mask;
	} else if (ev.type == SDL_MOUSEBUTTONUP) {
		m_heldMouseButtons &= ~mask;
	}
	UpdateMouseGrab();
}

void Manager::SyncMouseGrab()
{
	if (!m_window)
		return;
	SDL_SetRelativeMouseMode(m_capturingMouse ? SDL_TRUE : SDL_FALSE);
	const bool shouldGrab = m_capturingMouse || (m_heldMouseButtons != 0);
	SDL_SetWindowMouseGrab(m_window, shouldGrab ? SDL_TRUE : SDL_FALSE);
	m_mouseGrabbed = shouldGrab;
}

void Manager::OnWindowFocusLost()
{
	m_heldMouseButtons = 0;
	ClearAllInput();
	if (m_window)
		SDL_SetWindowMouseGrab(m_window, SDL_FALSE);
	m_mouseGrabbed = false;
}

void Manager::SetCapturingMouse(bool grabbed)
{
	// early-out to avoid changing (possibly) expensive WM state
	if (grabbed == m_capturingMouse)
		return;

	m_capturingMouse = grabbed;
	SDL_SetRelativeMouseMode(grabbed ? SDL_TRUE : SDL_FALSE);
	// Re-apply window mouse grab after toggling relative mode so an active
	// drag confinement grab is preserved even when relative mode turns off.
	if (m_window) {
		const bool shouldGrab = m_capturingMouse || (m_heldMouseButtons != 0);
		SDL_SetWindowMouseGrab(m_window, shouldGrab ? SDL_TRUE : SDL_FALSE);
		m_mouseGrabbed = shouldGrab;
	}
}

void Manager::ClearMouse()
{
	mouseButton.fill(0);
	mouseMotion.fill(0);
}

void Manager::ClearAllInput()
{
	m_heldMouseButtons = 0;
	SetCapturingMouse(false);
	UpdateMouseGrab();
	ClearMouse();
	keyState.clear();
	keyModState = 0;
	m_modifiers.clear();

	for (auto *frame : m_inputFrames) {
		ClearInputFrameState(frame);
	}
	for (auto *action : m_activeActions) {
		action->binding.m_active = false;
		action->binding.m_queuedEvents = 0;
		action->binding2.m_active = false;
		action->binding2.m_queuedEvents = 0;
		if (action->m_active) {
			action->m_active = false;
			action->onReleased.emit();
		}
	}
	for (auto *axis : m_activeAxes) {
		axis->negative.m_active = false;
		axis->negative.m_queuedEvents = false;
		axis->positive.m_active = false;
		axis->positive.m_queuedEvents = false;
		if (axis->m_value != 0.0) {
			axis->m_value = 0.0;
			axis->onAxisValue.emit(0.0);
		}
	}
}

float Manager::GetMoveSpeedShiftModifier()
{
	// Suggestion: make x1000 speed on pressing both keys?
	if (KeyState(SDLK_LSHIFT)) return 100.f;
	if (KeyState(SDLK_RSHIFT)) return 10.f;
	return 1;
}
