// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "GameConfig.h"
#include "FileSystem.h"
#include "core/OS.h"

GameConfig::GameConfig(const map_string &override_)
{
	// set defaults
	std::map<std::string, std::string> &map = m_map[""];
	map["Lang"] = OS::GetUserLangCode();
	map["AMD_MESA_HACKS"] = "0";
	map["DisableSound"] = "0";
	map["StartFullscreen"] = "0"; // 0=Windowed, 1=Fullscreen, 2=Fullscreen Window (Borderless)
	map["ScrWidth"] = "1280";
	map["ScrHeight"] = "720";
	map["UIScaleFactor"] = "1";
	map["DetailCities"] = "1";
	map["DetailPlanets"] = "1";
	map["SfxVolume"] = "0.8";
	map["EnableJoystick"] = "1";
	map["InvertMouseY"] = "0";
	map["FOVVertical"] = "65";
	map["DisplayNavTunnel"] = "0";
	map["CompactRadar"] = "1";
	map["ConfirmQuit"] = "1";
	map["AudioBackend"] = "";
	map["MasterVolume"] = "0.8";
	map["MusicVolume"] = "0.8";
	map["MasterMuted"] = "0";
	map["SfxMuted"] = "0";
	map["MusicMuted"] = "0";
	map["BinauralRendering"] = "0";
	map["SectorViewXRotation"] = "-10.0";
	map["SectorViewZRotation"] = "0";
	map["SectorViewZoom"] = "2.0";
	map["SectorViewSphereScale"] = "0.75";
	map["MaxPhysicsCyclesPerRender"] = "4";
	map["AntiAliasingMode"] = "2";
	map["MaxFPS"] = "0"; // 0 = unlimited / off
	map["VolumetricRings"] = "3"; // 0=Disabled, 1=Low, 2=Medium, 3=High, 4=Extreme
	map["OrreryBeltStyle"] = "0"; // 0=Dotted Translucent Band, 1=Hatched Red Band, 2=Red Boundary Lines, 3=Flat Red Band, 4=Off
	map["WaterQuality"] = "2"; // 0=Low (fast flat), 1=Medium (1-layer waves), 2=High (2-layer FFT waves + foam), 3=Very High (4-cascade FFT waves)
	map["IceQuality"] = "3"; // 0=Off, 1=Low, 2=Medium, 3=High, 4=Extreme
	map["AtmosphereQuality"] = "3"; // 0=Off, 1=Low, 2=Medium, 3=High, 4=Extreme
	map["SurfaceScatterQuality"] = "3"; // 0=Off, 1=Low, 2=Medium, 3=High, 4=Extreme
	map["SurfaceScatterAmount"] = "2"; // 0=Low, 1=Medium, 2=High, 3=Very High, 4=Extreme
	map["WeatherEffectsQuality"] = "3"; // 0=Off, 1=Low, 2=Medium, 3=High, 4=Extreme
	map["RealisticScattering"] = "2"; // 0=Classic, 1=Fast Rayleigh/Mie, 2=Full Rayleigh/Mie
	map["EnhancedGraphics"] = "1"; // 0=Classic Fallback, 1=Enhanced Graphics (PBR, Glare, Lens Flare, etc.)
	map["HdrAutoExposure"] = "1"; // 0=Standard LDR, 1=HDR Auto-Exposure
	map["StarWhiteBalance"] = "1"; // 0=Raw Starlight, 1=Ship Viewscreen Star White Balance
	map["VacuumAcoustics"] = "1"; // 0=Off, 1=On (OpenAL EFX low-pass attenuation in vacuum)
	map["CockpitVoiceEnabled"] = "1"; // 0=Off, 1=On
	map["CockpitVoiceVolume"] = "0.85"; // 0.0..1.0
	map["CockpitVoicePack"] = "aria"; // Voice pack directory/prefix
	map["JoystickDeadzone"] = "0.2"; // 20% deadzone is common
	map["GamepadDeadzone"] = "0.15";
	map["GamepadCurve"] = "1.4";
	map["GamepadChordOverlayDelay"] = "2.0";
	map["GamepadTapMaxDuration"] = "0.35";
	map["GamepadLandingOverride"] = "1";
	map["GamepadSwapConfirmCancel"] = "0";
	map["GamepadSwapFaceAB"] = "0";
	map["GamepadSwapFaceXY"] = "0";
	map["GamepadInvertPitch"] = "0";
	map["GamepadInvertYaw"] = "0";
	map["GamepadInvertRoll"] = "0";
	map["GamepadInvertHeadlook"] = "0";
	map["GamepadPreset"] = "elite_expanse";
	map["DefaultLowThrustPower"] = "0.25";
	map["VSync"] = "1";
	map["UseTextureCompression"] = "1";
	map["SceneResolutionScale"] = "1.0";
	map["WorkerThreads"] = "0";
	map["SpeedLines"] = "0";
	map["EnableCockpit"] = "0";
	map["HudTrails"] = "0";
	map["EnableServerAgent"] = "0";
	map["AmountOfBackgroundStars"] = "1.0";
	map["StarFieldStarSizeFactor"] = "0.5";
	map["SkyboxFillerStars"] = "1"; // 0=Real galaxy catalog stars only, 1=Include procedural galactic filler stars
	map["ProceduralMilkyWay"] = "1"; // 0=Classic static skybox.dds, 1=Procedural 3D volumetric Milky Way baked per sector
	map["UseAnisotropicFiltering"] = "1";
	map["RendererName"] = "Opengl 3.x"; // default to our best renderer
	map["EnableGLDebug"] = "0";
	map["EnableGPUJobs"] = "1";
	map["GL3ForwardCompatible"] = "1";
	map["LogVerbose"] = "1";
	map["ProfileSlowFrames"] = "0";
	map["ProfilerZoneOutput"] = "0";
	map["CameraSmoothing"] = "0";
	map["AimingSensitivity"] = "1.0";
	map["EnableBlackBox"] = "0"; // Black box flight recorder diagnostics (0 = disabled, 1 = enabled)

#ifdef __ANDROID__
	// Plan Z mobile defaults: favor responsive frame pacing & low thermal draw
	// while keeping all Expanse strategic/economic systems fully enabled.
	map["StartFullscreen"] = "1";
	map["AntiAliasingMode"] = "0";
	map["RealisticScattering"] = "1";
	map["WaterQuality"] = "1";
	map["IceQuality"] = "1";
	map["AtmosphereQuality"] = "1";
	map["SurfaceScatterQuality"] = "1";
	map["SurfaceScatterAmount"] = "0";
	map["WeatherEffectsQuality"] = "1";
	map["VolumetricRings"] = "1";
	map["DetailPlanets"] = "0";
	map["DetailCities"] = "0";
	map["ProceduralMilkyWay"] = "0";
	map["MaxPhysicsCyclesPerRender"] = "2";
	map["WorkerThreads"] = "2";
	map["VacuumAcoustics"] = "0";
	map["AudioBackend"] = "SDL";
	map["SceneResolutionScale"] = "0"; // 0 = auto-cap 3D scene height to <= 720p
	map["MaxFPS"] = "60";
	map["LogVerbose"] = "1";
#endif

	Read(FileSystem::userFiles, "config.ini");

	for (auto i = override_.begin(); i != override_.end(); ++i) {
		const std::string &key = (*i).first;
		const std::string &val = (*i).second;
		map[key] = val;
	}
}
