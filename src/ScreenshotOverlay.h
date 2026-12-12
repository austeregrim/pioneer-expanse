// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#ifndef _SCREENSHOT_OVERLAY_H
#define _SCREENSHOT_OVERLAY_H

#include <SDL_stdinc.h>
#include <string>

namespace Graphics {
	struct ScreendumpState;
}

namespace ScreenshotOverlay {

	// Clamp requested capture dimensions to maxTexSize while preserving aspect ratio.
	void ClampCaptureDimensions(int reqW, int reqH, int maxTexSize, int &outW, int &outH);

	// Draw UTF-8/ASCII text with drop shadow onto a bottom-up RGB ScreendumpState.
	// Returns the horizontal pixel advance drawn.
	int DrawText(
		Graphics::ScreendumpState &sd,
		const std::string &text,
		int startX,
		int topY,
		int pixelSize,
		Uint8 r,
		Uint8 g,
		Uint8 b,
		bool monospace = false);

	// Draw a crisp 3x3 (9-box) micro-grid emblem with drop shadow.
	void DrawNineBoxIcon(
		Graphics::ScreendumpState &sd,
		int startX,
		int topY,
		int sizePx,
		Uint8 r,
		Uint8 g,
		Uint8 b);

	// Draw the 9-box graphic + monospaced telemetry footer at bottom-left.
	void DrawTelemetryFooter(
		Graphics::ScreendumpState &sd,
		const std::string &teleText,
		int marginX,
		int topY,
		int fontPx);

	// Draw an orbital body marker dot + leader + label at (screenX, screenY).
	void DrawOrbitalLabel(
		Graphics::ScreendumpState &sd,
		const std::string &text,
		int screenX,
		int screenY,
		int fontPx,
		Uint8 r,
		Uint8 g,
		Uint8 b);

	// Rasterize icons/logo.svg and composite bottom-right onto ScreendumpState.
	void DrawLogo(Graphics::ScreendumpState &sd, int targetHeight, int padding);

} // namespace ScreenshotOverlay

#endif /* _SCREENSHOT_OVERLAY_H */
