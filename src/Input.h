// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#ifndef INPUT_H
#define INPUT_H

#include "InputBindings.h"

#include <SDL_gamecontroller.h>
#include <SDL_joystick.h>
#include <algorithm>
#include <array>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

class IniConfig;

// Macro to simplify registering input bindings in the codebase
// TODO: evaluate if registering key bindings via lua / json file works better
#define REGISTER_INPUT_BINDING(name)                                   \
	namespace name##Input                                              \
	{                                                                  \
		void Register(Input::Manager *input);                          \
		bool name##Registered = Input::AddBindingRegistrar(&Register); \
	}                                                                  \
	void name##Input::Register(Input::Manager *input)

namespace Input {
	class Manager;

	// The Page->Group->Binding system serves as a thin veneer for the UI to make
	// sane reasonings about how to structure the Options dialog.
	struct BindingGroup {
		enum EntryType : uint8_t {
			ENTRY_ACTION,
			ENTRY_AXIS
		};

		std::map<std::string, EntryType> bindings;
	};

	struct BindingPage {
		BindingGroup *GetBindingGroup(const std::string &id) { return &groups[id]; }

		std::map<std::string, BindingGroup> groups;
	};

	struct InputFrame {
		using Axis = InputBindings::Axis;
		using Action = InputBindings::Action;

		InputFrame(Input::Manager *man, bool modal = false, std::string_view id = "") :
			manager(man),
			modal(modal),
			id(id)
		{}

		std::vector<Action *> actions;
		std::vector<Axis *> axes;

		// Must set this to a valid Input::Manager instance before using AddAction / AddAxis
		Manager *manager = nullptr;
		bool active = false;
		bool modal = false;
		std::string id;

		// Call this at startup to register all the bindings associated with the frame.
		virtual void RegisterBindings(){};

		Action *AddAction(const std::string &id);
		Axis *AddAxis(const std::string &id);

		Action *AddAction(Action *action);
		Axis *AddAxis(Axis *axis);
	};

	struct JoystickInfo {
		struct Axis {
			float value = 0.0;
			float deadzone = 0.1;
			float curve = 1.0;
			bool zeroToOne = false;
		};

		SDL_Joystick *joystick;
		SDL_JoystickGUID guid;
		std::string name;

		std::vector<bool> buttons;
		std::vector<int> hats;

		std::vector<Axis> axes;
	};

	void InitJoysticks(IniConfig *config);
	std::vector<JoystickInfo> &GetJoysticks();

	// User display name for the joystick from the API/OS.
	std::string JoystickName(int joystick);
	// fetch the GUID for the named joystick
	SDL_JoystickGUID JoystickGUID(int joystick);
	std::string JoystickGUIDString(int joystick);
	// update the joystick's saved configuration
	void SaveJoystickConfig(uint32_t joystick, IniConfig *config);

	// reverse map a JoystickGUID to the actual internal ID.
	int JoystickFromGUIDString(const std::string &guid);
	int JoystickFromGUIDString(const char *guid);
	int JoystickFromGUID(SDL_JoystickGUID guid);

	int JoystickFromID(SDL_JoystickID id);
	// map SDL joystick instance ID to internal ID
	void AddJoystickID(SDL_JoystickID sdl_id, uint32_t internal_id);

	// An adapter to decouple input frame creation from input binding registration.
	// The functions registered via AddBindingRegistrar should be thread-safe and
	// should not depend on anything but the manager object being passed in.
	// The registrars are guaranteed to be called after static initialization has finished.
	std::vector<sigc::slot<void, Input::Manager *>> &GetBindingRegistration();
	bool AddBindingRegistrar(sigc::slot<void, Input::Manager *> &&fn);
} // namespace Input

class Input::Manager {
public:
	enum class LastInputDevice : uint8_t {
		MouseKeyboard = 0,
		Gamepad = 1
	};

	struct HeldChordSlot {
		std::string actionId;
		InputBindings::KeyBinding activator;
		InputBindings::KeyBinding extraModifier;
	};

	struct HeldChordInfo {
		InputBindings::KeyBinding modifier;
		std::string tapActionId;
		double holdDuration = 0.0;
		std::vector<HeldChordSlot> slots;
	};

	// Pure helper for analog-trigger virtual digital button hysteresis (unit-tested).
	static bool StepTriggerHysteresis(bool currentState, float value, float pressThresh = 0.35f, float releaseThresh = 0.25f)
	{
		if (currentState)
			return value > releaseThresh;
		return value >= pressThresh;
	}

	Manager(IniConfig *config, SDL_Window *window);
	~Manager();
	void InitGame();

	// Call this at the start of a frame, before passing SDL events in
	void NewFrame();

	// Call once per SDL event, handles updating all internal state
	void HandleSDLEvent(SDL_Event &ev);

	// Call immediately after processing events, dispatches events to Action / Axis bindings.
	void DispatchEvents();

	BindingPage *GetBindingPage(const std::string &id) { return &bindingPages[id]; }
	const std::map<std::string, BindingPage>& GetBindingPages() const { return bindingPages; }

	// Pushes an InputFrame onto the input stack.
	bool AddInputFrame(InputFrame *frame);

	// Get a read-only list of input frames.
	const std::vector<InputFrame *> &GetInputFrames() { return m_inputFrames; }

	// Check if a specific input frame is currently on the stack.
	bool HasInputFrame(InputFrame *frame);

	// Remove an arbitrary input frame from the input stack.
	void RemoveInputFrame(InputFrame *frame);

	// Inform the input system that a binding or frame was changed this frame.
	void MarkBindingsDirty() { m_frameListChanged = true; }

	// Creates a new action binding, copying the provided binding.
	// The returned binding pointer points to the actual binding.
	InputBindings::Action *AddActionBinding(const std::string &id, BindingGroup *group, InputBindings::Action &&binding);
	InputBindings::Action *GetActionBinding(const std::string &id);
	bool HasActionBinding(const std::string &id) const;

	// Creates a new axis binding, copying the provided binding.
	// The returned binding pointer points to the actual binding.
	InputBindings::Axis *AddAxisBinding(const std::string &id, BindingGroup *group, InputBindings::Axis &&binding);
	InputBindings::Axis *GetAxisBinding(const std::string &id);
	bool HasAxisBinding(const std::string &id) const;

	// Call EnableBindings() to temporarily disable handling input bindings while
	// you're recording a new input binding or are in a modal window.
	void EnableBindings(bool enabled) { m_enableBindings = enabled; }

	// Save the given action or axis bindings back to the config
	void SaveActionBinding(InputBindings::Action *action, const std::string &id);
	void SaveAxisBinding(InputBindings::Axis *axis, const std::string &id);

	bool KeyState(SDL_Keycode k) { return IsKeyDown(k); }

	// returns true if key K is currently pressed
	bool IsKeyDown(SDL_Keycode k) { return keyState[k] & 0x3; }

	// returns true if key K was pressed this frame
	bool IsKeyPressed(SDL_Keycode k) { return keyState[k] == 1; }

	// returns true if key K was released this frame
	bool IsKeyReleased(SDL_Keycode k) { return keyState[k] == 4; }

	int KeyModState() { return keyModState; }

	int JoystickButtonState(int joystick, int button);
	int JoystickHatState(int joystick, int hat);
	float JoystickAxisState(int joystick, int axis);

	bool IsJoystickEnabled() { return joystickEnabled; }
	void SetJoystickEnabled(bool state);

	// Canonical positional gamepad state
	int GetGamepadCount() const { return int(m_gameControllers.size()); }
	bool GetGamepadButtonState(InputBindings::GamepadButtonId btn) const;
	float GetGamepadAxisValue(InputBindings::GamepadAxisId axis) const;
	float GetGamepadAxisRaw(InputBindings::GamepadAxisId axis) const;

	LastInputDevice GetLastInputDevice() const { return m_lastInputDevice; }
	void SetLastInputDevice(LastInputDevice dev) { m_lastInputDevice = dev; }

	// Gamepad calibration & configuration
	float GetGamepadDeadzone() const { return m_gamepadDeadzone; }
	void SetGamepadDeadzone(float dz);
	float GetGamepadCurve() const { return m_gamepadCurve; }
	void SetGamepadCurve(float curve);
	float GetGamepadChordOverlayDelay() const { return m_chordOverlayDelay; }
	void SetGamepadChordOverlayDelay(float delay);
	float GetGamepadTapMaxDuration() const { return m_tapMaxDuration; }
	void SetGamepadTapMaxDuration(float dur);
	bool GetGamepadLandingOverride() const { return m_gamepadLandingOverride; }
	void SetGamepadLandingOverride(bool enabled);
	bool GetGamepadSwapConfirmCancel() const { return m_gamepadSwapConfirmCancel; }
	void SetGamepadSwapConfirmCancel(bool swap);
	bool GetGamepadSwapFaceAB() const { return m_gamepadSwapFaceAB; }
	void SetGamepadSwapFaceAB(bool swap);
	bool GetGamepadSwapFaceXY() const { return m_gamepadSwapFaceXY; }
	void SetGamepadSwapFaceXY(bool swap);
	bool GetGamepadInvertAxis(const std::string &axisName) const;
	void SetGamepadInvertAxis(const std::string &axisName, bool invert);

	// Dynamic modifier-agnostic hold-chord introspection (for live HUD overlay)
	bool GetHeldChordInfo(HeldChordInfo &out, double nowSec = -1.0) const;
	bool GetLastChordFired(std::string &outActionId, double &outAgeSec, double nowSec = -1.0) const;

	// Deterministic binding transition entry point (also used directly by unit tests)
	void ProcessBindingTransition(const InputBindings::KeyBinding &kb, InputBindings::Response r, double nowSec);

	// Update canonical gamepad button/axis state without dispatching flight bindings (used in UI_NAV mode)
	void HandleGamepadStateOnly(const SDL_Event &ev);

	// Clear any held chord modifier state (used when transitioning from FLIGHT into UI_NAV)
	void ClearHeldChordModifiers();

	// Called before ImGui event filtering so deliberate mouse/keyboard input always restores MouseKeyboard mode
	bool NotifyRawEventForDeviceSwitch(const SDL_Event &ev);

	// Apply a gamepad preset ("elite_expanse", "classic_pitch_roll", "clear_gamepad", "reset_all")
	void ApplyGamepadPreset(const std::string &presetName);

	// Check whether a specific SDL joystick instance is managed as a canonical GameController
	bool IsManagedGameController(SDL_JoystickID id) const { return m_gameControllers.count(id) > 0; }

	bool IsMouseYInvert() { return mouseYInvert; }
	void SetMouseYInvert(bool state);

	bool IsMouseButtonPressed(int button) { return mouseButton[button] == 1; }
	bool IsMouseButtonReleased(int button) { return mouseButton[button] == 4; }

	bool MouseButtonState(int button) { return mouseButton[button] & 3; }
	void SetMouseButtonState(int button, bool state) { mouseButton[button] = state; }

	void GetMousePosition(int position[2]);

	void GetMouseMotion(int motion[2])
	{
		std::copy_n(mouseMotion.data(), mouseMotion.size(), motion);
	}

	int GetMouseWheel() { return mouseWheel; }

	// Capturing the mouse hides the cursor, puts the mouse into relative mode,
	// and passes all mouse inputs to the input system, regardless of whether
	// ImGui is using them or not.
	bool IsCapturingMouse() const { return m_capturingMouse; }

	// Set whether the application would like to capture the mouse.
	// To avoid contention between different classes, please only call this when the state
	// has actually changed.
	void SetCapturingMouse(bool enabled);
	void HandleRawMouseButton(const SDL_MouseButtonEvent &ev);
	void SyncMouseGrab();
	void OnWindowFocusLost();
	void ClearMouse();
	void ClearAllInput();

	// Get the default speed modifier to apply to movement (scrolling, zooming...), depending on the "shift" keys.
	// This is a default value only, centralized here to promote uniform user expericience.
	float GetMoveSpeedShiftModifier();

	sigc::signal<void, SDL_Keysym *> onKeyPress;
	sigc::signal<void, SDL_Keysym *> onKeyRelease;
	sigc::signal<void, int, int, int> onMouseButtonUp;
	sigc::signal<void, int, int, int> onMouseButtonDown;
	sigc::signal<void, bool> onMouseWheel;

private:
	struct ModifierHoldState {
		double pressTimeSec = 0.0;
		bool chordConsumed = false;
		bool held = false;
		bool suppressOverlay = false;
	};

	void RebuildInputFrames();
	InputBindings::GamepadButtonId TranslateGamepadButton(int sdlControllerButton) const;
	void UpdateMouseGrab();
	bool GetModifierState(InputBindings::KeyChord *key);
	bool GetBindingState(InputBindings::KeyBinding &key);
	float GetAxisState(InputBindings::JoyAxis &axis);
	void OpenGameController(int deviceIndex);
	void CloseGameController(SDL_JoystickID instanceId);
	void UpdateGamepadAxes();
	void SyncUiConfirmCancelBindings();
	double CurrentTimeSec() const;

	SDL_Window *m_window;
	IniConfig *m_config;

	std::map<SDL_Keycode, uint8_t> keyState;
	int keyModState;
	std::array<char, 6> mouseButton;
	std::array<int, 2> mouseMotion;
	int mouseWheel;
	bool m_capturingMouse;
	uint32_t m_heldMouseButtons;
	bool m_mouseGrabbed;

	bool joystickEnabled;
	bool mouseYInvert;

	std::unordered_map<SDL_JoystickID, SDL_GameController *> m_gameControllers;
	std::array<bool, size_t(InputBindings::GamepadButtonId::COUNT)> m_padButtons{};
	std::array<float, size_t(InputBindings::GamepadAxisId::COUNT)> m_padAxes{};
	std::array<float, size_t(InputBindings::GamepadAxisId::COUNT)> m_padAxesRaw{};
	LastInputDevice m_lastInputDevice = LastInputDevice::MouseKeyboard;
	int m_accumMouseMotionForSwitch = 0;

	float m_gamepadDeadzone = 0.15f;
	float m_gamepadCurve = 1.4f;
	float m_chordOverlayDelay = 2.0f;
	float m_tapMaxDuration = 0.35f;
	bool m_gamepadLandingOverride = true;
	bool m_gamepadSwapConfirmCancel = false;
	bool m_gamepadSwapFaceAB = false;
	bool m_gamepadSwapFaceXY = false;
	bool m_gamepadInvertPitch = false;
	bool m_gamepadInvertYaw = false;
	bool m_gamepadInvertRoll = false;
	bool m_gamepadInvertHeadlook = false;

	std::map<std::string, BindingPage> bindingPages;
	std::map<std::string, InputBindings::Action> actionBindings;
	std::map<std::string, InputBindings::Axis> axisBindings;
	bool m_enableBindings;

	std::vector<InputFrame *> m_inputFrames;
	bool m_frameListChanged;

	std::vector<InputBindings::Action *> m_activeActions;
	std::vector<InputBindings::Axis *> m_activeAxes;

	std::map<InputBindings::KeyBinding, bool> m_modifiers;
	std::set<InputBindings::KeyBinding> m_dualRoleModifiers;
	std::map<InputBindings::KeyBinding, ModifierHoldState> m_modifierHolds;
	std::vector<InputBindings::KeyChord *> m_chords;
	std::map<InputBindings::KeyChord *, std::string> m_chordActionIds;
	std::string m_lastChordFiredId;
	double m_lastChordFiredTime = -10.0;
};

#endif
