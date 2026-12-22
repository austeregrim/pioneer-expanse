// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "GuiApplication.h"
#include "IniConfig.h"
#include "Input.h"
#include "OS.h"

#include <SDL.h>
#include <SDL_video.h>
#include "core/Log.h"
#include <algorithm>
#include <cmath>
#include "graphics/Drawables.h"
#include "graphics/Graphics.h"
#include "graphics/RenderState.h"
#include "graphics/RenderTarget.h"
#include "graphics/Renderer.h"
#include "graphics/Texture.h"
#include "pigui/PiGui.h"
#include "pigui/PiGuiRenderer.h"
#include "profiler/Profiler.h"
#include "versioningInfo.h"

GuiApplication::GuiApplication(const std::string &title) :
	Application(), m_applicationTitle(title)
{}

GuiApplication::~GuiApplication()
{ }

void GuiApplication::BeginFrame()
{
	PROFILE_SCOPED()

	ApplyPendingWindowChanges();

	m_renderer->SetRenderTarget(m_renderTarget.get());
	m_renderer->SetViewport({ 0, 0, m_renderer->GetWindowWidth(), m_renderer->GetWindowHeight() });
	m_renderer->ClearScreen();

	m_renderer->BeginFrame();
	m_input->NewFrame();
}

void GuiApplication::EndFrame()
{
	PROFILE_SCOPED()

	m_renderer->FlushCommandBuffers();
	m_renderer->EndFrame();
	m_renderer->SwapBuffers();
}

Graphics::RenderTarget *GuiApplication::CreateRenderTarget(const Graphics::Settings &settings)
{
	Graphics::RenderTargetDesc rtDesc = {
		uint16_t(settings.width), uint16_t(settings.height),
		Graphics::TEXTURE_RGBA_8888,
		Graphics::TEXTURE_DEPTH, true,
		uint16_t(settings.requestedSamples)
	};

	return m_renderer->CreateRenderTarget(rtDesc);
}

void GuiApplication::SetSceneResolutionScale(float scale)
{
	const float clamped = std::clamp(scale, 0.25f, 1.0f);
	if (std::fabs(clamped - m_sceneResolutionScale) > 0.001f) {
		m_sceneResolutionScale = clamped;
		m_sceneRenderTarget.reset();
	}
}

void GuiApplication::BeginSceneRenderPass(float scaleOverride)
{
	if (!m_renderer || !m_renderTarget)
		return;
	const float effectiveScale = (scaleOverride > 0.0f) ? std::clamp(scaleOverride, 0.25f, 1.0f) : m_sceneResolutionScale;
	if (effectiveScale >= 0.99f || m_renderTarget->GetDesc().numSamples > 0)
		return;

	const int winW = m_renderTarget->GetDesc().width;
	const int winH = m_renderTarget->GetDesc().height;
	const int sceneW = std::max(1, int(std::lround(winW * effectiveScale)));
	const int sceneH = std::max(1, int(std::lround(winH * effectiveScale)));
	if (sceneW >= winW && sceneH >= winH)
		return;

	if (!m_sceneRenderTarget ||
		m_sceneRenderTarget->GetDesc().width != uint16_t(sceneW) ||
		m_sceneRenderTarget->GetDesc().height != uint16_t(sceneH)) {
		m_renderer->FlushCommandBuffers();
		Graphics::RenderTargetDesc rtDesc = {
			uint16_t(sceneW), uint16_t(sceneH),
			Graphics::TEXTURE_RGBA_8888,
			Graphics::TEXTURE_DEPTH, true,
			0
		};
		m_sceneRenderTarget.reset(m_renderer->CreateRenderTarget(rtDesc));
		if (!m_sceneRenderTarget)
			return;
	}

	m_renderer->SetRenderTarget(m_sceneRenderTarget.get());
	m_renderer->SetViewport({ 0, 0, sceneW, sceneH });
	m_renderer->ClearScreen();
}

void GuiApplication::EndSceneRenderPass()
{
	if (!m_renderer || !m_renderTarget || !m_sceneRenderTarget)
		return;
	if (m_renderer->GetRenderTarget() != m_sceneRenderTarget.get())
		return;

	const int sceneW = m_sceneRenderTarget->GetDesc().width;
	const int sceneH = m_sceneRenderTarget->GetDesc().height;
	const int winW = m_renderTarget->GetDesc().width;
	const int winH = m_renderTarget->GetDesc().height;

	m_renderer->FlushCommandBuffers();
	m_renderer->CopyRenderTarget(
		m_sceneRenderTarget.get(),
		m_renderTarget.get(),
		{ 0, 0, sceneW, sceneH },
		{ 0, 0, winW, winH },
		true);
	m_renderer->SetRenderTarget(m_renderTarget.get());
	m_renderer->SetViewport({ 0, 0, winW, winH });
}

void GuiApplication::RequestWindowMode(Graphics::WindowMode mode, int width, int height)
{
	m_pendingWindowMode = mode;
	m_pendingWidth = width;
	m_pendingHeight = height;
	m_pendingWindowChange = true;
}

void GuiApplication::ApplyPendingWindowChanges()
{
	if (!m_pendingWindowChange)
		return;
	m_pendingWindowChange = false;

	if (!m_renderer)
		return;
	SDL_Window *win = m_renderer->GetSDLWindow();
	if (!win)
		return;

	int displayIdx = SDL_GetWindowDisplayIndex(win);
	if (displayIdx < 0)
		displayIdx = 0;

	const Uint32 curFlags = SDL_GetWindowFlags(win);
	const Graphics::WindowMode mode = m_pendingWindowMode;
	const int w = m_pendingWidth;
	const int h = m_pendingHeight;

	// Exclusive fullscreen should minimize on focus loss; windowed and borderless should stay visible
	SDL_SetHint(SDL_HINT_VIDEO_MINIMIZE_ON_FOCUS_LOSS, (mode == Graphics::WINDOW_MODE_FULLSCREEN) ? "1" : "0");

	if (mode == Graphics::WINDOW_MODE_WINDOWED) {
		SDL_SetWindowFullscreen(win, 0);
		SDL_SetWindowBordered(win, SDL_TRUE);
		SDL_RestoreWindow(win);
		if (w > 0 && h > 0)
			SDL_SetWindowSize(win, w, h);
		SDL_SetWindowPosition(win, SDL_WINDOWPOS_CENTERED_DISPLAY(displayIdx), SDL_WINDOWPOS_CENTERED_DISPLAY(displayIdx));
	} else if (mode == Graphics::WINDOW_MODE_BORDERLESS) {
		// Exit exclusive fullscreen first so X11 restores desktop video mode cleanly
		if ((curFlags & SDL_WINDOW_FULLSCREEN_DESKTOP) == SDL_WINDOW_FULLSCREEN)
			SDL_SetWindowFullscreen(win, 0);
		SDL_SetWindowFullscreen(win, SDL_WINDOW_FULLSCREEN_DESKTOP);
	} else if (mode == Graphics::WINDOW_MODE_FULLSCREEN) {
		if ((curFlags & SDL_WINDOW_FULLSCREEN_DESKTOP) == SDL_WINDOW_FULLSCREEN_DESKTOP)
			SDL_SetWindowFullscreen(win, 0);
		if (w > 0 && h > 0) {
			SDL_DisplayMode desired = {};
			desired.w = w;
			desired.h = h;
			SDL_DisplayMode closest = {};
			if (SDL_GetClosestDisplayMode(displayIdx, &desired, &closest))
				SDL_SetWindowDisplayMode(win, &closest);
		}
		SDL_SetWindowFullscreen(win, SDL_WINDOW_FULLSCREEN);
	}

	m_settings.windowMode = mode;
	OnWindowResized();

	if (m_input)
		m_input->SyncMouseGrab();
}

void GuiApplication::OnWindowResized()
{
	// Let the renderer determine the new size of the backbuffer
	m_renderer->OnWindowResized();

	if (!m_renderTarget)
		return;

	// Check to see if we need to resize the render target (events are flushed after BeginFrame)
	Graphics::RenderTargetDesc rtDesc = m_renderTarget->GetDesc();
	int width = m_renderer->GetWindowWidth();
	int height = m_renderer->GetWindowHeight();
	if (width <= 0 || height <= 0)
		return;

	// To avoid a one-frame delay, we need to recreate the render target now, rather than next frame
	if (width != m_renderTarget->GetDesc().width || height != m_renderTarget->GetDesc().height) {
		// Flush all commands using the prior render target
		m_renderer->FlushCommandBuffers();
		m_renderer->SetRenderTarget(nullptr);

		// Copy the existing render target settings (MSAA etc.) and resize
		rtDesc.width = width;
		rtDesc.height = height;
		m_renderTarget.reset(m_renderer->CreateRenderTarget(rtDesc));
		m_sceneRenderTarget.reset();

		// Setup the new render target for rendering
		m_renderer->SetRenderTarget(m_renderTarget.get());
		m_renderer->SetViewport({ 0, 0, width, height });
		m_renderer->ClearScreen();

		m_settings.width = width;
		m_settings.height = height;
		OnWindowSizeChanged(width, height);
	}
}

void GuiApplication::PollEvents()
{
	PROFILE_SCOPED()
	SDL_Event event;

	while (SDL_PollEvent(&event)) {

		if (event.type == SDL_QUIT) {
			RequestQuit();
		}

#ifdef __ANDROID__
		if (event.type == SDL_APP_WILLENTERBACKGROUND) {
			OnWindowKeyboardFocusChanged(false);
		} else if (event.type == SDL_APP_DIDENTERFOREGROUND) {
			OnWindowKeyboardFocusChanged(true);
		}
#endif

		if (event.type == SDL_WINDOWEVENT ) {
			switch (event.window.event) {
			case SDL_WINDOWEVENT_MINIMIZED:
#ifdef __ANDROID__
				OnWindowKeyboardFocusChanged(false);
#endif
				break;
			case SDL_WINDOWEVENT_RESIZED:
			case SDL_WINDOWEVENT_SIZE_CHANGED:
				OnWindowResized();
				break;
			case SDL_WINDOWEVENT_ENTER:
				// Triggered when mouse enters the application window. This occurs
				// after the keyboard focus is gained as this does not trigger
				// when the mouse is over the window decorations.
				//printf("GuiApplication::PollEvents() - mouse entered\n");
				break;
			case SDL_WINDOWEVENT_LEAVE:
				// Triggered when mouse leaves the application window. This occurs
				// before the keyboard focus is lost as this already triggers
				// when the mouse is over the window decorations.
				//printf("GuiApplication::PollEvents() - mouse left\n");
				break;
			case SDL_WINDOWEVENT_FOCUS_GAINED:
				// Triggered when the window gains keyboard focus
				//printf("GuiApplication::PollEvents() - keyboard focus gained\n");
				OnWindowKeyboardFocusChanged(true);
				break;
			case SDL_WINDOWEVENT_FOCUS_LOST:
				// Triggered when the window loses keyboard focus
				//printf("GuiApplication::PollEvents() - keyboard focus lost\n");
				if (m_input)
					m_input->OnWindowFocusLost();
				OnWindowKeyboardFocusChanged(false);
				break;
			default:
				break;
			}
		}

		// Route SDL_GameController events cleanly by active input mode.
		// Input::Manager is the single owner of SDL_GameController handles; PiGui::NewFrame feeds
		// remapped ImGuiKey_Gamepad* directly from Input::Manager in UI_NAV / MODAL mode.
		if (event.type == SDL_CONTROLLERBUTTONDOWN || event.type == SDL_CONTROLLERBUTTONUP ||
			event.type == SDL_CONTROLLERAXISMOTION || event.type == SDL_CONTROLLERDEVICEADDED ||
			event.type == SDL_CONTROLLERDEVICEREMOVED) {
			if (PiGui::IsBindCaptureActive() || PiGui::IsGamepadNavEnabled()) {
				if (m_input)
					m_input->HandleGamepadStateOnly(event);
				continue;
			}
			// FLIGHT / MAP_3D mode: dispatch flight bindings and bypass ImGui
			if (m_input)
				m_input->HandleSDLEvent(event);
			continue;
		}

		// Always let deliberate mouse/keyboard/touch events restore MouseKeyboard mode before ImGui filters them,
		// so clicking/tapping a button right after using a gamepad lands accurately on the pointer.
		if (m_input && m_input->NotifyRawEventForDeviceSwitch(event)) {
			const bool isFingerEvent = (event.type == SDL_FINGERDOWN || event.type == SDL_FINGERMOTION || event.type == SDL_FINGERUP);
			if (!isFingerEvent) {
				PiGui::SyncMousePosFromSDL();
			}
		}

#ifdef __ANDROID__
		if (event.type == SDL_KEYUP &&
			(event.key.keysym.sym == SDLK_AC_BACK || event.key.keysym.scancode == SDL_SCANCODE_AC_BACK)) {
			PiGui::TriggerAndroidBack();
			continue;
		}
		if (event.type == SDL_KEYDOWN &&
			(event.key.keysym.sym == SDLK_AC_BACK || event.key.keysym.scancode == SDL_SCANCODE_AC_BACK)) {
			continue;
		}
#endif

		m_pigui->ProcessEvent(&event);

		// Track raw button state so pointer confinement during drags covers both ImGui and 3D views
		if (m_input && (event.type == SDL_MOUSEBUTTONDOWN || event.type == SDL_MOUSEBUTTONUP)) {
			m_input->HandleRawMouseButton(event.button);
		}

		// Input system takes priority over mouse events when capturing the mouse
		if (PiGui::WantCaptureMouse() && !m_input->IsCapturingMouse()) {
			// don't process mouse event any further, imgui already handled it
			switch (event.type) {
			case SDL_MOUSEBUTTONUP:
				// Always deliver button-up if Input::Manager currently considers that button held
				if (m_input && m_input->MouseButtonState(event.button.button))
					break;
				continue;
			case SDL_MOUSEBUTTONDOWN:
			case SDL_MOUSEWHEEL:
			case SDL_MOUSEMOTION:
				continue;
			default: break;
			}
		}
		if (PiGui::WantCaptureKeyboard()) {
			// don't process keyboard event any further, imgui already handled it
			switch (event.type) {
			case SDL_KEYDOWN:
			case SDL_KEYUP:
			case SDL_TEXTINPUT:
				continue;
			default: break;
			}
		}

		m_input->HandleSDLEvent(event);
	}
}

void GuiApplication::DispatchEvents()
{
	m_input->DispatchEvents();
}

void GuiApplication::HandleEvents()
{
	PollEvents();
	DispatchEvents();
}

void GuiApplication::SetupProfiler(IniConfig *config)
{
	// Setup common profiling parameters from the config file
	bool profileSlow   = config->Int("ProfileSlowFrames", 0);
	bool profileZones  = config->Int("ProfilerZoneOutput", 0);
	bool profileTraces = config->Int("ProfilerTraceOutput", 0);

	SetProfilerPath("profiler/");
	SetProfileSlowFrames(profileSlow);
	SetProfileZones(profileZones || profileTraces);
	SetProfileTrace(profileTraces);
}

Graphics::Renderer *GuiApplication::StartupRenderer(IniConfig *config, bool hidden, bool resizable)
{
	PROFILE_SCOPED()

	const int rawMode = config->Int("StartFullscreen");
	Graphics::WindowMode windowMode = Graphics::WINDOW_MODE_WINDOWED;
	if (rawMode == Graphics::WINDOW_MODE_FULLSCREEN)
		windowMode = Graphics::WINDOW_MODE_FULLSCREEN;
	else if (rawMode == Graphics::WINDOW_MODE_BORDERLESS)
		windowMode = Graphics::WINDOW_MODE_BORDERLESS;

	// Initialize SDL
	PROFILE_START_DESC("SDL_Init")
	// Always map game controller face buttons by physical diamond position (South/East/West/North),
	// never by printed A/B/X/Y labels (prevents swaps on 8BitDo/Anbernic/Switch pads and streaming).
	SDL_SetHint(SDL_HINT_GAMECONTROLLER_USE_BUTTON_LABELS, "0");
	// Exclusive fullscreen should minimize on focus loss; windowed and borderless should stay visible
	SDL_SetHint(SDL_HINT_VIDEO_MINIMIZE_ON_FOCUS_LOSS, (windowMode == Graphics::WINDOW_MODE_FULLSCREEN) ? "1" : "0");
	Uint32 sdlInitFlags = SDL_INIT_VIDEO | SDL_INIT_JOYSTICK | SDL_INIT_GAMECONTROLLER;
	if (SDL_Init(sdlInitFlags) < 0) {
		Error("SDL initialization failed: %s\n", SDL_GetError());
	}
	PROFILE_STOP()

	OutputVersioningInfo();

	// determine what renderer we should use, default to Opengl 3.x
	const std::string rendererName = config->String("RendererName", Graphics::RendererNameFromType(Graphics::RENDERER_OPENGL_3x));
	// if we add new renderer types, make sure to update this logic
	Graphics::RendererType rType = Graphics::RENDERER_OPENGL_3x;

	Graphics::Settings videoSettings = {};
	videoSettings.rendererType = rType;
	videoSettings.width = config->Int("ScrWidth");
	videoSettings.height = config->Int("ScrHeight");
	videoSettings.windowMode = windowMode;
	videoSettings.canBeResized = resizable;
	videoSettings.hidden = hidden;
	videoSettings.requestedSamples = config->Int("AntiAliasingMode");
	videoSettings.vsync = (config->Int("VSync") != 0);
	videoSettings.useTextureCompression = (config->Int("UseTextureCompression") != 0);
	const int aniso = config->Int("UseAnisotropicFiltering");
	videoSettings.useAnisotropicFiltering = (aniso != 0);
	videoSettings.anisoSamples = (aniso == 1) ? 16 : aniso;
	videoSettings.enableDebugMessages = (config->Int("EnableGLDebug") != 0);
	videoSettings.gl3ForwardCompatible = (config->Int("GL3ForwardCompatible") != 0);
	videoSettings.iconFile = OS::GetIconFilename();
	videoSettings.title = m_applicationTitle.c_str();

	m_renderer.reset(Graphics::Init(videoSettings));
	videoSettings.width = m_renderer->GetWindowWidth();
	videoSettings.height = m_renderer->GetWindowHeight();
	m_renderTarget.reset(CreateRenderTarget(videoSettings));

	m_settings = videoSettings;

	return m_renderer.get();
}

void GuiApplication::ShutdownRenderer()
{
	PROFILE_SCOPED()
	m_sceneRenderTarget.reset();
	m_renderTarget.reset();
	m_renderer.reset();

	SDL_QuitSubSystem(SDL_INIT_VIDEO);
}

Input::Manager *GuiApplication::StartupInput(IniConfig *config)
{
	PROFILE_SCOPED()
	m_input.reset(new Input::Manager(config, m_renderer->GetSDLWindow()));

	return m_input.get();
}

void GuiApplication::ShutdownInput()
{
	PROFILE_SCOPED()
	m_input.reset();
}

PiGui::Instance *GuiApplication::StartupPiGui()
{
	PROFILE_SCOPED()
	m_pigui.Reset(new PiGui::Instance(this));
	m_pigui->Init(GetRenderer());
	return m_pigui.Get();
}

void GuiApplication::ShutdownPiGui()
{
	PROFILE_SCOPED()
	m_pigui->Uninit();
	m_pigui.Reset();
}
