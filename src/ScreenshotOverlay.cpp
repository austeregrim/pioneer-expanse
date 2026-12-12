// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "ScreenshotOverlay.h"

#include "FileSystem.h"
#include "graphics/Graphics.h"
#include "nanosvg/nanosvg.h"
#include "nanosvg/nanosvgrast.h"
#include "utils.h"

#include <ft2build.h>
#include FT_FREETYPE_H

#include <algorithm>
#include <cmath>
#include <vector>

namespace ScreenshotOverlay {

	namespace {
		static void BlendPixelRGB(Uint8 *dst, Uint8 r, Uint8 g, Uint8 b, Uint8 alpha)
		{
			if (alpha == 0)
				return;
			const uint32_t a = alpha;
			const uint32_t inv = 255 - a;
			dst[0] = Uint8((dst[0] * inv + r * a) / 255);
			dst[1] = Uint8((dst[1] * inv + g * a) / 255);
			dst[2] = Uint8((dst[2] * inv + b * a) / 255);
		}

		static void FillRectRGB(
			Graphics::ScreendumpState &sd,
			int x0,
			int y0,
			int w,
			int h,
			Uint8 r,
			Uint8 g,
			Uint8 b,
			Uint8 a)
		{
			if (!sd.pixels || w <= 0 || h <= 0 || a == 0)
				return;
			const int xStart = std::max(0, x0);
			const int yStart = std::max(0, y0);
			const int xEnd = std::min(int(sd.width), x0 + w);
			const int yEnd = std::min(int(sd.height), y0 + h);
			for (int imgTopY = yStart; imgTopY < yEnd; ++imgTopY) {
				const int bufY = (int(sd.height) - 1) - imgTopY;
				Uint8 *dstRow = sd.pixels.get() + size_t(bufY) * size_t(sd.stride);
				for (int imgX = xStart; imgX < xEnd; ++imgX) {
					BlendPixelRGB(dstRow + imgX * sd.bpp, r, g, b, a);
				}
			}
		}

		static FT_Face GetFace(bool monospace)
		{
			static FT_Library s_ftLib = nullptr;
			static bool s_libInit = false;
			if (!s_libInit) {
				s_libInit = true;
				if (FT_Init_FreeType(&s_ftLib) != 0) {
					s_ftLib = nullptr;
				}
			}
			if (!s_ftLib)
				return nullptr;

			if (monospace) {
				static RefCountedPtr<FileSystem::FileData> s_monoData;
				static FT_Face s_monoFace = nullptr;
				static bool s_monoInit = false;
				if (!s_monoInit) {
					s_monoInit = true;
					s_monoData = FileSystem::gameDataFiles.ReadFile("fonts/DejaVuSansMono.ttf");
					if (s_monoData) {
						if (FT_New_Memory_Face(s_ftLib,
								reinterpret_cast<const FT_Byte *>(s_monoData->GetData()),
								FT_Long(s_monoData->GetSize()), 0, &s_monoFace) != 0) {
							s_monoFace = nullptr;
						}
					}
				}
				if (s_monoFace)
					return s_monoFace;
			}

			static RefCountedPtr<FileSystem::FileData> s_propData;
			static FT_Face s_propFace = nullptr;
			static bool s_propInit = false;
			if (!s_propInit) {
				s_propInit = true;
				s_propData = FileSystem::gameDataFiles.ReadFile("fonts/PionilliumText22L-Medium.ttf");
				if (s_propData) {
					if (FT_New_Memory_Face(s_ftLib,
							reinterpret_cast<const FT_Byte *>(s_propData->GetData()),
							FT_Long(s_propData->GetSize()), 0, &s_propFace) != 0) {
						s_propFace = nullptr;
					}
				}
			}
			return s_propFace;
		}
	} // namespace

	void ClampCaptureDimensions(int reqW, int reqH, int maxTexSize, int &outW, int &outH)
	{
		const int safeMax = std::max(64, maxTexSize);
		int w = std::max(1, reqW);
		int h = std::max(1, reqH);
		if (w > safeMax || h > safeMax) {
			const double fit = std::min(double(safeMax) / double(w), double(safeMax) / double(h));
			w = std::max(1, int(std::floor(w * fit)));
			h = std::max(1, int(std::floor(h * fit)));
		}
		outW = w;
		outH = h;
	}

	int DrawText(
		Graphics::ScreendumpState &sd,
		const std::string &text,
		int startX,
		int topY,
		int pixelSize,
		Uint8 r,
		Uint8 g,
		Uint8 b,
		bool monospace)
	{
		if (text.empty() || !sd.pixels || sd.width <= 0 || sd.height <= 0)
			return 0;

		FT_Face face = GetFace(monospace);
		if (!face)
			return 0;

		FT_Set_Pixel_Sizes(face, 0, FT_UInt(std::max(8, pixelSize)));
		const int baselineTopY = topY + int(face->size->metrics.ascender >> 6);
		const int shadowOffset = std::max(1, pixelSize / 14);

		int penX = startX;
		for (unsigned char ch : text) {
			if (FT_Load_Char(face, ch, FT_LOAD_RENDER) != 0)
				continue;

			const FT_GlyphSlot slot = face->glyph;
			const FT_Bitmap &bmp = slot->bitmap;
			const int gx0 = penX + slot->bitmap_left;
			const int gy0 = baselineTopY - slot->bitmap_top;

			// Drop shadow pass + foreground pass (ScreendumpState is bottom-up RGB)
			for (int pass = 0; pass < 2; ++pass) {
				const int ox = (pass == 0) ? shadowOffset : 0;
				const int oy = (pass == 0) ? shadowOffset : 0;
				const Uint8 cr = (pass == 0) ? 0 : r;
				const Uint8 cg = (pass == 0) ? 0 : g;
				const Uint8 cb = (pass == 0) ? 0 : b;
				const int alphaScale = (pass == 0) ? 210 : 255;

				for (unsigned int row = 0; row < bmp.rows; ++row) {
					const int imgTopY = gy0 + int(row) + oy;
					if (imgTopY < 0 || imgTopY >= int(sd.height))
						continue;
					const int bufY = (int(sd.height) - 1) - imgTopY;
					const Uint8 *srcRow = bmp.buffer + row * bmp.pitch;
					Uint8 *dstRow = sd.pixels.get() + size_t(bufY) * size_t(sd.stride);

					for (unsigned int col = 0; col < bmp.width; ++col) {
						const int imgX = gx0 + int(col) + ox;
						if (imgX < 0 || imgX >= int(sd.width))
							continue;
						const Uint8 a = Uint8((uint32_t(srcRow[col]) * uint32_t(alphaScale)) / 255u);
						BlendPixelRGB(dstRow + imgX * sd.bpp, cr, cg, cb, a);
					}
				}
			}

			penX += int(slot->advance.x >> 6);
		}
		return penX - startX;
	}

	void DrawNineBoxIcon(
		Graphics::ScreendumpState &sd,
		int startX,
		int topY,
		int sizePx,
		Uint8 r,
		Uint8 g,
		Uint8 b)
	{
		if (!sd.pixels || sd.width <= 0 || sd.height <= 0 || sizePx <= 0)
			return;

		const int gap = std::max(1, sizePx / 7);
		const int cell = std::max(2, (sizePx - gap * 2) / 3);
		const int shadow = std::max(1, cell / 3);

		for (int row = 0; row < 3; ++row) {
			for (int col = 0; col < 3; ++col) {
				const int cx = startX + col * (cell + gap);
				const int cy = topY + row * (cell + gap);
				FillRectRGB(sd, cx + shadow, cy + shadow, cell, cell, 0, 0, 0, 190);
				// Subtle highlight on center & bottom-right telemetry cells
				const bool accent = (row == 1 && col == 1) || (row == 2 && col == 2);
				const Uint8 cr = accent ? 115 : r;
				const Uint8 cg = accent ? 215 : g;
				const Uint8 cb = accent ? 255 : b;
				FillRectRGB(sd, cx, cy, cell, cell, cr, cg, cb, 235);
			}
		}
	}

	void DrawTelemetryFooter(
		Graphics::ScreendumpState &sd,
		const std::string &teleText,
		int marginX,
		int topY,
		int fontPx)
	{
		if (teleText.empty())
			return;
		const int iconSize = std::max(9, int(std::round(double(fontPx) * 0.92)));
		const int iconY = topY + std::max(0, (fontPx - iconSize) / 2);
		DrawNineBoxIcon(sd, marginX, iconY, iconSize, 215, 224, 238);
		const int textX = marginX + iconSize + std::max(6, fontPx / 2);
		DrawText(sd, teleText, textX, topY, fontPx, 215, 224, 238, true);
	}

	void DrawOrbitalLabel(
		Graphics::ScreendumpState &sd,
		const std::string &text,
		int screenX,
		int screenY,
		int fontPx,
		Uint8 r,
		Uint8 g,
		Uint8 b)
	{
		if (text.empty() || !sd.pixels)
			return;
		const int dot = std::max(3, fontPx / 5);
		const int leader = std::max(8, fontPx / 2);
		FillRectRGB(sd, screenX - dot / 2 + 1, screenY - dot / 2 + 1, dot, dot, 0, 0, 0, 200);
		FillRectRGB(sd, screenX - dot / 2, screenY - dot / 2, dot, dot, r, g, b, 240);
		FillRectRGB(sd, screenX + dot / 2 + 2, screenY, leader, std::max(1, fontPx / 12), r, g, b, 190);
		DrawText(sd, text, screenX + dot / 2 + leader + 5, screenY - fontPx / 2, fontPx, r, g, b, false);
	}

	void DrawLogo(Graphics::ScreendumpState &sd, int targetHeight, int padding)
	{
		if (!sd.pixels || sd.width <= 0 || sd.height <= 0 || targetHeight <= 0)
			return;

		const std::string svgPath = FileSystem::JoinPathBelow(FileSystem::GetDataDir(), "icons/logo.svg");
		NSVGimage *image = nsvgParseFromFile(svgPath.c_str(), "px", 96.0f);
		if (!image)
			return;

		const float srcH = std::max(1.0f, image->height);
		const float srcW = std::max(1.0f, image->width);
		const float scale = float(targetHeight) / srcH;
		const int logoH = std::max(1, targetHeight);
		const int logoW = std::max(1, int(std::round(srcW * scale)));

		NSVGrasterizer *rast = nsvgCreateRasterizer();
		if (!rast) {
			nsvgDelete(image);
			return;
		}

		std::vector<Uint8> rgba(size_t(logoW) * size_t(logoH) * 4, 0);
		nsvgRasterize(rast, image, 0.0f, 0.0f, scale, rgba.data(), logoW, logoH, logoW * 4);
		nsvgDeleteRasterizer(rast);
		nsvgDelete(image);

		const int dstX0 = int(sd.width) - padding - logoW;
		const int dstY0 = int(sd.height) - padding - logoH;

		for (int row = 0; row < logoH; ++row) {
			const int imgTopY = dstY0 + row;
			if (imgTopY < 0 || imgTopY >= int(sd.height))
				continue;
			const int bufY = (int(sd.height) - 1) - imgTopY;
			const Uint8 *srcRow = rgba.data() + size_t(row) * size_t(logoW) * 4;
			Uint8 *dstRow = sd.pixels.get() + size_t(bufY) * size_t(sd.stride);

			for (int col = 0; col < logoW; ++col) {
				const int imgX = dstX0 + col;
				if (imgX < 0 || imgX >= int(sd.width))
					continue;
				const Uint8 *px = srcRow + size_t(col) * 4;
				BlendPixelRGB(dstRow + imgX * sd.bpp, px[0], px[1], px[2], px[3]);
			}
		}
	}

} // namespace ScreenshotOverlay
