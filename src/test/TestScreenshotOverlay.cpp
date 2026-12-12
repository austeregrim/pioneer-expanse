// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "doctest.h"
#include "ScreenshotOverlay.h"
#include "graphics/Graphics.h"

#include <memory>

TEST_CASE("ScreenshotOverlay")
{
	SUBCASE("ClampCaptureDimensions preserves aspect ratio within max texture size")
	{
		int outW = 0, outH = 0;

		ScreenshotOverlay::ClampCaptureDimensions(1920, 1080, 4096, outW, outH);
		CHECK(outW == 1920);
		CHECK(outH == 1080);

		ScreenshotOverlay::ClampCaptureDimensions(7680, 4320, 4096, outW, outH);
		CHECK(outW == 4096);
		CHECK(outH == 2304);

		ScreenshotOverlay::ClampCaptureDimensions(0, -10, 4096, outW, outH);
		CHECK(outW == 1);
		CHECK(outH == 1);
	}

	SUBCASE("DrawNineBoxIcon and DrawText safely handle buffer bounds")
	{
		Graphics::ScreendumpState sd;
		sd.width = 32;
		sd.height = 32;
		sd.bpp = 3;
		sd.stride = 32 * 3;
		sd.pixels.reset(new Uint8[size_t(sd.stride) * size_t(sd.height)]());

		// DrawNineBoxIcon partially out of bounds should not crash and should modify pixels inside
		ScreenshotOverlay::DrawNineBoxIcon(sd, 24, 24, 16, 215, 224, 238);
		bool anyNonZero = false;
		for (size_t i = 0; i < size_t(sd.stride) * size_t(sd.height); ++i) {
			if (sd.pixels[i] != 0) {
				anyNonZero = true;
				break;
			}
		}
		CHECK(anyNonZero);

		// DrawText with empty/null buffer should safely return 0
		Graphics::ScreendumpState emptySd;
		CHECK(ScreenshotOverlay::DrawText(emptySd, "Test", 0, 0, 14, 255, 255, 255, true) == 0);
	}
}
