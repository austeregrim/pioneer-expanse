-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

local ui = require 'pigui'
local Vector2 = _G.Vector2
local Color = _G.Color

local LoadingSpinner = {}

-- 3x3 grid indices (row-major 1..9):
--   1 (TL)  2 (T)   3 (TR)
--   4 (L)   5 (C)   6 (R)
--   7 (BL)  8 (B)   9 (BR)
-- Exact spiraling pattern:
--   Center -> Top -> clockwise around perimeter,
--   Center -> Top-Right -> clockwise around perimeter,
--   Center -> Right -> clockwise around perimeter, ...
local PERIM = { 2, 3, 6, 9, 8, 7, 4, 1 }
local SEQ = {}
for pass = 0, 7 do
	table.insert(SEQ, 5)
	for offset = 0, 7 do
		table.insert(SEQ, PERIM[((pass + offset) % 8) + 1])
	end
end

local SEQ_LEN = #SEQ -- 72 steps
local STEPS_PER_SEC = 11.5
local TRAIL_STEPS = 7

local function computeCellIntensities(elapsed)
	local intensities = { 0, 0, 0, 0, 0, 0, 0, 0, 0 }
	local phase = (math.max(0, elapsed) * STEPS_PER_SEC) % SEQ_LEN
	local headIdx = math.floor(phase) -- 0-based
	local frac = phase - headIdx

	for k = 0, TRAIL_STEPS do
		local idx = ((headIdx - k) % SEQ_LEN) + 1
		local cell = SEQ[idx]
		local glow
		if k == 0 then
			glow = math.min(1.0, 0.30 + frac * 1.40)
		else
			glow = math.exp(-((k - 1) + frac) * 0.62)
		end
		if glow > intensities[cell] then
			intensities[cell] = glow
		end
	end

	return intensities
end

---@param centerPos Vector2
---@param elapsed number
---@param opts table?
function LoadingSpinner.draw(centerPos, elapsed, opts)
	opts = opts or {}
	local alpha = math.max(0.0, math.min(1.0, opts.alpha or 1.0))
	if alpha <= 0.005 then return end

	local title = opts.title or "SYNTHESIZING SURFACE"
	local subtitle = opts.subtitle or "COMPILING TOPOGRAPHIC MATRIX"
	local cellSize = opts.cellSize or ui.rescaleUI(9)
	local cellGap = opts.cellGap or ui.rescaleUI(3)
	local gap = opts.gap or ui.rescaleUI(14)

	local gridSize = cellSize * 3 + cellGap * 2
	local titleFont = opts.titleFont or ui.fonts.orbiteer.medium
	local subFont = opts.subFont or ui.fonts.pionillium.small

	local titleSize = ui.calcTextSize(title, titleFont)
	local subSize = ui.calcTextSize(subtitle, subFont)
	local textColW = math.max(opts.minTextWidth or 0, titleSize.x, subSize.x)
	local textLineGap = ui.rescaleUI(2)
	local textBlockH = titleSize.y + textLineGap + subSize.y

	local totalW = gridSize + gap + textColW
	local totalH = math.max(gridSize, textBlockH)

	local originX = centerPos.x - totalW * 0.5
	local originY = centerPos.y - totalH * 0.5

	-- Smooth Gaussian blur gradient backdrop behind the combined spinner + digital label
	local coreTL = Vector2(originX - ui.rescaleUI(6), originY - ui.rescaleUI(4))
	local coreBR = Vector2(originX + totalW + ui.rescaleUI(6), originY + totalH + ui.rescaleUI(4))
	ui.addGaussianGlow(
		coreTL,
		coreBR,
		Color(4, 10, 18, math.floor(210 * alpha)),
		ui.rescaleUI(86),
		ui.rescaleUI(52),
		3.6
	)
	ui.addGaussianGlow(
		coreTL,
		coreBR,
		Color(26, 155, 180, math.floor(44 * alpha)),
		ui.rescaleUI(56),
		ui.rescaleUI(32),
		4.2
	)

	-- 3x3 spiraling grid of glowing squares
	local gridX = originX
	local gridY = centerPos.y - gridSize * 0.5
	local intensities = computeCellIntensities(elapsed or 0)

	local baseBgCol = Color(18, 52, 68, math.floor(105 * alpha))
	local baseBorderCol = Color(58, 165, 190, math.floor(85 * alpha))

	for row = 0, 2 do
		for col = 0, 2 do
			local cellIdx = row * 3 + col + 1
			local g = intensities[cellIdx]
			local cx = gridX + col * (cellSize + cellGap)
			local cy = gridY + row * (cellSize + cellGap)
			local cTL = Vector2(cx, cy)
			local cBR = Vector2(cx + cellSize, cy + cellSize)

			ui.addRectFilled(cTL, cBR, baseBgCol, 1.5, ui.RoundCornersAll)
			ui.addRect(cTL, cBR, baseBorderCol, 1.5, ui.RoundCornersAll, 1.0)

			if g > 0.14 then
				local bloomA = math.floor(110 * g * g * alpha)
				ui.addGaussianGlow(
					cTL,
					cBR,
					Color(55, 245, 220, bloomA),
					cellSize * 0.95,
					cellSize * 0.95,
					3.6
				)
			end

			if g > 0.01 then
				local r = math.floor(42 + 175 * (g ^ 1.7))
				local gr = math.floor(175 + 80 * g)
				local b = math.floor(195 + 58 * g)
				local a = math.floor((45 + 210 * g) * alpha)
				ui.addRectFilled(cTL, cBR, Color(r, gr, b, a), 1.5, ui.RoundCornersAll)

				if g > 0.65 then
					local coreT = (g - 0.65) / 0.35
					local inset = math.min(cellSize * 0.25, 1.5)
					ui.addRectFilled(
						cTL + Vector2(inset, inset),
						cBR - Vector2(inset, inset),
						Color(235, 255, 252, math.floor(175 * coreT * alpha)),
						1.0,
						ui.RoundCornersAll
					)
				end
			end
		end
	end

	-- Digital status readout
	local textX = gridX + gridSize + gap
	local textTopY = centerPos.y - textBlockH * 0.5
	local shadowCol = Color(2, 6, 12, math.floor(215 * alpha))

	local titlePos = Vector2(textX, textTopY + titleSize.y * 0.5)
	ui.addStyledText(titlePos + Vector2(1, 1), ui.anchor.left, ui.anchor.center, title, shadowCol, titleFont)
	ui.addStyledText(titlePos, ui.anchor.left, ui.anchor.center, title, Color(145, 248, 232, math.floor(245 * alpha)), titleFont)

	local subPos = Vector2(textX, textTopY + titleSize.y + textLineGap + subSize.y * 0.5)
	ui.addStyledText(subPos + Vector2(1, 1), ui.anchor.left, ui.anchor.center, subtitle, shadowCol, subFont)
	ui.addStyledText(subPos, ui.anchor.left, ui.anchor.center, subtitle, Color(98, 195, 212, math.floor(210 * alpha)), subFont)
end

return LoadingSpinner
