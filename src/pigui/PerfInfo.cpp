// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "PerfInfo.h"
#include "Frame.h"
#include "Game.h"
#include "GameConfig.h"
#include "GeoSphere.h"
#include "Input.h"
#include "LuaPiGui.h"
#include "ObjectViewerView.h"
#include "Pi.h"
#include "Planet.h"
#include "Player.h"
#include "SectorView.h"
#include "Space.h"
#include "core/Log.h"
#include "graphics/Renderer.h"
#include "graphics/Stats.h"
#include "graphics/Texture.h"
#include "lua/Lua.h"
#include "lua/LuaManager.h"
#include "planet/WeatherSystem.h"
#include "scenegraph/Model.h"
#include "JsonUtils.h"
#include "FileSystem.h"

#include <fmt/core.h>
#include <imgui/imgui.h>
#include <algorithm>
#include <cstddef>
#include <fstream>
#include <functional>
#include <sstream>

#ifdef _WIN32
#include <windows.h>
// order of header includes matters, thanks Windows.h!
#include <psapi.h>
#endif

// using namespace PiGui;
using PerfInfo = PiGui::PerfInfo;

static constexpr double scale_MB = 1024.0 * 1024.0;

struct PerfInfo::ImGuiState {
	bool perfWindowOpen = true;
	bool updatePause = false;
	bool metricsWindowOpen = false;
	bool stackToolOpen = false;
	uint32_t playerModelDebugFlags = 0;

	bool textureCacheViewerOpen = false;

	std::map<std::string, std::vector<std::string>> indirectionMap;

	bool hasSelectedTexture = false;
	std::pair<std::string, std::string> selectedTexture;

	bool gpuTimersEnabled = true;
	bool sortPassesByGpu = true;
	bool hideZeroPasses = true;
	float copiedMsgTimer = 0.0f;

	std::array<float, size_t(Graphics::PerfPass::COUNT)> smoothGpuMs{};
	std::array<float, size_t(Graphics::PerfPass::COUNT)> peakGpuMs{};
	std::array<float, size_t(Graphics::PerfPass::COUNT)> smoothCpuMs{};
};

PerfInfo::CounterInfo::CounterInfo(const char *n, const char *u, uint32_t recent) :
	name(n),
	unit(u),
	numRecentSamples(recent)
{
	history.fill(0.f);
}

PerfInfo::PerfInfo() :
	m_fpsCounter("Frame Time", "ms"),
	m_physCounter("Update Time", "ms"),
	m_updateCounter("View Update", "ms"),
	m_draw3dCounter("Draw3D Record", "ms"),
	m_flushCounter("GL Flush", "ms"),
	m_piguiCounter("PiGui Time", "ms"),
	m_audioCounter("Audio Time", "ms"),
	m_swapCounter("Swap Wait", "ms"),
	m_gpuCounter("GPU Frame", "ms"),
	m_procMemCounter("Process memory usage", "MB", 1),
	m_luaMemCounter("Lua memory usage", "MB", 1),
	m_state(new ImGuiState({}))
{
}

PerfInfo::~PerfInfo()
{
	delete m_state;
}

// ============================================================================
//
// Hardware Performance Information
//
// ============================================================================

#define ignoreLine(f) f.ignore(std::numeric_limits<std::streamsize>::max(), '\n')
static PerfInfo::MemoryInfo GetMemoryInfo()
{
	PerfInfo::MemoryInfo ret{};
#if __linux__
	std::ifstream statusFile("/proc/self/status");
	while (statusFile.good() && !statusFile.eof()) {
		if (statusFile.peek() != 'V') {
			ignoreLine(statusFile);
			continue;
		}

		char statName[16] = { 0 };
		statusFile.getline(statName, 16, ':');

		if (strcmp(statName, "VmHWM") == 0) {
			statusFile >> ret.peakMemSize;
		} else if (strcmp(statName, "VmRSS") == 0) {
			statusFile >> ret.currentMemSize;
		}

		ignoreLine(statusFile);
	}
	statusFile.close();

#elif _WIN32
	// Get win32 memory count
	PROCESS_MEMORY_COUNTERS pmc;
	if (GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof(pmc))) {
		// convert from bytes to kilobytes
		ret.peakMemSize = pmc.PeakWorkingSetSize / 1024;
		ret.currentMemSize = pmc.WorkingSetSize / 1024;
	}
#elif __APPLE__
	// TODO: get OSX memory count
#endif

	return ret;
}
#undef ignoreLine

PerfInfo::CounterInfo &PerfInfo::GetCounter(CounterType ct)
{
	switch (ct) {
	case COUNTER_FPS: return m_fpsCounter;
	case COUNTER_PHYS: return m_physCounter;
	case COUNTER_UPDATE: return m_updateCounter;
	case COUNTER_DRAW3D: return m_draw3dCounter;
	case COUNTER_FLUSH: return m_flushCounter;
	case COUNTER_PIGUI: return m_piguiCounter;
	case COUNTER_AUDIO: return m_audioCounter;
	case COUNTER_SWAP: return m_swapCounter;
	case COUNTER_GPU: return m_gpuCounter;
	case COUNTER_PROCMEM: return m_procMemCounter;
	case COUNTER_LUAMEM: return m_luaMemCounter;
	// default value is never reached, calm down -Werror=return-type
	default: return m_fpsCounter;
	}
}

void PerfInfo::ClearCounter(CounterType ct)
{
	CounterInfo &counter = GetCounter(ct);
	counter.history.fill(0.);
	counter.average = 0.;
	counter.max = 0.;
	counter.min = 0.;
}

void PerfInfo::UpdateCounter(CounterType ct, float sample)
{
	// Don't accumulate new frames when performance data is paused.
	if (m_state->updatePause)
		return;

	CounterInfo &counter = GetCounter(ct);

	// Index of the first "recent" sample in the history buffer
	size_t recentSamplesIdx = counter.history.size() - counter.numRecentSamples;
	float oldestSample = counter.history.front();

	// Recalculate average values for the history range
	counter.average -= oldestSample / float(NUM_FRAMES);
	counter.average += sample / float(NUM_FRAMES);
	counter.recent -= counter.history[recentSamplesIdx] / float(counter.numRecentSamples);
	counter.recent += sample / float(counter.numRecentSamples);

	// Drop the oldest frame, append the new frame.
	std::move(counter.history.begin() + 1, counter.history.end(), counter.history.begin());
	counter.history[NUM_FRAMES - 1] = sample;

	// The stored min/max value is invalidated if:
	// 1. The new sample lies outside the existing range
	// 2. The retired sample is exactly equal to the current minimum or maximum value
	// If 1) is true, we can just widen the range covered by min/max as we
	// already know all samples in the array lie within the existing range.
	// If 2) is true, we have to rescan the array to find the new min/max value.
	// There's no way around this.
	if (oldestSample == counter.min || oldestSample == counter.max) {
		counter.min = FLT_MAX;
		counter.max = FLT_MIN;
		std::for_each(counter.history.begin(), counter.history.end(), [&](float i) {
			counter.max = std::max(counter.max, i);
			counter.min = std::min(counter.min, i);
		});
	} else {
		counter.min = std::min(counter.min, sample);
		counter.max = std::max(counter.max, sample);
	}

	if (sample < counter.min)
		counter.min = sample;
	if (sample > counter.max)
		counter.max = sample;
}

void PerfInfo::Update(float deltaTime)
{
	if (m_state->copiedMsgTimer > 0.0f) {
		m_state->copiedMsgTimer = std::max(0.0f, m_state->copiedMsgTimer - deltaTime);
	}

	UpdateCounter(COUNTER_FPS, deltaTime * 1e3);

	if (!m_state->updatePause && Pi::renderer) {
		const Graphics::GpuPerfSnapshot &snap = Pi::renderer->GetGpuPerfSnapshot();
		constexpr float kAlpha = 0.15f;
		for (size_t i = 0; i < size_t(Graphics::PerfPass::COUNT); ++i) {
			const float g = snap.passes[i].gpuMs;
			const float c = snap.passes[i].cpuMs;
			m_state->smoothGpuMs[i] = (m_state->smoothGpuMs[i] <= 0.0f) ? g : (m_state->smoothGpuMs[i] * (1.0f - kAlpha) + g * kAlpha);
			m_state->smoothCpuMs[i] = (m_state->smoothCpuMs[i] <= 0.0f) ? c : (m_state->smoothCpuMs[i] * (1.0f - kAlpha) + c * kAlpha);
			if (g > m_state->peakGpuMs[i]) {
				m_state->peakGpuMs[i] = g;
			}
		}
	}

	lastUpdateTime += deltaTime;
	constexpr double update_rate = 0.5;
	if (lastUpdateTime > update_rate) {
		lastUpdateTime = fmod(lastUpdateTime, update_rate);

		lua_mem = ::Lua::manager->GetMemoryUsage();
		process_mem = GetMemoryInfo();

		UpdateCounter(COUNTER_PROCMEM, process_mem.currentMemSize * 1.0e-3);
		UpdateCounter(COUNTER_LUAMEM, double(lua_mem) / scale_MB);
	}
}

// TODO: evaluate whether this method of tracking FPS is necessary.
void PerfInfo::UpdateFrameInfo(int fS, int pfS)
{
	framesThisSecond = fS;
	physFramesThisSecond = pfS;
}

void PerfInfo::SetUpdatePause(bool pause)
{
	m_state->updatePause = pause;
}

bool PerfInfo::IsGpuProfilingEnabled() const
{
	return m_state->gpuTimersEnabled;
}

void PerfInfo::ResetPeaks()
{
	m_state->peakGpuMs.fill(0.0f);
	m_state->smoothGpuMs.fill(0.0f);
	m_state->smoothCpuMs.fill(0.0f);
}

// ============================================================================
//
// Main Performance Window
//
// ============================================================================

namespace ImGui {
	IMGUI_API void Value(const char *prefix, const std::string &str)
	{
		ImGui::TextWrapped("%s: %s", prefix, str.c_str());
	}
} // namespace ImGui

void PerfInfo::Draw()
{
	if (m_state->perfWindowOpen)
		DrawPerfWindow();

	if (m_state->textureCacheViewerOpen)
		DrawTextureCache();

	if (m_state->hasSelectedTexture &&
		Pi::renderer->GetCachedTexture(m_state->selectedTexture.first, m_state->selectedTexture.second))
		DrawTextureInspector();

	if (m_state->metricsWindowOpen)
		ImGui::ShowMetricsWindow(&m_state->metricsWindowOpen);

	if (m_state->stackToolOpen)
		ImGui::ShowIDStackToolWindow(&m_state->stackToolOpen);
}

// Icons are found in the file /data/icons/icons.svg
// The value below can be calculated like this: \uF0A4
// \uF0 ignore this part
// A == 10 zero index based so the 11th row of icons.svg
// 4 == 4 zero index based so the 5th column of icons.svg
static const char *s_rendererIcon = u8"\uF082";
static const char *s_worldIcon = u8"\uF092";
static const char *s_perfIcon = u8"\uF0F0";
static const char *s_planetIcon = u8"\uF0A0";

bool BeginDebugTab(const char *icon, const char *label)
{
	bool ret = ImGui::BeginTabItem(icon);
	ImGui::SetItemTooltip("%s", label);

	if (ret) {
		ImGui::BeginChild(label, ImVec2(0, 0), false,
			ImGuiWindowFlags_NoSavedSettings |
			ImGuiWindowFlags_HorizontalScrollbar |
			ImGuiWindowFlags_NoBackground);
	}

	return ret;
}

void EndDebugTab()
{
	ImGui::EndChild();
	ImGui::EndTabItem();
}

void PerfInfo::DrawCounter(CounterInfo &counter, const char *label, float min, float max, float height, bool drawStats)
{
	if (drawStats) {
		std::string line1 = fmt::format("{}: {:.1f} {}", counter.name, counter.recent, counter.unit);
		std::string line2 = fmt::format("Min: {:.1f} {} | Avg: {:.1f} {} | Max: {:.1f} {}",
			counter.min, counter.unit, counter.average, counter.unit, counter.max, counter.unit);

		ImGui::TextUnformatted(line1.c_str());
		ImGui::TextUnformatted(line2.c_str());
	}

	if (min == 0.0 && max == 0.0) {
		int l2min = floor(log2(counter.min));
		int l2max = ceil(log2(counter.max));

		min = pow(2.0, l2min);
		max = pow(2.0, l2max);
	}

	ImGui::PushItemWidth(ImGui::GetContentRegionAvail().x);
	ImGui::PlotLines(label, counter.history.data(), counter.history.size(), 0, nullptr, min, max, { 0.f, height });
	ImGui::PopItemWidth();
}

void PerfInfo::DrawPerfWindow()
{
	// Draw headline counter
	std::string perf_text = fmt::format("Debug Tools | {:.1f} fps ({:.1f} ms)###Performance",
		framesThisSecond, m_fpsCounter.recent);

	if (ImGui::Begin(perf_text.c_str(), nullptr, ImGuiWindowFlags_NoNav)) {

		const float cpuTotalMs = m_physCounter.recent + m_updateCounter.recent + m_draw3dCounter.recent +
			m_flushCounter.recent + m_piguiCounter.recent + m_audioCounter.recent;
		const float gpuMs = m_gpuCounter.recent;
		const float swapMs = m_swapCounter.recent;
		const char *boundLabel = "BALANCED/VSYNC";
		if (gpuMs > cpuTotalMs * 1.15f || swapMs > cpuTotalMs)
			boundLabel = "GPU-BOUND";
		else if (cpuTotalMs >= gpuMs * 1.15f && m_fpsCounter.recent > 16.8f)
			boundLabel = "CPU-BOUND";

		ImVec4 color = ImVec4(1, 1, 1, 1);
		if (m_fpsCounter.recent > 16.8)
			color = ImVec4(1.0, 0.6, 0.4, 1);
		if (m_fpsCounter.recent > 33.4)
			color = ImVec4(1.0, 0.4, 0.4, 1);

		ImGui::PushStyleColor(ImGuiCol_Text, color);
		ImGui::Text("frame: %.1f ms | cpu: %.1f ms | gpu: %.1f ms | swap: %.1f ms [%s]",
			m_fpsCounter.recent, cpuTotalMs, gpuMs, swapMs, boundLabel);
		ImGui::PopStyleColor();
		ImGui::TextDisabled("phys: %.1f | upd: %.1f | draw3d: %.1f | flush: %.1f | gui: %.1f | audio: %.1f ms",
			m_physCounter.recent, m_updateCounter.recent, m_draw3dCounter.recent,
			m_flushCounter.recent, m_piguiCounter.recent, m_audioCounter.recent);

		ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
		DrawCounter(m_fpsCounter, "#ft1", 8.0, 33.3, 30);

		ImGui::Spacing();

		if (ImGui::BeginTabBar("PerfInfoTabs")) {

			if (BeginDebugTab(s_rendererIcon, "Renderer Stats")) {
				DrawRendererStats();
				ImGui::Spacing();
				DrawImGuiStats();

				EndDebugTab();
			}

			if (BeginDebugTab(s_perfIcon, "Performance")) {
				DrawPerformanceStats();
				EndDebugTab();
			}

			if (false && ImGui::BeginTabItem("Input")) {
				DrawInputDebug();
				ImGui::EndTabItem();
			}

			if (Pi::game && Pi::player->GetFlightState() != Ship::HYPERSPACE) {
				if (BeginDebugTab(s_worldIcon, "WorldView Stats")) {
					DrawWorldViewStats();
					EndDebugTab();
				}
				if (BeginDebugTab(s_planetIcon, "Weather Debug")) {
					DrawWeatherDebug();
					EndDebugTab();
				}
			}

			PiGui::RunHandler(Pi::GetFrameTime(), "debug-tabs");

			ImGui::EndTabBar();
		}
	}

	ImGui::End();
}

void PerfInfo::DrawPerformanceStats()
{
	const Graphics::GpuPerfSnapshot &snap = Pi::renderer->GetGpuPerfSnapshot();
	const int winW = Pi::renderer ? Pi::renderer->GetWindowWidth() : 0;
	const int winH = Pi::renderer ? Pi::renderer->GetWindowHeight() : 0;
	const int vsync = Pi::config ? Pi::config->Int("VSync", 1) : 1;
	const int maxFps = Pi::config ? Pi::config->Int("MaxFPS", 0) : 0;

	ImGui::SeparatorText("Hardware & Profiler Controls");
	ImGui::TextWrapped("GPU: %s (%s)", snap.glRenderer.c_str(), snap.glVersion.c_str());
	ImGui::Text("Viewport: %dx%d | MSAA: %dx | VSync: %s | MaxFPS: %d",
		winW, winH, std::max(1, snap.msaaSamples), vsync ? "On" : "Off", maxFps);

	if (snap.supported) {
		ImGui::Checkbox("Enable GPU Timers", &m_state->gpuTimersEnabled);
	} else {
		ImGui::TextDisabled("GPU Timers: unsupported on current OpenGL context");
	}
	ImGui::SameLine();
	if (ImGui::Button(m_state->updatePause ? "Unpause" : "Pause")) {
		SetUpdatePause(!m_state->updatePause);
	}
	ImGui::SameLine();
	if (ImGui::Button("Reset Peaks")) {
		ResetPeaks();
	}
	ImGui::SameLine();
	if (ImGui::Button("Copy Report")) {
		std::ostringstream rep;
		rep << fmt::format("Pioneer Performance Report | {:.1f} fps ({:.1f} ms)\n", framesThisSecond, m_fpsCounter.recent);
		rep << fmt::format("GPU: {} ({})\n", snap.glRenderer, snap.glVersion);
		rep << fmt::format("Viewport: {}x{} | MSAA: {}x | VSync: {} | MaxFPS: {}\n",
			winW, winH, std::max(1, snap.msaaSamples), vsync ? "On" : "Off", maxFps);
		rep << fmt::format("CPU Phases (ms): phys={:.2f} upd={:.2f} draw3d={:.2f} flush={:.2f} gui={:.2f} audio={:.2f} swap={:.2f} gpuTotal={:.2f}\n",
			m_physCounter.recent, m_updateCounter.recent, m_draw3dCounter.recent,
			m_flushCounter.recent, m_piguiCounter.recent, m_audioCounter.recent,
			m_swapCounter.recent, m_gpuCounter.recent);
		rep << "\nRender Passes:\n";
		for (size_t i = 0; i < size_t(Graphics::PerfPass::COUNT); ++i) {
			const auto pass = static_cast<Graphics::PerfPass>(i);
			const auto &ps = snap.passes[i];
			rep << fmt::format("  {:<28} GPU={:6.2f}ms (peak {:6.2f}ms) | CPU={:5.2f}ms | Draws={:4} | Tris={}\n",
				Graphics::GetPerfPassName(pass), m_state->smoothGpuMs[i], m_state->peakGpuMs[i],
				m_state->smoothCpuMs[i], ps.drawCalls, ps.tris);
		}
		if (Pi::config) {
			rep << fmt::format("\nSettings: Enhanced={} DetailPlanets={} DetailCities={} AtmoQ={} WaterQ={} IceQ={} ScatterQ={} ScatterA={} WeatherQ={} Rings={} ScatterMode={} Aniso={} TexComp={}\n",
				Pi::config->Int("EnhancedGraphics", 1),
				Pi::detail.planets,
				Pi::detail.cities,
				Pi::config->Int("AtmosphereQuality", 3),
				Pi::config->Int("WaterQuality", 2),
				Pi::config->Int("IceQuality", 3),
				Pi::config->Int("SurfaceScatterQuality", 3),
				Pi::config->Int("SurfaceScatterAmount", 2),
				Pi::config->Int("WeatherEffectsQuality", 3),
				Pi::config->Int("VolumetricRings", 3),
				Pi::config->Int("RealisticScattering", 2),
				Pi::config->Int("UseAnisotropicFiltering", 1),
				Pi::config->Int("UseTextureCompression", 1));
		}
		ImGui::SetClipboardText(rep.str().c_str());
		m_state->copiedMsgTimer = 2.0f;
	}
	if (m_state->copiedMsgTimer > 0.0f) {
		ImGui::SameLine();
		ImGui::TextColored(ImVec4(0.45f, 1.0f, 0.55f, 1.0f), "Copied!");
	}

	ImGui::Spacing();
	ImGui::SeparatorText("GPU & Render Pass Breakdown");
	ImGui::Checkbox("Sort by GPU", &m_state->sortPassesByGpu);
	ImGui::SameLine();
	ImGui::Checkbox("Hide Inactive", &m_state->hideZeroPasses);
	if (snap.spanOverflow) {
		ImGui::SameLine();
		ImGui::TextColored(ImVec4(1.0f, 0.5f, 0.3f, 1.0f), "(Query spans capped at 128)");
	}

	std::array<size_t, size_t(Graphics::PerfPass::COUNT)> order{};
	for (size_t i = 0; i < order.size(); ++i)
		order[i] = i;
	if (m_state->sortPassesByGpu) {
		std::sort(order.begin(), order.end(), [&](size_t a, size_t b) {
			if (m_state->smoothGpuMs[a] != m_state->smoothGpuMs[b])
				return m_state->smoothGpuMs[a] > m_state->smoothGpuMs[b];
			return m_state->smoothCpuMs[a] > m_state->smoothCpuMs[b];
		});
	}

	float totalSmoothGpu = 0.0f;
	size_t topIdx = 0;
	float topGpu = -1.0f;
	for (size_t i = 0; i < order.size(); ++i) {
		totalSmoothGpu += m_state->smoothGpuMs[i];
		if (m_state->smoothGpuMs[i] > topGpu) {
			topGpu = m_state->smoothGpuMs[i];
			topIdx = i;
		}
	}

	if (ImGui::BeginTable("PerfPassTable", 8, ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit)) {
		ImGui::TableSetupColumn("Pass");
		ImGui::TableSetupColumn("GPU ms");
		ImGui::TableSetupColumn("Peak");
		ImGui::TableSetupColumn("%");
		ImGui::TableSetupColumn("CPU ms");
		ImGui::TableSetupColumn("Draws");
		ImGui::TableSetupColumn("Tris");
		ImGui::TableSetupColumn("Share", ImGuiTableColumnFlags_WidthStretch);
		ImGui::TableHeadersRow();

		for (size_t idx : order) {
			const float gMs = m_state->smoothGpuMs[idx];
			const float cMs = m_state->smoothCpuMs[idx];
			const auto &ps = snap.passes[idx];
			if (m_state->hideZeroPasses && gMs < 0.005f && cMs < 0.005f && ps.drawCalls == 0)
				continue;

			const float pct = (totalSmoothGpu > 0.01f) ? (gMs / totalSmoothGpu) * 100.0f : 0.0f;
			const bool isHot = (idx == topIdx && gMs > 0.2f);
			ImGui::TableNextRow();
			if (isHot) {
				ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.68f, 0.35f, 1.0f));
			}

			ImGui::TableSetColumnIndex(0);
			ImGui::TextUnformatted(Graphics::GetPerfPassName(static_cast<Graphics::PerfPass>(idx)));
			ImGui::TableSetColumnIndex(1);
			ImGui::Text("%.2f", gMs);
			ImGui::TableSetColumnIndex(2);
			ImGui::Text("%.2f", m_state->peakGpuMs[idx]);
			ImGui::TableSetColumnIndex(3);
			ImGui::Text("%.0f%%", pct);
			ImGui::TableSetColumnIndex(4);
			ImGui::Text("%.2f", cMs);
			ImGui::TableSetColumnIndex(5);
			ImGui::Text("%u", ps.drawCalls);
			ImGui::TableSetColumnIndex(6);
			if (ps.tris >= 1000)
				ImGui::Text("%.1fk", float(ps.tris) * 0.001f);
			else
				ImGui::Text("%u", ps.tris);
			ImGui::TableSetColumnIndex(7);
			ImGui::ProgressBar(Clamp(pct * 0.01f, 0.0f, 1.0f), ImVec2(-FLT_MIN, 0.0f), "");

			if (isHot) {
				ImGui::PopStyleColor();
			}
		}
		ImGui::EndTable();
	}

	if (topGpu > 0.2f) {
		const auto topPass = static_cast<Graphics::PerfPass>(topIdx);
		const float topPct = (totalSmoothGpu > 0.01f) ? (topGpu / totalSmoothGpu) * 100.0f : 0.0f;
		ImGui::TextColored(ImVec4(1.0f, 0.78f, 0.40f, 1.0f), "Top Bottleneck: %s (%.2f ms / %.0f%%) -> Tune: %s",
			Graphics::GetPerfPassName(topPass), topGpu, topPct, Graphics::GetPerfPassSettingHint(topPass));
	}

	ImGui::Spacing();
	ImGui::SeparatorText("CPU Frame Phases");
	if (ImGui::BeginTable("CpuPhasesTable", 4, ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
		ImGui::TableSetupColumn("Phase");
		ImGui::TableSetupColumn("Recent (ms)");
		ImGui::TableSetupColumn("Avg (ms)");
		ImGui::TableSetupColumn("Max (ms)");
		ImGui::TableHeadersRow();

		auto drawPhaseRow = [](const char *label, const CounterInfo &c) {
			ImGui::TableNextRow();
			ImGui::TableSetColumnIndex(0);
			ImGui::TextUnformatted(label);
			ImGui::TableSetColumnIndex(1);
			ImGui::Text("%.2f", c.recent);
			ImGui::TableSetColumnIndex(2);
			ImGui::Text("%.2f", c.average);
			ImGui::TableSetColumnIndex(3);
			ImGui::Text("%.2f", c.max);
		};
		drawPhaseRow("Physics", m_physCounter);
		drawPhaseRow("View Update", m_updateCounter);
		drawPhaseRow("Draw3D Record", m_draw3dCounter);
		drawPhaseRow("GL Flush", m_flushCounter);
		drawPhaseRow("PiGui / ImGui", m_piguiCounter);
		drawPhaseRow("Audio", m_audioCounter);
		drawPhaseRow("Swap / GPU Wait", m_swapCounter);
		ImGui::EndTable();
	}

	ImGui::Spacing();
	if (ImGui::CollapsingHeader("Live Graphics Tuning (A/B Test)")) {
		if (Pi::config && Pi::renderer) {
			bool enhanced = Pi::renderer->IsEnhancedGraphicsEnabled();
			if (ImGui::Checkbox("Enhanced Graphics", &enhanced)) {
				Pi::config->SetInt("EnhancedGraphics", enhanced ? 1 : 0);
				Pi::renderer->SetEnhancedGraphics(enhanced);
			}
			bool hdrExp = Pi::renderer->IsHdrAutoExposureEnabled();
			if (ImGui::Checkbox("HDR Auto-Exposure", &hdrExp)) {
				Pi::config->SetInt("HdrAutoExposure", hdrExp ? 1 : 0);
				Pi::renderer->SetHdrAutoExposure(hdrExp);
				if (!hdrExp)
					Pi::renderer->SetSceneExposure(1.0f);
			}
			bool starWb = Pi::renderer->IsStarWhiteBalanceEnabled();
			if (ImGui::Checkbox("Viewscreen White Balance", &starWb)) {
				Pi::config->SetInt("StarWhiteBalance", starWb ? 1 : 0);
				Pi::renderer->SetStarWhiteBalance(starWb);
			}

			static const char *const kDetail5[] = { "Very Low (0)", "Low (1)", "Medium (2)", "High (3)", "Very High (4)" };
			static const char *const kQual5[] = { "Off (0)", "Low (1)", "Medium (2)", "High (3)", "Extreme (4)" };
			static const char *const kWater4[] = { "Low (0)", "Medium (1)", "High (2)", "Very High (3)" };
			static const char *const kScatterA5[] = { "Low (0)", "Medium (1)", "High (2)", "Very High (3)", "Extreme (4)" };

			int planetDet = Clamp(Pi::detail.planets, 0, 4);
			if (ImGui::Combo("Planet Detail", &planetDet, kDetail5, 5)) {
				if (planetDet != Pi::detail.planets) {
					Pi::detail.planets = planetDet;
					Pi::config->SetInt("DetailPlanets", planetDet);
					Pi::OnChangeDetailLevel();
				}
			}

			auto configCombo = [&](const char *label, const char *key, int defVal, const char *const *items, int count) {
				int val = Clamp(Pi::config->Int(key, defVal), 0, count - 1);
				if (ImGui::Combo(label, &val, items, count)) {
					Pi::config->SetInt(key, val);
				}
			};

			configCombo("Atmosphere / Clouds", "AtmosphereQuality", 3, kQual5, 5);
			configCombo("Water Quality", "WaterQuality", 2, kWater4, 4);
			configCombo("Ice Quality", "IceQuality", 3, kQual5, 5);
			configCombo("Surface Scatter Quality", "SurfaceScatterQuality", 3, kQual5, 5);
			configCombo("Surface Scatter Amount", "SurfaceScatterAmount", 2, kScatterA5, 5);
			configCombo("Weather FX Quality", "WeatherEffectsQuality", 3, kQual5, 5);
			configCombo("Volumetric Rings", "VolumetricRings", 3, kQual5, 5);

			ImGui::TextDisabled("Restart-required / Global: MSAA=%dx | Scattering=%d | Cities=%d | Aniso=%d | TexComp=%d | VSync=%d",
				std::max(1, Pi::config->Int("AntiAliasingMode", 2)),
				Pi::config->Int("RealisticScattering", 2),
				Pi::detail.cities,
				Pi::config->Int("UseAnisotropicFiltering", 1),
				Pi::config->Int("UseTextureCompression", 1),
				Pi::config->Int("VSync", 1));

			if (ImGui::Button("Save to config.ini")) {
				Pi::config->Save();
			}
		}
	}

	if (ImGui::CollapsingHeader("Frame Graphs & Memory")) {
		ImGui::SeparatorText("Frame Stats");

		ImGui::Text("Average FPS: %.1f", framesThisSecond);
		DrawCounter(m_fpsCounter, "##framet", 2.0, 33.0, 45, true);
		ImGui::Spacing();

		ImGui::Text("Average UPS: %.1f", physFramesThisSecond);
		DrawCounter(m_physCounter, "##physt", 0.0, 10.0, 45, true);
		ImGui::Spacing();

		DrawCounter(m_piguiCounter, "##guit", 0.0, 5.0, 45, true);
		ImGui::Spacing();

		ImGui::SeparatorText("Memory Usage");

		if (process_mem.peakMemSize > 0.0)
			ImGui::Text("Peak memory allocation: %.1f MB", (process_mem.peakMemSize * 1e-3));
		DrawCounter(m_procMemCounter, "##procmem", 0, 0, 45, true);
		ImGui::Spacing();

		DrawCounter(m_luaMemCounter, "##luamem", 0, 0, 25, true);
	}
}

void PerfInfo::DrawRendererStats()
{
	const Graphics::Stats::TFrameData &stats = Pi::renderer->GetStats().FrameStatsPrevious();
	const Uint32 numDrawCalls = stats.m_stats[Graphics::Stats::STAT_DRAWCALL];
	const Uint32 numDrawCallInstances = stats.m_stats[Graphics::Stats::STAT_DRAWCALLINSTANCES];
	const Uint32 numDrawCallsInstanced = stats.m_stats[Graphics::Stats::STAT_DRAWCALLSINSTANCED];
	const Uint32 numTris = stats.m_stats[Graphics::Stats::STAT_NUM_TRIS];
	const Uint32 numLines = stats.m_stats[Graphics::Stats::STAT_NUM_LINES];
	const Uint32 numPoints = stats.m_stats[Graphics::Stats::STAT_NUM_POINTS];
	const Uint32 numCmdListFlushes = stats.m_stats[Graphics::Stats::STAT_NUM_CMDLIST_FLUSHES];
	const Uint32 numBuffersCreated = stats.m_stats[Graphics::Stats::STAT_CREATE_BUFFER];
	const Uint32 numBuffersInUse = stats.m_stats[Graphics::Stats::STAT_BUFFER_INUSE];
	const Uint32 numDynamicBuffersCreated = stats.m_stats[Graphics::Stats::STAT_DYNAMIC_DRAW_BUFFER_CREATED];
	const Uint32 numDynamicBuffersInUse = stats.m_stats[Graphics::Stats::STAT_DYNAMIC_DRAW_BUFFER_INUSE];
	const Uint32 numDrawBuffers = stats.m_stats[Graphics::Stats::STAT_DRAW_UNIFORM_BUFFER_INUSE];
	const Uint32 numDrawBufferAllocs = stats.m_stats[Graphics::Stats::STAT_DRAW_UNIFORM_BUFFER_ALLOCS];
	const Uint32 numRenderStates = stats.m_stats[Graphics::Stats::STAT_NUM_RENDER_STATES];
	const Uint32 numShaderPrograms = stats.m_stats[Graphics::Stats::STAT_NUM_SHADER_PROGRAMS];

	const Uint32 numDrawBuildings = stats.m_stats[Graphics::Stats::STAT_BUILDINGS];
	const Uint32 numDrawCities = stats.m_stats[Graphics::Stats::STAT_CITIES];
	const Uint32 numDrawGroundStations = stats.m_stats[Graphics::Stats::STAT_GROUNDSTATIONS];
	const Uint32 numDrawSpaceStations = stats.m_stats[Graphics::Stats::STAT_SPACESTATIONS];
	const Uint32 numDrawAtmospheres = stats.m_stats[Graphics::Stats::STAT_ATMOSPHERES];
	const Uint32 numDrawPlanets = stats.m_stats[Graphics::Stats::STAT_PLANETS];
	const Uint32 numDrawGasGiants = stats.m_stats[Graphics::Stats::STAT_GASGIANTS];
	const Uint32 numDrawStars = stats.m_stats[Graphics::Stats::STAT_STARS];
	const Uint32 numDrawShips = stats.m_stats[Graphics::Stats::STAT_SHIPS];
	const Uint32 numDrawBillBoards = stats.m_stats[Graphics::Stats::STAT_BILLBOARD];

	const Uint32 numTex2ds = stats.m_stats[Graphics::Stats::STAT_NUM_TEXTURE2D];
	const Uint32 tex2dMemUsage = stats.m_stats[Graphics::Stats::STAT_MEM_TEXTURE2D];
	const Uint32 numTexCubemaps = stats.m_stats[Graphics::Stats::STAT_NUM_TEXTURECUBE];
	const Uint32 texCubeMemUsage = stats.m_stats[Graphics::Stats::STAT_MEM_TEXTURECUBE];
	const Uint32 numTexArray2ds = stats.m_stats[Graphics::Stats::STAT_NUM_TEXTUREARRAY2D];
	const Uint32 texArray2dMemUsage = stats.m_stats[Graphics::Stats::STAT_MEM_TEXTUREARRAY2D];
	const Uint32 numCachedTextures = numTex2ds + numTexCubemaps + numTexArray2ds;
	const Uint32 cachedTextureMemUsage = tex2dMemUsage + texCubeMemUsage + texArray2dMemUsage;

	ImGui::SeparatorText("Renderer");
	ImGui::Text("%u Draw calls, %u Instances (%u Draw calls), %u CommandList flushes",
		numDrawCalls, numDrawCallsInstanced, numDrawCallInstances, numCmdListFlushes);

	ImGui::Indent();
	ImGui::Text("%u points", numPoints);
	ImGui::Text("%u lines", numLines);
	ImGui::Text("%u tris (%.2fM tris/sec)", numTris, numTris * framesThisSecond * 1e-6);
	ImGui::Unindent();
	ImGui::Spacing();

	ImGui::Text("%u Buildings, %u Cities, %u Gd.Stations, %u Sp.Stations",
		numDrawBuildings, numDrawCities, numDrawGroundStations, numDrawSpaceStations);
	ImGui::Text("%u Atmospheres, %u Planets, %u Gas Giants, %u Stars, %u Ships",
		numDrawAtmospheres, numDrawPlanets, numDrawGasGiants, numDrawStars, numDrawShips);
	ImGui::Text("%u Billboards, %u GeoPatches (%d tris)",
		numDrawBillBoards, Pi::statNumPatches, Pi::statSceneTris);
	ImGui::Text("%u Buffers Created (%u in use)", numBuffersCreated, numBuffersInUse);
	ImGui::Text("%u Dynamic Draw Buffers Created (%u in use)", numDynamicBuffersCreated, numDynamicBuffersInUse);
	ImGui::Text("%u Draw Uniform Buffers (%u allocations)", numDrawBuffers, numDrawBufferAllocs);
	ImGui::Spacing();

	ImGui::Text("%u cached shader programs", numShaderPrograms);
	ImGui::Text("%u cached render states", numRenderStates);
	ImGui::Text("%u cached textures, using %.3f MB VRAM", numCachedTextures, double(cachedTextureMemUsage) / scale_MB);

	if (ImGui::Button("Open Texture Cache Viewer"))
		m_state->textureCacheViewerOpen = true;

	if (ImGui::Button("Reload Shaders"))
		Pi::renderer->ReloadShaders();

	ImGui::Text("%u Texture2D in cache (%.3f MB)", numTex2ds, double(tex2dMemUsage) / scale_MB);
	ImGui::Text("%u Cubemaps in cache (%.3f MB)", numTexCubemaps, double(texCubeMemUsage) / scale_MB);
	ImGui::Text("%u TextureArray2D in cache (%.3f MB)", numTexArray2ds, double(texArray2dMemUsage) / scale_MB);
}

void PerfInfo::DrawWorldViewStats()
{
	ImGui::SeparatorText("World View");

	vector3d pos = Pi::player->GetPosition();
	vector3d abs_pos = Pi::player->GetPositionRelTo(Pi::game->GetSpace()->GetRootFrame());

	const FrameId playerFrame = Pi::player->GetFrame();

	ImGui::TextUnformatted(fmt::format("Player Position: {:.5}, {:.5}, {:.5}", pos.x, pos.y, pos.z).c_str());
	ImGui::TextUnformatted(fmt::format("Absolute Position: {:.5}, {:.5}, {:.5}", abs_pos.x, abs_pos.y, abs_pos.z).c_str());

	const Frame *frame = Frame::GetFrame(playerFrame);
	const SystemPath &path(frame->GetSystemBody()->GetPath());

	std::string tempStr;
	tempStr = fmt::format("Relative to frame: {} [{}, {}, {}, {}, {}]",
		frame->GetLabel(), path.sectorX, path.sectorY, path.sectorZ, path.systemIndex, path.bodyIndex);

	ImGui::TextUnformatted(tempStr.c_str());

	tempStr = fmt::format("Distance from frame: {:.2f} km, rotating: {}, has rotation: {}",
		pos.Length() / 1000.0, frame->IsRotFrame(), frame->HasRotFrame());

	ImGui::TextUnformatted(tempStr.c_str());

	ImGui::Spacing();

	//Calculate lat/lon for ship position
	const vector3d dir = pos.NormalizedSafe();
	const float lat = RAD2DEG(asin(dir.y));
	const float lon = RAD2DEG(atan2(dir.x, dir.z));

	ImGui::TextUnformatted(fmt::format("Lat / Lon: {:.8} / {:.8}", lat, lon).c_str());

	char aibuf[256];
	Pi::player->AIGetStatusText(aibuf);

	ImGui::TextUnformatted(aibuf);

	ImGui::Spacing();
	ImGui::TextUnformatted("Player Model ShowFlags:");

	using Flags = SceneGraph::Model::DebugFlags;

	bool showColl = m_state->playerModelDebugFlags & Flags::DEBUG_COLLMESH;
	bool showBBox = m_state->playerModelDebugFlags & Flags::DEBUG_BBOX;
	bool showTags = m_state->playerModelDebugFlags & Flags::DEBUG_TAGS;

	bool changed = ImGui::Checkbox("Show Collision Mesh", &showColl);
	changed |= ImGui::Checkbox("Show Bounding Box", &showBBox);
	changed |= ImGui::Checkbox("Show Tag Locations", &showTags);

	/* clang-format off */
	if (changed) {
		m_state->playerModelDebugFlags = (showColl ? Flags::DEBUG_COLLMESH : 0)
			| (showBBox ? Flags::DEBUG_BBOX : 0)
			| (showTags ? Flags::DEBUG_TAGS : 0);
		Pi::player->GetModel()->SetDebugFlags(m_state->playerModelDebugFlags);
	}
	/* clang-format on */

	if (Pi::player->GetNavTarget() && Pi::player->GetNavTarget()->GetSystemBody()) {
		const auto *sbody = Pi::player->GetNavTarget()->GetSystemBody();
		ImGui::TextUnformatted(fmt::format("Name: {}, Population: {}", sbody->GetName(), sbody->GetPopulation() * 1e9).c_str());
	}

	if (Pi::GetView() == Pi::game->GetSectorView()) {
		if (ImGui::Button("Dump Selected System")) {
			SystemPath path = Pi::game->GetSectorView()->GetSelected();
			RefCountedPtr<StarSystem> system = Pi::game->GetGalaxy()->GetStarSystem(path);

			if (system)
				system->Dump(Log::GetLog()->GetLogFileHandle());
		}

		if (ImGui::Button("Dump System-Editor JSON")) {
			SystemPath path = Pi::game->GetSectorView()->GetSelected();
			RefCountedPtr<StarSystem> system = Pi::game->GetGalaxy()->GetStarSystem(path);

			if (system) {
				const std::string fname = FileSystem::JoinPathBelow(FileSystem::userFiles.GetRoot(), fmt::format("{}.json", system->GetName()));
				FILE *f = fopen(fname.c_str(), "w");

				if (f) {
					Json systemdef = Json::object();

					system->DumpToJson(systemdef);

					std::string jsonData = systemdef.dump(1, '\t');

					fwrite(jsonData.data(), 1, jsonData.size(), f);
					fclose(f);
				}
			}
		}
	}

	DrawTerrainDebug();

#if WITH_OBJECTVIEWER
	bool inspectorEnabled = ObjectViewerView::IsInspectorEnabled();
	if (ImGui::Checkbox("Enable Planet Inspector (System Map)", &inspectorEnabled)) {
		ObjectViewerView::SetInspectorEnabled(inspectorEnabled);
	}
#endif

	if (ImGui::Button("ObjectViewer"))
	{
		if (Pi::game)
		{
			Pi::ToggleObjectViewer();
		}
	}
}

void PerfInfo::DrawInputDebug()
{
	std::ostringstream output;
	auto frameList = Pi::input->GetInputFrames();
	uint32_t index = 0;
	for (const auto *frame : frameList) {
		ImGui::Text("InputFrame %d: modal=%d", index, frame->modal);
		ImGui::Indent();
		uint32_t actionNum = 0;
		for (const auto *action : frame->actions) {
			ImGui::Text("Action %d: active=%d (%d, %d)", actionNum, action->m_active, action->binding.m_active, action->binding2.m_active);
			if (action->binding.Enabled()) {
				output << action->binding;
				ImGui::TextUnformatted(output.str().c_str());
				output.str("");
			}
			if (action->binding2.Enabled()) {
				output << action->binding2;
				ImGui::TextUnformatted(output.str().c_str());
				output.str("");
			}

			ImGui::Separator();
			actionNum++;
		}

		ImGui::Spacing();

		actionNum = 0;
		for (const auto *axis : frame->axes) {
			ImGui::Text("Axis %d: value=%.2f (%d, %d)", actionNum, axis->m_value, axis->positive.m_active, axis->negative.m_active);
			if (axis->positive.Enabled()) {
				output << axis->positive;
				ImGui::TextUnformatted(output.str().c_str());
				output.str("");
			}

			if (axis->negative.Enabled()) {
				output << axis->negative;
				ImGui::TextUnformatted(output.str().c_str());
				output.str("");
			}

			ImGui::Separator();
			actionNum++;
		}
		ImGui::Unindent();

		ImGui::Spacing();
		index++;
	}
}

void PiGui::PerfInfo::DrawTerrainDebug()
{
	ImGui::Spacing();
	ImGui::SeparatorText("Terrain Debug");

	using Flags = GeoSphere::DebugFlags;
	uint32_t debugFlags = GeoSphere::GetDebugFlags();
	bool showSort = debugFlags & Flags::DEBUG_SORTGEOPATCHES;
	bool showWire = debugFlags & Flags::DEBUG_WIREFRAME;
	//bool showFace = debugFlags & Flags::DEBUG_FACELABELS;

	bool changed = ImGui::Checkbox("Distance Sort GeoPatches", &showSort);
	changed |= ImGui::Checkbox("Show Wireframe", &showWire);
	//changed |= ImGui::Checkbox("Show Face IDs", &showFace);

	/* clang-format off */
	if (changed) {
		debugFlags = (showSort ? Flags::DEBUG_SORTGEOPATCHES : 0)
			| (showWire ? Flags::DEBUG_WIREFRAME : 0);
			//| (showFace ? Flags::DEBUG_FACELABELS : 0);
		GeoSphere::SetDebugFlags(debugFlags);
		Pi::config->SetInt("SortGeoPatches", showSort ? 1 : 0);

		Pi::config->Save();
	}
	/* clang-format on */
}

void PerfInfo::DrawImGuiStats()
{
	ImGui::SeparatorText("ImGui Stats");

	auto &io = ImGui::GetIO();
	ImGui::Text("%d verts, %d tris", io.MetricsRenderVertices, io.MetricsRenderIndices / 3);
	ImGui::Text("%d active windows (%d visible)", io.MetricsActiveWindows, io.MetricsRenderWindows);

	if (ImGui::Button("Toggle Metrics Window")) {
		m_state->metricsWindowOpen = !m_state->metricsWindowOpen;
	}

	if (ImGui::Button("Toggle Stack Tool")) {
		m_state->stackToolOpen = !m_state->stackToolOpen;
	}
}

void PerfInfo::DrawStatList(const Perf::Stats::FrameInfo &fi)
{
	ImGui::BeginChild("FrameInfo");
	ImGui::Columns(2);
	for (auto &t : fi) {
		ImGui::Text("%s:", t.first.c_str());
		ImGui::NextColumn();
		ImGui::Text("%'d", t.second);
		ImGui::NextColumn();
	}
	ImGui::Columns();
	ImGui::EndChild();
}

// ============================================================================
//
// Texture Cache Visualizer
//
// ============================================================================

bool DrawTexture(PerfInfo::ImGuiState *m_state, const Graphics::Texture *tex)
{
	ImGui::BeginGroup();
	auto pos0 = ImGui::GetCursorPos();

	const vector2f texUVs = tex->GetDescriptor().texSize;
	ImGui::Image(ImTextureID(tex), { 128, 128 }, { 0, 0 }, { texUVs.x, texUVs.y });

	auto pos1 = ImGui::GetCursorPos();
	ImGui::SetCursorPos(pos0);

	const vector3f &dataSize = tex->GetDescriptor().dataSize;
	ImGui::Text("%ux%u", uint32_t(dataSize.x), uint32_t(dataSize.y));
	ImGui::Text("%.1f KB", double(tex->GetTextureMemSize()) / 1024.0);

	ImGui::SetCursorPos(pos1);
	ImGui::EndGroup();
	return ImGui::IsItemClicked();
}

void PerfInfo::DrawTextureCache()
{
	if (ImGui::Begin("Texture Cache Viewer", &m_state->textureCacheViewerOpen, ImGuiWindowFlags_NoNav)) {
		for (auto &v : m_state->indirectionMap)
			// purge any textures which may have changed / evicted, but don't resize the vector
			// in the average case, this will simply re-fill the vector each frame, a fairly trivial operation.
			v.second.clear();

		for (const auto &t : Pi::renderer->GetTextureCache()) {
			const auto &key = t.first;
			if (t.second->Get()->GetDescriptor().type != Graphics::TEXTURE_2D)
				continue;

			m_state->indirectionMap[key.first].push_back(key.second);
		}

		if (ImGui::BeginTabBar("Texture List")) {
			const int item_width = 128 + ImGui::GetStyle().ItemSpacing.x;
			for (const auto &t : m_state->indirectionMap) {
				if (!ImGui::BeginTabItem(t.first.c_str()))
					continue;

				if (ImGui::BeginChild("##Texture List Scroll")) {
					const int window_width = ImGui::GetWindowContentRegionMax().x - ImGui::GetWindowContentRegionMin().x;
					const int num_columns = std::max(int(window_width) / item_width, 1);
					ImGui::Columns(num_columns);
					if (num_columns > 1) {
						for (int idx = 0; idx < num_columns; idx++)
							ImGui::SetColumnWidth(idx, item_width);
					}

					for (const std::string &name : t.second) {
						const auto *ptr = Pi::renderer->GetCachedTexture(t.first, name);
						if (DrawTexture(m_state, ptr)) {
							m_state->selectedTexture = { t.first, name };
							m_state->hasSelectedTexture = true;
						}

						if (ImGui::IsItemHovered())
							ImGui::SetTooltip("%s", name.c_str());

						if (num_columns > 1)
							ImGui::NextColumn();
					}
				}
				ImGui::EndChild();

				ImGui::EndTabItem();
			}

			ImGui::EndTabBar();
		}
	}
	ImGui::End();
}

void PerfInfo::DrawTextureInspector()
{
	const auto &selectedTex = m_state->selectedTexture;
	const auto *tex = Pi::renderer->GetCachedTexture(selectedTex.first, selectedTex.second);
	if (tex != nullptr && m_state->hasSelectedTexture) {
		ImGui::SetNextWindowSize({ 300, 400 }, ImGuiCond_Appearing);
		std::string window_name = selectedTex.second + "###Texture Inspector";
		if (ImGui::Begin(window_name.c_str(), &m_state->hasSelectedTexture)) {
			const Graphics::TextureDescriptor &descriptor = tex->GetDescriptor();

			// If we have POT-extended textures, only display the part of the texture corresponding to the actual texture data.
			const vector2f texUVs = tex->GetDescriptor().texSize;
			ImGui::Image(ImTextureID(tex), { 256, 256 }, { 0, 0 }, { texUVs.x, texUVs.y });
			ImGui::Text("Dimensions: %ux%u", uint32_t(descriptor.dataSize.x), uint32_t(descriptor.dataSize.y));
			ImGui::Value("Mipmap Count", tex->GetDescriptor().numberOfMipMaps);
			ImGui::Value("VRAM Size", tex->GetTextureMemSize());
			if (texUVs.x < 1.0 || texUVs.y < 1.0)
				ImGui::Text("Original Size: %ux%u", int(texUVs.x * descriptor.dataSize.x), int(texUVs.y * descriptor.dataSize.y));

			ImGui::Spacing();
			ImGui::Value("Cache Bucket", selectedTex.first);
			ImGui::Value("Cache ID", selectedTex.second);
			ImGui::Value("TextureID", tex->GetTextureID());
			ImGui::Value("RefCount", tex->GetRefCount());
		}
		ImGui::End();
	}
}

void PerfInfo::DrawWeatherDebug()
{
	ImGui::SeparatorText("Current Planet & Live Weather");

	const Planet *planet = nullptr;
	if (Pi::game && Pi::player) {
		const Frame *frame = Frame::GetFrame(Pi::player->GetFrame());
		const Body *astro = (frame && frame->IsRotFrame()) ? frame->GetBody() : nullptr;
		if (astro && astro->IsType(ObjectType::PLANET)) {
			planet = static_cast<const Planet *>(astro);
		}
	}

	if (!planet || !planet->GetSystemBody()) {
		ImGui::TextDisabled("Approach or enter a planet's rotating frame to inspect live weather.");
	} else {
		const SystemBody *sbody = planet->GetSystemBody();
		const double surfPressure = sbody->GetAtmSurfacePressure();
		const double surfDensity = sbody->GetAtmSurfaceDensity();
		const bool hasAtmo = sbody->HasAtmosphere() && surfPressure > 0.001;

		static const char *const kChemNames[] = {
			"O2 / N2", "CO2", "CO", "CH4 (Methane)", "H2", "He", "Ar", "SO2 (Sulfur)", "N2"
		};
		const AtmosChemistry chem = WeatherSystem::ClassifyAtmosChemistry(sbody->GetAtmosOxidizing());
		const char *chemName = kChemNames[Clamp(int(chem), 0, 8)];

		const vector3d pos = Pi::player->GetPosition();
		const double terrainR = planet->GetTerrainHeight(pos.NormalizedSafe());
		const double aglM = std::max(0.0, pos.Length() - terrainR);

		ImGui::Text("Body: %s | AGL: %.0f m", sbody->GetName().c_str(), aglM);
		ImGui::Text("Surface Atmo: %.2f atm | %.2f kg/m3 | Chemistry: %s", surfPressure, surfDensity, chemName);

		if (!hasAtmo) {
			ImGui::Spacing();
			ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.30f, 1.0f),
				"Airless body (no atmosphere): weather overrides do not apply here.");
			ImGui::TextWrapped("Atmosphere, clouds, wind, precipitation, and lightning require an atmosphere.");
		} else {
			const WeatherState w = planet->GetWeatherState(pos, Pi::game->GetTime());
			ImGui::Text("Temp: %.1f C (%.1f K) | Climate: %s | Season: %s",
				w.localTempK - 273.15, w.localTempK,
				WeatherSystem::GetClimateName(w.climateZone),
				WeatherSystem::GetSeasonName(w.season));
			ImGui::Text("Condition: %s | Storm: %.0f%% | Lightning: %.0f%%",
				WeatherSystem::GetConditionName(w.condition),
				w.stormIntensity * 100.0,
				w.lightningActivity * 100.0);
			ImGui::Text("Precip: %s (%.0f%%) | Clouds: Low %.0f%% (%.0fm, %.0fm/s) / High %.0f%% (%.0fm, Jet %.0fm/s)",
				WeatherSystem::GetPrecipitationName(w.precipType),
				w.precipIntensity * 100.0,
				w.lowerCloudCover * 100.0, w.lowerCloudAltM, w.lowerCloudWindSpeed,
				w.upperCloudCover * 100.0, w.upperCloudAltM, w.jetstreamWindSpeed);
			ImGui::Text("Wind: %.1f m/s (gust %.1f m/s) from %.0f deg | Turb %.0f%% | Shear %.0f%%",
				w.totalWindSpeed, w.gustSpeed, w.windHeadingDeg,
				w.turbulence * 100.0, w.windShear * 100.0);
		}
	}

	ImGui::Spacing();
	ImGui::SeparatorText("Weather Override Controls");

	WeatherDebugOverride ov = WeatherSystem::GetDebugOverride();
	bool changed = false;

	if (ImGui::Checkbox("Enable Weather Override", &ov.enabled)) {
		changed = true;
	}
	ImGui::SameLine();
	if (ImGui::Button("Reset to Natural")) {
		WeatherSystem::ClearDebugOverride();
		return;
	}

	auto presetBtn = [&](const char *label, WeatherCondition cond) {
		if (ImGui::SmallButton(label)) {
			ov.enabled = true;
			ov.condition = cond;
			ov.overridePrecip = false;
			ov.overridePrecipIntensity = false;
			ov.overrideClouds = false;
			ov.overrideLowerCloudAlt = false;
			ov.overrideUpperCloudAlt = false;
			ov.overrideLowerCloudWind = false;
			ov.overrideJetstreamWind = false;
			ov.overrideWind = false;
			ov.overrideLightning = false;
			changed = true;
		}
	};

	presetBtn("Clear", WeatherCondition::CLEAR);
	ImGui::SameLine();
	presetBtn("Overcast", WeatherCondition::OVERCAST);
	ImGui::SameLine();
	presetBtn("Rain", WeatherCondition::RAIN);
	ImGui::SameLine();
	presetBtn("Storm", WeatherCondition::STORM);
	ImGui::SameLine();
	presetBtn("Severe Storm", WeatherCondition::SEVERE_STORM);
	ImGui::SameLine();
	presetBtn("Dust", WeatherCondition::DUST_STORM);
	ImGui::SameLine();
	presetBtn("Snow", WeatherCondition::SNOW_STORM);

	if (ImGui::SmallButton("Low Fog")) {
		ov.enabled = true;
		ov.condition = WeatherCondition::OVERCAST;
		ov.overridePrecip = false;
		ov.overridePrecipIntensity = false;
		ov.overrideClouds = true;
		ov.cloudCover = 0.90f;
		ov.overrideLowerCloudAlt = true;
		ov.lowerCloudAltM = 95.0f;
		ov.overrideUpperCloudAlt = true;
		ov.upperCloudAltM = 9500.0f;
		ov.overrideLowerCloudWind = true;
		ov.lowerCloudWindSpeed = 4.0f;
		ov.overrideJetstreamWind = true;
		ov.jetstreamWindSpeed = 95.0f;
		ov.overrideWind = false;
		ov.overrideLightning = false;
		changed = true;
	}
	ImGui::SameLine();
	if (ImGui::SmallButton("Light Snow")) {
		ov.enabled = true;
		ov.condition = WeatherCondition::OVERCAST;
		ov.overridePrecip = true;
		ov.precipType = PrecipitationType::SNOW;
		ov.overridePrecipIntensity = true;
		ov.precipIntensity = 0.24f;
		ov.overrideClouds = false;
		ov.overrideLowerCloudAlt = false;
		ov.overrideUpperCloudAlt = false;
		ov.overrideLowerCloudWind = false;
		ov.overrideJetstreamWind = false;
		ov.overrideWind = false;
		ov.overrideLightning = false;
		changed = true;
	}
	ImGui::SameLine();
	if (ImGui::SmallButton("Heavy Snow")) {
		ov.enabled = true;
		ov.condition = WeatherCondition::SNOW_STORM;
		ov.overridePrecip = true;
		ov.precipType = PrecipitationType::SNOW;
		ov.overridePrecipIntensity = true;
		ov.precipIntensity = 0.95f;
		ov.overrideClouds = false;
		ov.overrideLowerCloudAlt = false;
		ov.overrideUpperCloudAlt = false;
		ov.overrideLowerCloudWind = false;
		ov.overrideJetstreamWind = false;
		ov.overrideWind = false;
		ov.overrideLightning = false;
		changed = true;
	}
	ImGui::SameLine();
	if (ImGui::SmallButton("Ash Fall")) {
		ov.enabled = true;
		ov.condition = WeatherCondition::STORM;
		ov.overridePrecip = true;
		ov.precipType = PrecipitationType::ASH;
		ov.overridePrecipIntensity = true;
		ov.precipIntensity = 0.85f;
		ov.overrideClouds = false;
		ov.overrideLowerCloudAlt = false;
		ov.overrideUpperCloudAlt = false;
		ov.overrideLowerCloudWind = false;
		ov.overrideJetstreamWind = false;
		ov.overrideWind = false;
		ov.overrideLightning = false;
		changed = true;
	}

	static const char *const kCondLabels[] = {
		"Clear", "Breezy", "Windy", "Overcast", "Rain", "Storm", "Severe Storm", "Dust Storm", "Snow Storm"
	};
	int condIdx = Clamp(int(ov.condition), 0, 8);
	if (ImGui::Combo("Condition", &condIdx, kCondLabels, 9)) {
		ov.condition = static_cast<WeatherCondition>(condIdx);
		changed = true;
	}

	static const char *const kPrecipLabels[] = { "None", "Rain", "Snow", "Dust", "Ash" };
	if (ImGui::Checkbox("Override Precipitation", &ov.overridePrecip)) {
		changed = true;
	}
	if (ov.overridePrecip) {
		ImGui::SameLine();
		int pIdx = Clamp(int(ov.precipType), 0, 4);
		ImGui::SetNextItemWidth(140.0f);
		if (ImGui::Combo("##PrecipType", &pIdx, kPrecipLabels, 5)) {
			ov.precipType = static_cast<PrecipitationType>(pIdx);
			changed = true;
		}
		if (ov.precipType != PrecipitationType::NONE) {
			if (ImGui::Checkbox("Precip Intensity", &ov.overridePrecipIntensity)) {
				changed = true;
			}
			if (ov.overridePrecipIntensity) {
				ImGui::SameLine();
				const char *intensTag = (ov.precipIntensity < 0.35f) ? "Dusting"
					: (ov.precipIntensity < 0.60f) ? "Light"
					: (ov.precipIntensity < 0.82f) ? "Moderate" : "Heavy";
				ImGui::SetNextItemWidth(160.0f);
				if (ImGui::SliderFloat("##PrecipIntensity", &ov.precipIntensity, 0.05f, 1.0f, "%.2f")) {
					changed = true;
				}
				ImGui::SameLine();
				ImGui::TextDisabled("(%s)", intensTag);
			}
		}
	}

	if (ImGui::Checkbox("Override Cloud Cover", &ov.overrideClouds)) {
		changed = true;
	}
	if (ov.overrideClouds) {
		ImGui::SameLine();
		ImGui::SetNextItemWidth(160.0f);
		if (ImGui::SliderFloat("##CloudCover", &ov.cloudCover, 0.0f, 1.0f, "%.2f")) {
			changed = true;
		}
	}

	if (ImGui::Checkbox("Override Lower Cloud Alt", &ov.overrideLowerCloudAlt)) {
		changed = true;
	}
	if (ov.overrideLowerCloudAlt) {
		ImGui::SameLine();
		ImGui::SetNextItemWidth(160.0f);
		if (ImGui::SliderFloat("##LowerCloudAlt", &ov.lowerCloudAltM, 30.0f, 6500.0f, "%.0f m")) {
			changed = true;
		}
		ImGui::SameLine();
		ImGui::TextDisabled("(<250m = fog)");
	}

	if (ImGui::Checkbox("Override Upper Cloud Alt", &ov.overrideUpperCloudAlt)) {
		changed = true;
	}
	if (ov.overrideUpperCloudAlt) {
		ImGui::SameLine();
		ImGui::SetNextItemWidth(160.0f);
		if (ImGui::SliderFloat("##UpperCloudAlt", &ov.upperCloudAltM, 2500.0f, 20000.0f, "%.0f m")) {
			changed = true;
		}
	}

	if (ImGui::Checkbox("Override Lower Cloud Wind", &ov.overrideLowerCloudWind)) {
		changed = true;
	}
	if (ov.overrideLowerCloudWind) {
		ImGui::SameLine();
		ImGui::SetNextItemWidth(160.0f);
		if (ImGui::SliderFloat("##LowerCloudWind", &ov.lowerCloudWindSpeed, 0.0f, 120.0f, "%.1f m/s")) {
			changed = true;
		}
	}

	if (ImGui::Checkbox("Override Jetstream Wind", &ov.overrideJetstreamWind)) {
		changed = true;
	}
	if (ov.overrideJetstreamWind) {
		ImGui::SameLine();
		ImGui::SetNextItemWidth(160.0f);
		if (ImGui::SliderFloat("##JetstreamWind", &ov.jetstreamWindSpeed, 0.0f, 250.0f, "%.1f m/s")) {
			changed = true;
		}
	}

	if (ImGui::Checkbox("Override Wind Speed", &ov.overrideWind)) {
		changed = true;
	}
	if (ov.overrideWind) {
		ImGui::SameLine();
		ImGui::SetNextItemWidth(160.0f);
		if (ImGui::SliderFloat("##WindSpeed", &ov.windSpeed, 0.0f, 60.0f, "%.1f m/s")) {
			changed = true;
		}
	}

	if (ImGui::Checkbox("Override Lightning Activity", &ov.overrideLightning)) {
		changed = true;
	}
	if (ov.overrideLightning) {
		ImGui::SameLine();
		ImGui::SetNextItemWidth(160.0f);
		if (ImGui::SliderFloat("##LightningAct", &ov.lightningActivity, 0.0f, 1.0f, "%.2f")) {
			changed = true;
		}
	}

	if (changed) {
		WeatherSystem::SetDebugOverride(ov);
	}

	ImGui::Spacing();
	ImGui::TextDisabled("Session-only debug override (not saved). Ignored automatically on airless bodies and above atmosphere.");
}
