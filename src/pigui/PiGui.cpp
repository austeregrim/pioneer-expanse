// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "PiGui.h"
#include "FileSystem.h"
#include "Input.h"
#include "JsonUtils.h"
#include "Pi.h"
#include "PiGuiRenderer.h"

#include <SDL_mouse.h>
#include <SDL_timer.h>
#ifdef __ANDROID__
#include <SDL_keyboard.h>
#include <cmath>
#endif

#include "core/Log.h"
#include "core/TaskGraph.h"
#include "core/StringUtils.h"
#include "graphics/Graphics.h"
#include "graphics/Material.h"
#include "graphics/Texture.h"

#include "imgui/backends/imgui_impl_sdl2.h"
#include "imgui/imgui.h"
#include "imgui/imgui_internal.h"

#include "profiler/Profiler.h"
#include "utils.h"

#include <float.h>
#include <stdio.h>
#include <string.h>

#define NANOSVG_IMPLEMENTATION
#include "nanosvg/nanosvg.h"
#define NANOSVGRAST_IMPLEMENTATION
#include "nanosvg/nanosvgrast.h"

using namespace PiGui;

namespace {
	std::vector<Graphics::Texture *> m_svg_textures;
	bool s_gamepadNavEnabled = false;
	bool s_bindCaptureActive = false;
	bool s_cursorHiddenForGamepad = false;
	bool s_fedGamepadKeysLastFrame = false;
	bool s_navCancelConsumed = false;

	bool isPadChordHeld(const InputBindings::KeyChord &chord)
	{
		if (!Pi::input || !chord.Enabled())
			return false;
		auto held = [](const InputBindings::KeyBinding &kb) {
			if (!kb.Enabled()) return true;
			if (kb.type == InputBindings::KeyBinding::Type::GamepadButton)
				return Pi::input->GetGamepadButtonState(kb.padButton);
			return false;
		};
		return held(chord.activator) && held(chord.modifier1) && held(chord.modifier2);
	}

	bool queryUiActionPadState(const char *actionId, InputBindings::GamepadButtonId fallback)
	{
		if (!Pi::input)
			return false;
		if (Pi::input->HasActionBinding(actionId)) {
			const auto *act = Pi::input->GetActionBinding(actionId);
			if (act && act->padBinding.Enabled())
				return isPadChordHeld(act->padBinding);
		}
		return Pi::input->GetGamepadButtonState(fallback);
	}

	void feedGamepadInputsToImGui(ImGuiIO &io, bool active)
	{
		using B = InputBindings::GamepadButtonId;
		using A = InputBindings::GamepadAxisId;

		const bool hasPad = (Pi::input && Pi::input->GetGamepadCount() > 0);
		if (hasPad)
			io.BackendFlags |= ImGuiBackendFlags_HasGamepad;
		else
			io.BackendFlags &= ~ImGuiBackendFlags_HasGamepad;

		if (!active || !hasPad) {
			if (s_fedGamepadKeysLastFrame) {
				s_fedGamepadKeysLastFrame = false;
				const ImGuiKey keys[] = {
					ImGuiKey_GamepadStart, ImGuiKey_GamepadBack,
					ImGuiKey_GamepadFaceLeft, ImGuiKey_GamepadFaceRight,
					ImGuiKey_GamepadFaceUp, ImGuiKey_GamepadFaceDown,
					ImGuiKey_GamepadDpadLeft, ImGuiKey_GamepadDpadRight,
					ImGuiKey_GamepadDpadUp, ImGuiKey_GamepadDpadDown,
					ImGuiKey_GamepadL1, ImGuiKey_GamepadR1,
					ImGuiKey_GamepadL2, ImGuiKey_GamepadR2,
					ImGuiKey_GamepadL3, ImGuiKey_GamepadR3,
					ImGuiKey_GamepadLStickLeft, ImGuiKey_GamepadLStickRight,
					ImGuiKey_GamepadLStickUp, ImGuiKey_GamepadLStickDown,
					ImGuiKey_GamepadRStickLeft, ImGuiKey_GamepadRStickRight,
					ImGuiKey_GamepadRStickUp, ImGuiKey_GamepadRStickDown,
				};
				for (ImGuiKey k : keys)
					io.AddKeyAnalogEvent(k, false, 0.0f);
			}
			return;
		}

		s_fedGamepadKeysLastFrame = true;

		if (ImGuiContext *g = ImGui::GetCurrentContext())
			g->ConfigNavWindowingWithGamepad = false;

		io.AddKeyEvent(ImGuiKey_GamepadFaceDown,  queryUiActionPadState("BindUiConfirm", B::South));
		io.AddKeyEvent(ImGuiKey_GamepadFaceRight, queryUiActionPadState("BindUiCancel", B::East));
		// West (Secondary) and North (QuickAction) are handled by Lua gamepadNav;
		// feeding FaceLeft to ImGui triggers its built-in NavWindowing list popup.
		io.AddKeyEvent(ImGuiKey_GamepadFaceLeft,  false);
		io.AddKeyEvent(ImGuiKey_GamepadFaceUp,    false);
		io.AddKeyEvent(ImGuiKey_GamepadStart,     Pi::input->GetGamepadButtonState(B::Start));
		io.AddKeyEvent(ImGuiKey_GamepadBack,      Pi::input->GetGamepadButtonState(B::Select));
		const bool selectHeld = Pi::input->GetGamepadButtonState(B::Select);
		io.AddKeyEvent(ImGuiKey_GamepadDpadLeft,  !selectHeld && Pi::input->GetGamepadButtonState(B::DpadLeft));
		io.AddKeyEvent(ImGuiKey_GamepadDpadRight, !selectHeld && Pi::input->GetGamepadButtonState(B::DpadRight));
		io.AddKeyEvent(ImGuiKey_GamepadDpadUp,    Pi::input->GetGamepadButtonState(B::DpadUp));
		io.AddKeyEvent(ImGuiKey_GamepadDpadDown,  Pi::input->GetGamepadButtonState(B::DpadDown));
		io.AddKeyEvent(ImGuiKey_GamepadL1,        Pi::input->GetGamepadButtonState(B::L1));
		io.AddKeyEvent(ImGuiKey_GamepadR1,        Pi::input->GetGamepadButtonState(B::R1));
		io.AddKeyEvent(ImGuiKey_GamepadL3,        Pi::input->GetGamepadButtonState(B::L3));
		io.AddKeyEvent(ImGuiKey_GamepadR3,        Pi::input->GetGamepadButtonState(B::R3));

		const float l2 = Clamp(Pi::input->GetGamepadAxisValue(A::TriggerLeft), 0.0f, 1.0f);
		const float r2 = Clamp(Pi::input->GetGamepadAxisValue(A::TriggerRight), 0.0f, 1.0f);
		io.AddKeyAnalogEvent(ImGuiKey_GamepadL2, l2 > 0.1f, l2);
		io.AddKeyAnalogEvent(ImGuiKey_GamepadR2, r2 > 0.1f, r2);

		// Input::Manager convention: +LeftX = Left, -LeftX = Right, +LeftY = Up, -LeftY = Down
		const float lx = Pi::input->GetGamepadAxisValue(A::LeftX);
		const float ly = Pi::input->GetGamepadAxisValue(A::LeftY);
		const float rx = Pi::input->GetGamepadAxisValue(A::RightX);
		const float ry = Pi::input->GetGamepadAxisValue(A::RightY);

		io.AddKeyAnalogEvent(ImGuiKey_GamepadLStickLeft,  lx > 0.1f,  Clamp(lx, 0.0f, 1.0f));
		io.AddKeyAnalogEvent(ImGuiKey_GamepadLStickRight, lx < -0.1f, Clamp(-lx, 0.0f, 1.0f));
		io.AddKeyAnalogEvent(ImGuiKey_GamepadLStickUp,    ly > 0.1f,  Clamp(ly, 0.0f, 1.0f));
		io.AddKeyAnalogEvent(ImGuiKey_GamepadLStickDown,  ly < -0.1f, Clamp(-ly, 0.0f, 1.0f));

		io.AddKeyAnalogEvent(ImGuiKey_GamepadRStickLeft,  rx > 0.1f,  Clamp(rx, 0.0f, 1.0f));
		io.AddKeyAnalogEvent(ImGuiKey_GamepadRStickRight, rx < -0.1f, Clamp(-rx, 0.0f, 1.0f));
		io.AddKeyAnalogEvent(ImGuiKey_GamepadRStickUp,    ry > 0.1f,  Clamp(ry, 0.0f, 1.0f));
		io.AddKeyAnalogEvent(ImGuiKey_GamepadRStickDown,  ry < -0.1f, Clamp(-ry, 0.0f, 1.0f));
	}
}

bool PiGui::HasNavFocus()
{
	ImGuiContext *g = ImGui::GetCurrentContext();
	return g && g->NavWindow != nullptr && !(g->NavWindow->Flags & ImGuiWindowFlags_NoNav);
}

bool PiGui::WasNavCancelConsumed()
{
	return s_navCancelConsumed;
}

void PiGui::ResetNavFocus(const char *windowName)
{
	ImGuiContext *g = ImGui::GetCurrentContext();
	if (!g) return;
	ImGuiWindow *win = (windowName && windowName[0]) ? ImGui::FindWindowByName(windowName) : g->NavWindow;
	if (!win) {
		ImGui::SetWindowFocus(windowName);
		return;
	}
	ImGui::SetWindowFocus(windowName);
	g->NavWindow = win;
	g->NavId = 0;
	win->NavLastIds[0] = 0;
	g->NavInitRequest = true;
	g->NavInitRequestFromMove = false;
	g->NavInitResult.Clear();
	g->NavAnyRequest = true;
	g->NavCursorVisible = true;
}

void PiGui::FocusLastItem()
{
	ImGui::FocusItem();
	if (ImGuiContext *g = ImGui::GetCurrentContext()) {
		g->NavCursorVisible = true;
	}
}

void PiGui::SetGamepadNavEnabled(bool enabled)
{
	if (enabled && !s_gamepadNavEnabled && Pi::input) {
		Pi::input->ClearHeldChordModifiers();
	}
	s_gamepadNavEnabled = enabled;
}

bool PiGui::IsGamepadNavEnabled()
{
	return s_gamepadNavEnabled && !s_bindCaptureActive;
}

void PiGui::SetBindCaptureActive(bool active)
{
	s_bindCaptureActive = active;
}

bool PiGui::IsBindCaptureActive()
{
	return s_bindCaptureActive;
}

void PiGui::SyncMousePosFromSDL()
{
	int mx = 0, my = 0;
	SDL_GetMouseState(&mx, &my);
	ImGui::GetIO().AddMousePosEvent(float(mx), float(my));
	s_cursorHiddenForGamepad = false;
	if (!Pi::input || !Pi::input->IsCapturingMouse())
		SDL_ShowCursor(SDL_ENABLE);
}

static bool s_androidBackPending = false;
static Uint32 s_lastAndroidBackTicks = 0;

void PiGui::TriggerAndroidBack()
{
	Uint32 now = SDL_GetTicks();
	if (s_lastAndroidBackTicks == 0 || (now - s_lastAndroidBackTicks) >= 120) {
		s_lastAndroidBackTicks = now;
		s_androidBackPending = true;
	}
}

bool PiGui::ConsumeAndroidBack()
{
	if (!s_androidBackPending)
		return false;
	s_androidBackPending = false;
	return true;
}

void Instance::SetGamepadNavEnabled(bool enabled)
{
	PiGui::SetGamepadNavEnabled(enabled);
}

bool Instance::IsGamepadNavEnabled() const
{
	return PiGui::IsGamepadNavEnabled();
}

void Instance::SetBindCaptureActive(bool active)
{
	PiGui::SetBindCaptureActive(active);
}

bool Instance::IsBindCaptureActive() const
{
	return PiGui::IsBindCaptureActive();
}

std::vector<Graphics::Texture *> &PiGui::GetSVGTextures()
{
	return m_svg_textures;
}

struct PiGui::SVGFontFile {
	ImWchar start_codepoint; // unicode codepoint to load the first icon at
	uint16_t grid_w; // number of columns in the grid
	uint16_t grid_h; // number of rows in the grid
	PiGui::Instance *inst;
	std::string filename;
	std::string path;
};

struct PiGui::SVGFontBaked {
	SVGFontFile *file;
	uint32_t pixel_sz; // output pixel size of an individual icon (always square)
	uint32_t px_w; // pixel width to rasterize the file at
	uint32_t px_h; // pixel height to rasterize the file at
	uint32_t icon_w; // pitch between icon row starts, in pixels
	uint32_t icon_h; // pitch between icon row starts, in pixels
	uint32_t raster_idx; // index of the SVGFontRasterized in the appropriate array
	uint8_t *data = nullptr; // pointer to the rasterized data for this font
	std::vector<ImWchar> pendingGlyphs; // glyphs that need to be uploaded to the font atlas
};

struct RasterizeSVGResult : SVGFontBaked {};

// Handle GPU upload of texture image data on the main application thread.
class UpdateImageTask : public Task {
public:
	Graphics::Texture *texture;
	const unsigned char *imageData;

	UpdateImageTask(Graphics::Texture *tex, const unsigned char *data) :
		texture(tex),
		imageData(data)
	{
	}

	void OnExecute(TaskRange range) override
	{
		PROFILE_SCOPED()

		const Graphics::TextureDescriptor &desc = texture->GetDescriptor();
		texture->Update(imageData, desc.dataSize, desc.format);
		delete[] imageData;
	}
};

// Run SVG loading and rasterization on a separate thread, defer GPU upload until end-of-frame.
class PiGui::RasterizeSVGTask : public Task, public CompleteNotifier {
public:
	// Rasterize an SVG file to a texture and upload to GPU on main thread
	RasterizeSVGTask(const std::string &filename, int width, int height, Graphics::Texture *outputTexture) :
		filename(filename),
		path(filename),
		width(width),
		height(height),
		texture(outputTexture)
	{
	}

	// Rasterize an SVG file to CPU buffer for use with font data
	RasterizeSVGTask(const std::string &filename, int width, int height) :
		filename(filename),
		width(width),
		height(height),
		texture(nullptr)
	{
		path = FileSystem::JoinPathBelow(FileSystem::GetDataDir(), filename);
		SetOwner(this);
	}

	bool LoadFile()
	{
		PROFILE_SCOPED();

		image = nsvgParseFromFile(path.c_str(), "px", 96.0f);
		if (image == NULL) {
			Log::Error("Could not open SVG image {}.\n", path);
			return false;
		}

		return true;
	}

	void OnExecute(TaskRange range) override
	{
		PROFILE_SCOPED()

		if (!LoadFile())
			return;

		size_t stride = width * 4;
		imageData = new uint8_t[stride * height];

		if (!imageData) {
			Log::Error("Couldn't allocate memory for SVG image {}.\n", path);
			return;
		}

		memset(imageData, 0, stride * height);

		NSVGrasterizer *rast = nsvgCreateRasterizer();
		if (!rast) {
			Log::Error("Couldn't create SVG rasterizer for SVG image {}.\n", path);
			delete[] imageData;
			return;
		}

		float scale = double(width) / int(image->width);
		nsvgRasterize(rast, image, 0, 0, scale, imageData, width, height, stride);

		nsvgDeleteRasterizer(rast);
		nsvgDelete(image);

		if (texture) {
			Pi::GetApp()->GetTaskGraph()->QueueTaskPinned(new UpdateImageTask(texture, imageData));
			imageData = nullptr;
		}
	}

	uint8_t *GetImageData() { return imageData; }

public:
	std::string filename;
	int width;
	int height;

private:
	std::string path;
	Graphics::Texture *texture;
	uint8_t *imageData;
	NSVGimage *image;
};

static Graphics::Texture *makeSVGTexture(Graphics::Renderer *renderer, int width, int height)
{
	const vector3f dataSize(width, height, 0.f);
	const Graphics::TextureDescriptor texDesc(
		Graphics::TEXTURE_RGBA_8888, dataSize,
		Graphics::LINEAR_CLAMP, false, false, false, 0,
		Graphics::TEXTURE_2D);

	Graphics::Texture *tex = renderer->CreateTexture(texDesc);
	return tex;
}

ImTextureID PiGui::RenderSVG(Graphics::Renderer *renderer, std::string svgFilename, int width, int height)
{
	PROFILE_SCOPED();

	Graphics::Texture *tex = makeSVGTexture(renderer, width, height);
	PiGui::GetSVGTextures().push_back(tex);

	Pi::GetApp()->GetTaskGraph()->QueueTask(new RasterizeSVGTask(svgFilename, width, height, tex));

	return ImTextureID(tex);
}

// Colors taken with love from the Limit Theory editor
// http://forums.ltheory.com/viewtopic.php?f=30&t=6459
void StyleColorsDarkPlus(ImGuiStyle &style)
{
	style.FramePadding = ImVec2(6, 5);

	style.WindowRounding = 5.0;
	style.ChildRounding = 2.0;
	style.FrameRounding = 2.0;
	style.GrabRounding = 2.0;
	style.TabRounding = 2.0;

	style.FrameBorderSize = 1.0;
	style.TabBorderSize = 1.0;

	style.Colors[ImGuiCol_WindowBg] = ImColor(24, 26, 31);
	style.Colors[ImGuiCol_ChildBg] = ImColor(20, 22, 26);
	style.Colors[ImGuiCol_PopupBg] = ImColor(20, 22, 26, 240);
	style.Colors[ImGuiCol_Border] = ImColor(0, 0, 0);

	style.Colors[ImGuiCol_FrameBg] = ImColor(33, 36, 43);
	style.Colors[ImGuiCol_FrameBgHovered] = ImColor(45, 50, 59);
	style.Colors[ImGuiCol_FrameBgActive] = ImColor(56, 126, 210);

	style.Colors[ImGuiCol_TitleBg] = ImColor(20, 23, 26);
	style.Colors[ImGuiCol_TitleBgActive] = ImColor(27, 31, 35);
	style.Colors[ImGuiCol_TitleBgCollapsed] = ImColor(15, 17, 19);
	style.Colors[ImGuiCol_MenuBarBg] = ImColor(20, 23, 26);

	style.Colors[ImGuiCol_ScrollbarBg] = ImColor(19, 20, 24);
	style.Colors[ImGuiCol_ScrollbarGrab] = ImColor(33, 36, 43);
	style.Colors[ImGuiCol_ScrollbarGrabHovered] = ImColor(81, 88, 105);
	style.Colors[ImGuiCol_ScrollbarGrabActive] = ImColor(100, 109, 130);

	style.Colors[ImGuiCol_Button] = ImColor(51, 56, 67);
	style.Colors[ImGuiCol_Header] = ImColor(51, 56, 67);
	style.Colors[ImGuiCol_HeaderHovered] = ImColor(56, 126, 210);
	style.Colors[ImGuiCol_HeaderActive] = ImColor(66, 150, 250);

	style.Colors[ImGuiCol_Tab] = ImColor(20, 23, 26);
	style.Colors[ImGuiCol_TabSelected] = ImColor(60, 133, 224);
	style.Colors[ImGuiCol_TabHovered] = ImColor(66, 150, 250);
}

ImFontBaked *GetFontBakedFromID(ImGuiID id, ImFontAtlas *atlas)
{
	ImFontAtlasBuilder *builder = atlas->Builder;
	return *reinterpret_cast<ImFontBaked **>(builder->BakedMap.GetVoidPtrRef(id));
}

struct PiGui::PiSVGLoader {

	static bool FontSrcContainsGlyph(ImFontAtlas *atlas, ImFontConfig *src, ImWchar codepoint)
	{
		auto *ff = reinterpret_cast<SVGFontFile *>(src->FontData);
		return codepoint >= ff->start_codepoint && codepoint < ff->grid_w * ff->grid_h + ff->start_codepoint;
	}

	static bool FontBakedInit(ImFontAtlas* atlas, ImFontConfig* src, ImFontBaked* baked, void* loader_data_for_baked_src)
	{
		auto *ff = reinterpret_cast<SVGFontFile *>(src->FontData);

		// currently don't support horizontal oversampling but it's an option for the future...
		int oversample_w = 1;
		int oversample_h = 1;

		SVGFontBaked *raster = new (loader_data_for_baked_src) SVGFontBaked();
		raster->file = ff;
		raster->pixel_sz = baked->Size * src->RasterizerDensity * baked->RasterizerDensity;
		raster->icon_w = raster->pixel_sz * oversample_w;
		raster->icon_h = raster->pixel_sz * oversample_h;
		raster->px_w = raster->icon_w * ff->grid_w;
		raster->px_h = raster->icon_h * ff->grid_h;

		ff->inst->RequestSVGFaceData({ src, baked->BakedId }, raster);
		return true;
	}

    static void FontBakedDestroy(ImFontAtlas* atlas, ImFontConfig* src, ImFontBaked* baked, void* loader_data_for_baked_src)
	{
		auto *ff = reinterpret_cast<SVGFontFile *>(src->FontData);
		ff->inst->CancelSVGFaceData({ src, baked->BakedId });
	}

	static void FontUploadGlyph(ImFontAtlas *atlas, ImFontConfig *src, ImFontBaked *baked, ImFontGlyph *glyph, SVGFontBaked *svg)
	{
		ImTextureRect *r = ImFontAtlasPackGetRect(atlas, glyph->PackId);

		const uint32_t index = glyph->Codepoint - svg->file->start_codepoint;

		const uint32_t src_x = index % svg->file->grid_w;
		const uint32_t src_y = index / svg->file->grid_w;

		const uint32_t pitch_x = svg->icon_w * 4;
		const uint32_t pitch_y = svg->icon_h * svg->px_w * 4;

		uint8_t *src_pixels = svg->data + src_y * pitch_y + src_x * pitch_x;
		ImFontAtlasBakedSetFontGlyphBitmap(atlas, baked, src, glyph, r, src_pixels, ImTextureFormat_RGBA32, svg->px_w * 4);
	}

    static bool FontBakedLoadGlyph(ImFontAtlas* atlas, ImFontConfig* src, ImFontBaked* baked, void* loader_data_for_baked_src, ImWchar codepoint, ImFontGlyph* out_glyph, float* out_advance_x)
	{
		auto *ff = reinterpret_cast<SVGFontFile *>(src->FontData);

		int index = codepoint - ff->start_codepoint;
		if (index < 0 || index >= ff->grid_w * ff->grid_h)
			return false;

		if (out_advance_x) {
			*out_advance_x = baked->Size;
			return true;
		}

		auto *raster = reinterpret_cast<SVGFontBaked *>(loader_data_for_baked_src);

		out_glyph->Codepoint = codepoint;
		out_glyph->AdvanceX = baked->Size;
		const int w = raster->icon_w;
		const int h = raster->icon_h;

		ImFontAtlasRectId pack_id = ImFontAtlasPackAddRect(atlas, w, h);
		if (pack_id == ImFontAtlasRectId_Invalid) {
			return false;
		}

		ImTextureRect *r = ImFontAtlasPackGetRect(atlas, pack_id);

		out_glyph->X0 = 0;
		out_glyph->Y0 = 0;
		out_glyph->X1 = baked->Size;
		out_glyph->Y1 = baked->Size;
		out_glyph->Visible = true;
		out_glyph->PackId = pack_id;

		if (raster->data) {
			FontUploadGlyph(atlas, src, baked, out_glyph, raster);
		} else {
			// defer uploading the glyph pixels until they've been rasterized at the size we need
			raster->pendingGlyphs.push_back(codepoint);
		}

		return true;
	}

	static const ImFontLoader *GetFontLoader()
	{
		static ImFontLoader svgLoader {};
		svgLoader.Name = "PiSVGLoader";
		svgLoader.FontSrcContainsGlyph = &FontSrcContainsGlyph;
		svgLoader.FontBakedInit = &FontBakedInit;
		svgLoader.FontBakedDestroy = &FontBakedDestroy;
		svgLoader.FontBakedLoadGlyph = &FontBakedLoadGlyph;
		svgLoader.FontBakedSrcLoaderDataSize = sizeof(SVGFontBaked);
		return &svgLoader;
	}
};

//
//	PiGui::Instance
//

Instance::Instance(GuiApplication *app) :
	m_app(app),
	m_debugStyle(),
	m_debugStyleActive(false)
{
}

void Instance::LoadFontDefinitionFromFile(const std::string &filePath)
{
	PROFILE_SCOPED()

	Json fontInfo = JsonUtils::LoadJsonDataFile(filePath);

	std::string fontName = fontInfo["name"].get<std::string>();
	if (fontName.empty()) {
		Log::Warning("Malformed font definition {}, not loading.", filePath);
		return;
	}

	ImGuiIO &io = ImGui::GetIO();
	ImFont *font = nullptr;

	ImFontConfig cfg = {};
	cfg.SizePixels = fontInfo.value("sizePixels", 12.f);

	for (auto &entry : fontInfo["faces"]) {
		if (!entry.is_object())
			continue;

		if (entry["fontFile"].is_string()) {
			std::string filename = entry["fontFile"].get<std::string>();
			float size = cfg.SizePixels * entry.value<float>("scale", 1.0);

			FileSystem::FileInfo info = FileSystem::gameDataFiles.Lookup(FileSystem::JoinPathBelow("fonts", filename));
			RefCountedPtr<FileSystem::FileData> fd = info.Read();

			// will be owned by the font atlas
			char *font_data = new char[fd->GetSize()];
			std::memcpy(font_data, fd->GetData(), fd->GetSize());

			snprintf(cfg.Name, sizeof(cfg.Name) - 1, "%s", filename.c_str());

			cfg.FontLoader = nullptr;
			cfg.FontData = nullptr;
			cfg.FontDataOwnedByAtlas = true;

			font = io.Fonts->AddFontFromMemoryTTF(font_data, fd->GetSize(), size, &cfg);

			cfg.MergeMode = true;
		} else if (entry["iconFile"].is_string()) {

			std::string iconFile = entry["iconFile"].get<std::string>();
			Json iconData = JsonUtils::LoadJsonDataFile(iconFile);

			if (!m_svgSources.count(iconFile)) {
				SVGFontFile ff {};
				ff.inst = this;
				ff.filename = iconData["svgFile"].get<std::string>();
				ff.grid_w = iconData["grid"][0].get<uint32_t>();
				ff.grid_h = iconData["grid"][1].get<uint32_t>();

				uint32_t rangeBase = 0xF000;
				sscanf(iconData.value("rangeBase", "0xF000").c_str(), "%x", &rangeBase);
				ff.start_codepoint = rangeBase;

				m_svgSources.try_emplace(iconFile, std::move(ff));
			}

			snprintf(cfg.Name, sizeof(cfg.Name) - 1, "%s", m_svgSources[iconFile].filename.c_str());

			cfg.FontLoader = PiSVGLoader::GetFontLoader();
			cfg.FontData = &m_svgSources[iconFile];
			cfg.FontDataOwnedByAtlas = false;

			font = io.Fonts->AddFont(&cfg);

			cfg.MergeMode = true;
		}
	}

	if (!font) {
		Log::Warning("Font definition {} has no valid faces.", filePath);
		return;
	}

	if (font) {
		m_fontMap.emplace(fontName, font);
	}
}

void Instance::SetDebugStyle()
{
	if (!m_debugStyleActive)
		std::swap(m_debugStyle, ImGui::GetStyle());

	m_debugStyleActive = true;
}

void Instance::SetNormalStyle()
{
	if (m_debugStyleActive)
		std::swap(m_debugStyle, ImGui::GetStyle());

	m_debugStyleActive = false;
}

ImFont *Instance::GetFont(const std::string &name)
{
	PROFILE_SCOPED()
	assert(!m_fontMap.empty());

	auto iter = m_fontMap.find(name);
	if (iter == m_fontMap.end()) {
		Log::Error("GetFont: cannot find font {}, substituting font {}.", name, m_fontMap.begin()->first);
		m_fontMap[name] = m_fontMap.begin()->second;
	}

	return m_fontMap.at(name);
}

// TODO: this isn't very RAII friendly, are we sure we need to call Init() seperately from creating the instance?
void Instance::Init(Graphics::Renderer *renderer)
{
	PROFILE_SCOPED()
	m_renderer = renderer;
	m_instanceRenderer.reset(new InstanceRenderer(renderer));

	IMGUI_CHECKVERSION();
	ImGui::CreateContext();

	// TODO: FIXME before upgrading! The sdl_gl_context parameter is currently
	// unused, but that is slated to change very soon.
	// We will need to fill this with a valid pointer to the OpenGL context.
	ImGui_ImplSDL2_InitForOpenGL(m_renderer->GetSDLWindow(), NULL);
	// Pointer confinement during drags is handled by Input::Manager via SDL_SetWindowMouseGrab;
	// ImGui's SDL_CaptureMouse on X11 calls XGrabPointer without confine_to and breaks window confinement.
	ImGui_ImplSDL2_SetMouseCaptureMode(ImGui_ImplSDL2_MouseCaptureMode_Disabled);
	ImGui_ImplSDL2_SetGamepadMode(ImGui_ImplSDL2_GamepadMode_Manual, nullptr, 0);
	// Input::Manager owns all SDL_GameController devices; PiGui::NewFrame feeds remapped ImGuiKey_Gamepad* directly.
	ImGui_ImplSDL2_SetGamepadMode(ImGui_ImplSDL2_GamepadMode_Manual, nullptr, 0);
	switch (m_renderer->GetRendererType()) {
	default:
	case Graphics::RENDERER_DUMMY:
		Error("RENDERER_DUMMY is not a valid renderer, aborting.");
		return;
	case Graphics::RENDERER_OPENGL_3x:
		m_instanceRenderer->Initialize();
		break;
	}

	FileSystem::FileEnumerator dir(FileSystem::gameDataFiles, "fonts/");
	for(const FileSystem::FileInfo &fileInfo : dir) {
		if (ends_with_ci(fileInfo.GetPath(), ".json")) {
			try {
				LoadFontDefinitionFromFile(fileInfo.GetPath());
			} catch (Json::type_error &e) {
				Log::Warning("Malformed font definition file {}, not loading.", fileInfo.GetPath());
			}
		}
	}

	Log::Info("Loaded PiGui fonts from disk:");
	for (auto &entry : m_fontMap) {
		Log::Info("{} (default size: {})", entry.first, entry.second->LegacySize);
	}

	if (!m_fontMap.count("pionillium")) {
		Log::Fatal("Missing font definition for required font 'pionillium'. Pioneer cannot proceed.");
	}

	ImGuiIO &io = ImGui::GetIO();
	// Apply the base style
	ImGui::StyleColorsDark();

	StyleColorsDarkPlus(m_debugStyle);

	// Disable ctrl+tab / ctrl+shift+tab window switching
	// https://github.com/ocornut/imgui/issues/3255#issuecomment-2529061532
	ImGui::GetCurrentContext()->ConfigNavWindowingKeyNext = 0; // replace the default which is `ImGuiMod_Ctrl | ImGuiKey_Tab`
	ImGui::GetCurrentContext()->ConfigNavWindowingKeyPrev = 0; // replace the default which is `ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_Tab`.

	std::string imguiIni = FileSystem::JoinPath(FileSystem::GetUserDir(), "imgui.ini");

	m_ioIniFilename = new char[imguiIni.size() + 1];
	std::strncpy(m_ioIniFilename, imguiIni.c_str(), imguiIni.size() + 1);
	io.IniFilename = m_ioIniFilename;

	// Enable error recovery support
	io.ConfigErrorRecovery = true;
	io.ConfigErrorRecoveryEnableTooltip = true;
	io.ConfigErrorRecoveryEnableAssert = false;

	// High-contrast Expanse focus cursor for D-pad UI navigation
	ImGui::GetStyle().Colors[ImGuiCol_NavCursor] = ImColor(80, 220, 255, 255);

#ifdef __ANDROID__
	{
		ImGuiStyle &st = ImGui::GetStyle();
		st.TouchExtraPadding = ImVec2(4.0f, 5.0f);
		st.ScrollbarSize = 20.0f;
		st.GrabMinSize = 22.0f;
	}
#endif

	io.FontDefault = GetFont("pionillium");
}

#ifdef __ANDROID__
namespace {
	struct TouchScrollState {
		bool active = false;
		bool dragging = false;
		SDL_FingerID fingerId = -1;
		float lastY = 0.0f;
		float accumY = 0.0f;
		float velY = 0.0f;
		Uint32 lastTicks = 0;
		ImGuiID targetWinId = 0;
	} s_touchScroll;
	static bool s_softKeyboardActive = false;
}
#endif

bool Instance::ProcessEvent(SDL_Event *event)
{
	PROFILE_SCOPED()
	ImGui_ImplSDL2_ProcessEvent(event);
	if (event) {
		const float winW = float(m_renderer ? m_renderer->GetWindowWidth() : 1280);
		const float winH = float(m_renderer ? m_renderer->GetWindowHeight() : 720);
		if (event->type == SDL_FINGERDOWN) {
			const float px = event->tfinger.x * winW;
			const float py = event->tfinger.y * winH;
			bool updated = false;
			for (auto &tp : m_activeTouches) {
				if (tp.id == event->tfinger.fingerId) {
					tp.x = px;
					tp.y = py;
					tp.startX = px;
					tp.startY = py;
					tp.downTicks = SDL_GetTicks();
					tp.released = false;
					updated = true;
					break;
				}
			}
			if (!updated) {
				m_activeTouches.push_back({ event->tfinger.fingerId, px, py, px, py, SDL_GetTicks(), false });
			}
		} else if (event->type == SDL_FINGERMOTION) {
			const float px = event->tfinger.x * winW;
			const float py = event->tfinger.y * winH;
			bool found = false;
			for (auto &tp : m_activeTouches) {
				if (tp.id == event->tfinger.fingerId) {
					tp.x = px;
					tp.y = py;
					tp.released = false;
					found = true;
					break;
				}
			}
			if (!found) {
				m_activeTouches.push_back({ event->tfinger.fingerId, px, py, px, py, SDL_GetTicks(), false });
			}
		} else if (event->type == SDL_FINGERUP) {
			const float px = event->tfinger.x * winW;
			const float py = event->tfinger.y * winH;
			bool found = false;
			for (auto &tp : m_activeTouches) {
				if (tp.id == event->tfinger.fingerId) {
					tp.x = px;
					tp.y = py;
					tp.released = true;
					found = true;
					break;
				}
			}
			if (!found) {
				m_activeTouches.push_back({ event->tfinger.fingerId, px, py, px, py, SDL_GetTicks(), true });
			}
		} else if ((event->type == SDL_WINDOWEVENT &&
			(event->window.event == SDL_WINDOWEVENT_FOCUS_LOST || event->window.event == SDL_WINDOWEVENT_MINIMIZED)) ||
			event->type == SDL_APP_WILLENTERBACKGROUND) {
			ClearActiveTouches();
		}
	}
#ifdef __ANDROID__
	if (event && ImGui::GetCurrentContext()) {
		const float winH = float(m_renderer ? m_renderer->GetWindowHeight() : 720);
		if (event->type == SDL_FINGERDOWN && !s_touchScroll.active) {
			s_touchScroll.active = true;
			s_touchScroll.dragging = false;
			s_touchScroll.fingerId = event->tfinger.fingerId;
			s_touchScroll.lastY = event->tfinger.y * winH;
			s_touchScroll.accumY = 0.0f;
			s_touchScroll.velY = 0.0f;
			s_touchScroll.lastTicks = SDL_GetTicks();
			s_touchScroll.targetWinId = 0;
		} else if (event->type == SDL_FINGERMOTION && s_touchScroll.active && event->tfinger.fingerId == s_touchScroll.fingerId) {
			const float curY = event->tfinger.y * winH;
			const float dy = curY - s_touchScroll.lastY;
			const Uint32 now = SDL_GetTicks();
			const float dt = std::max(0.004f, float(now - s_touchScroll.lastTicks) * 0.001f);
			s_touchScroll.lastY = curY;
			s_touchScroll.lastTicks = now;
			s_touchScroll.accumY += std::fabs(dy);
			if (s_touchScroll.accumY > 8.0f) {
				s_touchScroll.dragging = true;
			}
			if (s_touchScroll.dragging) {
				const float instVel = Clamp(dy / dt, -3000.0f, 3000.0f);
				s_touchScroll.velY = s_touchScroll.velY * 0.6f + instVel * 0.4f;
				ImGuiContext *g = ImGui::GetCurrentContext();
				ImGuiWindow *win = g->HoveredWindow;
				while (win && win->ScrollMax.y <= 0.0f) {
					win = win->ParentWindow;
				}
				if (win && win->ScrollMax.y > 0.0f && g->ActiveId == 0) {
					s_touchScroll.targetWinId = win->ID;
					ImGui::SetScrollY(win, Clamp(win->Scroll.y - dy, 0.0f, win->ScrollMax.y));
				}
			}
		} else if (event->type == SDL_FINGERUP && s_touchScroll.active && event->tfinger.fingerId == s_touchScroll.fingerId) {
			s_touchScroll.active = false;
			if (!s_touchScroll.dragging || std::fabs(s_touchScroll.velY) < 60.0f) {
				s_touchScroll.velY = 0.0f;
			}
			s_touchScroll.dragging = false;
			s_touchScroll.fingerId = -1;
		} else if ((event->type == SDL_WINDOWEVENT &&
			(event->window.event == SDL_WINDOWEVENT_FOCUS_LOST || event->window.event == SDL_WINDOWEVENT_MINIMIZED)) ||
			event->type == SDL_APP_WILLENTERBACKGROUND) {
			s_touchScroll.active = false;
			s_touchScroll.dragging = false;
			s_touchScroll.velY = 0.0f;
			s_touchScroll.targetWinId = 0;
		}
	}
#endif
	return false;
}

void Instance::NewFrame()
{
	PROFILE_SCOPED()
	ImGuiIO &io = ImGui::GetIO();

	// Process all completed rasterization tasks and store their image data in the pending request
	for (auto &task : m_svgFontTasks) {

		if (task->IsComplete()) {

			for (SVGFontRasterized &raster : m_svgRasterData[task->filename]) {
				if (raster.width == task->width && raster.height == task->height) {
					raster.data.reset(task->GetImageData());
					break;
				}
			}

			delete task;
			task = nullptr;
		}
	}

	// Sort all erased tasks to the end of the list and erase them
	m_svgFontTasks.erase(std::remove(m_svgFontTasks.begin(), m_svgFontTasks.end(), nullptr), m_svgFontTasks.end());

	// Check all pending uploads to see if they have data yet...
	for (auto &[font_pair, font_data] : m_pendingUploads) {
		SVGFontRasterized &raster = m_svgRasterData[font_data->file->filename][font_data->raster_idx];

		if (raster.data) {
			assert(font_data->data == nullptr);
			font_data->data = raster.data.get();

			ImFontBaked *baked = GetFontBakedFromID(font_pair.second, io.Fonts);

			for (ImWchar codepoint : font_data->pendingGlyphs) {
				ImFontGlyph *glyph = baked->FindGlyph(codepoint);
				ImTextureRect *r = ImFontAtlasPackGetRect(io.Fonts, glyph->PackId);

				PiSVGLoader::FontUploadGlyph(io.Fonts, font_pair.first, baked, glyph, font_data);
			}

			font_data->pendingGlyphs.clear();
			font_data = nullptr;
		}
	}

	// Erase all nullptr values in m_pendingUploads (data is present and glyphs will be uploaded directly)
	erase_mapped_val(m_pendingUploads, nullptr);

	switch (m_renderer->GetRendererType()) {
	default:
	case Graphics::RENDERER_DUMMY:
		Error("RENDERER_DUMMY is not a valid renderer, aborting.");
		return;
	case Graphics::RENDERER_OPENGL_3x:
		m_instanceRenderer->NewFrame();
		break;
	}
	// Dynamically gate Dear ImGui gamepad navigation BEFORE backend NewFrame
	const bool navActive = (s_gamepadNavEnabled && !s_bindCaptureActive);
	if (navActive) {
		io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad;
	} else {
		io.ConfigFlags &= ~ImGuiConfigFlags_NavEnableGamepad;
	}

	ImGui_ImplSDL2_NewFrame();
	feedGamepadInputsToImGui(io, navActive);

	// Hide OS cursor and prevent parked mouse pointer from fighting D-pad focus
	const bool gamepadActive = (Pi::input && Pi::input->GetLastInputDevice() == Input::Manager::LastInputDevice::Gamepad);
	if (gamepadActive) {
		if (!s_cursorHiddenForGamepad) {
			SDL_ShowCursor(SDL_DISABLE);
			s_cursorHiddenForGamepad = true;
		}
		io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);
	} else if (s_cursorHiddenForGamepad) {
		s_cursorHiddenForGamepad = false;
		if (!Pi::input || !Pi::input->IsCapturingMouse())
			SDL_ShowCursor(SDL_ENABLE);
	}

	ImGuiWindow *prevNavWindow = nullptr;
	ImGuiID prevActiveId = 0;
	int prevPopupCount = 0;
	ImGuiNavLayer prevNavLayer = ImGuiNavLayer_Main;
	if (ImGuiContext *g = ImGui::GetCurrentContext()) {
		prevNavWindow = g->NavWindow;
		prevActiveId = g->ActiveId;
		prevPopupCount = g->OpenPopupStack.Size;
		prevNavLayer = g->NavLayer;
	}

	ImGui::NewFrame();

#ifdef __ANDROID__
	if (!s_touchScroll.active && s_touchScroll.targetWinId != 0 && std::fabs(s_touchScroll.velY) > 15.0f) {
		if (ImGuiWindow *win = ImGui::FindWindowByID(s_touchScroll.targetWinId)) {
			if (win->ScrollMax.y > 0.0f) {
				const float dt = Clamp(io.DeltaTime, 0.0f, 0.05f);
				ImGui::SetScrollY(win, Clamp(win->Scroll.y - s_touchScroll.velY * dt, 0.0f, win->ScrollMax.y));
				s_touchScroll.velY *= std::exp(-6.0f * dt);
			} else {
				s_touchScroll.velY = 0.0f;
				s_touchScroll.targetWinId = 0;
			}
		} else {
			s_touchScroll.velY = 0.0f;
			s_touchScroll.targetWinId = 0;
		}
	} else if (!s_touchScroll.active && std::fabs(s_touchScroll.velY) <= 15.0f) {
		s_touchScroll.velY = 0.0f;
		s_touchScroll.targetWinId = 0;
	}
#endif

	s_navCancelConsumed = false;
	if (ImGuiContext *g = ImGui::GetCurrentContext()) {
		if (prevActiveId != 0 && g->ActiveId == 0)
			s_navCancelConsumed = true;
		else if (prevPopupCount > g->OpenPopupStack.Size)
			s_navCancelConsumed = true;
		else if (prevNavLayer != ImGuiNavLayer_Main && g->NavLayer == ImGuiNavLayer_Main)
			s_navCancelConsumed = true;
		else if (prevNavWindow && g->NavWindow != prevNavWindow && prevNavWindow != prevNavWindow->RootWindow) {
			const bool isOuterInfoWrapper = prevNavWindow->ParentWindow && prevNavWindow->ParentWindow == prevNavWindow->RootWindow
				&& strstr(prevNavWindow->Name, "InfoContainer") != nullptr;
			if (!isOuterInfoWrapper)
				s_navCancelConsumed = true;
		}
	}

	if (gamepadActive && navActive && GImGui) {
		GImGui->NavCursorVisible = true;
		GImGui->NavHighlightItemUnderNav = true;
	}

	m_renderer->CheckRenderErrors(__FUNCTION__, __LINE__);
	ImGui::SetMouseCursor(gamepadActive ? ImGuiMouseCursor_None : ImGuiMouseCursor_Arrow);
}

void Instance::EndFrame()
{
	PROFILE_SCOPED()

	// Explicitly end frame, to show tooltips. Otherwise, they are shown at the next NextFrame,
	// which might crash because the font atlas was rebuilt, and the old fonts were cached inside imgui.
	ImGui::EndFrame();

	// Purge touch points that were released during this frame (retained 1 frame so quick taps are never dropped).
	m_activeTouches.erase(
		std::remove_if(m_activeTouches.begin(), m_activeTouches.end(),
			[](const TouchPoint &tp) { return tp.released; }),
		m_activeTouches.end());
}

void Instance::Render()
{
	PROFILE_SCOPED()
	EndFrame();

#ifdef __ANDROID__
	if (ImGui::GetCurrentContext()) {
		const bool wantText = ImGui::GetIO().WantTextInput;
		if (wantText && !s_softKeyboardActive) {
			SDL_StartTextInput();
			s_softKeyboardActive = true;
		} else if (!wantText && s_softKeyboardActive) {
			SDL_StopTextInput();
			s_softKeyboardActive = false;
		}
	}
#endif

	// FIXME: renderer uses async command execution but imgui impl is still directly generating GL commands
	m_renderer->FlushCommandBuffers();

	ImGui::Render();

	switch (m_renderer->GetRendererType()) {
	default:
	case Graphics::RENDERER_DUMMY:
		return;
	case Graphics::RENDERER_OPENGL_3x:
		m_instanceRenderer->RenderDrawData(ImGui::GetDrawData());
		break;
	}
}

void Instance::RequestSVGFaceData(FontPair pair, SVGFontBaked *font_data)
{
	const std::string &filename = font_data->file->filename;

	for (auto &result : m_svgRasterData[filename]) {
		if (result.width == font_data->px_w && result.height == font_data->px_h) {
			font_data->data = result.data.get();
			// If the data is already available, no pending uploads will accumulate.
			// Don't register this font for a pending upload or set its raster_idx.
			return;
		}
	}

	SVGFontRasterized raster = {};
	raster.width = font_data->px_w;
	raster.height = font_data->px_h;
	raster.data = nullptr;

	font_data->raster_idx = m_svgRasterData[filename].size();
	m_svgRasterData[filename].emplace_back(std::move(raster));

	// Log::Info("Queuing rasterization of font {}@{}", filename, font_data->px_w);
	RasterizeSVGTask *rasterTask = new RasterizeSVGTask(filename, font_data->px_w, font_data->px_h);
	// This font may accumulate pending glyph uploads while the SVG data is being rasterized.
	m_pendingUploads[pair] = font_data;

	m_app->GetTaskGraph()->QueueTask(rasterTask);
	m_svgFontTasks.push_back(rasterTask);
}

void Instance::CancelSVGFaceData(FontPair for_font)
{
	// The underlying baked font is being discarded, so we erase any pending glyph uploads
	m_pendingUploads.erase(for_font);
}

void Instance::Uninit()
{
	PROFILE_SCOPED()

	for (auto tex : m_svg_textures) {
		delete tex;
	}

	switch (m_renderer->GetRendererType()) {
	default:
	case Graphics::RENDERER_DUMMY:
		return;
	case Graphics::RENDERER_OPENGL_3x:
		m_instanceRenderer->Shutdown();
		break;
	}

	ImGui_ImplSDL2_Shutdown();
	ImGui::DestroyContext();
	delete[] m_ioIniFilename;
}
