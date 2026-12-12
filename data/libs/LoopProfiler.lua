-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

--
-- LoopProfiler: Lightweight wall-clock profiler & spike logger for diagnosing
-- frame-drop stalls during high time acceleration (1000x / 10000x).
-- Pure Lua 5.2.2 compatible.
--

local okEng, Engine = pcall(require, 'Engine')
local okGame, Game  = pcall(require, 'Game')

local LoopProfiler = {}

local MAX_SPIKES = 40
local SPIKE_THRESHOLD_MS = 8.0
local CONSOLE_SPIKE_THRESHOLD_MS = 40.0

local stats = {}
local spikes = {}

local function getWallSec()
	if okEng and Engine then
		if Engine.nowTime then
			return Engine.nowTime
		end
		if Engine.ticks then
			return Engine.ticks * 0.001
		end
	end
	if os and os.clock then
		return os.clock()
	end
	return 0
end

function LoopProfiler.Begin()
	return getWallSec()
end

function LoopProfiler.End(label, startT, detail)
	if not label or not startT then return 0 end
	local elapsedMs = math.max(0, (getWallSec() - startT) * 1000.0)
	local s = stats[label]
	if not s then
		s = { label = label, calls = 0, lastMs = 0, maxMs = 0, totalMs = 0 }
		stats[label] = s
	end
	s.calls = s.calls + 1
	s.lastMs = elapsedMs
	s.totalMs = s.totalMs + elapsedMs
	if elapsedMs > s.maxMs then
		s.maxMs = elapsedMs
	end

	if elapsedMs >= SPIKE_THRESHOLD_MS then
		local accel = (okGame and Game and Game.GetTimeAcceleration and Game.GetTimeAcceleration()) or "1x"
		local detailStr = detail and tostring(detail) or ""
		table.insert(spikes, 1, {
			label = label,
			ms = elapsedMs,
			detail = detailStr,
			accel = accel,
			gameTime = (okGame and Game and Game.time) or 0,
		})
		while #spikes > MAX_SPIKES do
			table.remove(spikes)
		end
		if elapsedMs >= CONSOLE_SPIKE_THRESHOLD_MS then
			print(string.format("PROFILE SPIKE | %.1fms | %s [%s] %s",
				elapsedMs, label, accel, detailStr))
		end
	end
	return elapsedMs
end

function LoopProfiler.GetStats()
	local out = {}
	for _, s in pairs(stats) do
		table.insert(out, {
			label = s.label,
			calls = s.calls,
			lastMs = s.lastMs,
			maxMs = s.maxMs,
			avgMs = (s.calls > 0) and (s.totalMs / s.calls) or 0,
		})
	end
	table.sort(out, function(a, b)
		if a.maxMs ~= b.maxMs then return a.maxMs > b.maxMs end
		return a.label < b.label
	end)
	return out
end

function LoopProfiler.GetSpikes()
	return spikes
end

function LoopProfiler.Reset()
	stats = {}
	spikes = {}
end

return LoopProfiler
