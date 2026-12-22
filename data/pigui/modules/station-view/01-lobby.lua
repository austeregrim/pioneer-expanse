-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

local ui = require 'pigui'
local StationView = require 'pigui.views.station-view'
local AutoSave    = require 'modules.AutoSave.AutoSave'
local PlayerState = require 'PlayerState'
local FactionRoles = require 'FactionRoles'
local FactionStanding = require 'FactionStanding'
local Insurance   = require 'modules.Insurance.Insurance'
local TaxAuthority = require 'modules.Economy.TaxAuthority'
local Event       = require 'Event'

local Game = require 'Game'
local Rand = require 'Rand'
local Format = require 'Format'
local ShipDef = require 'ShipDef'
local Character = require 'Character'
local Comms = require 'Comms'
local Space = require 'Space'

local PiGuiFace = require 'pigui.libs.face'
local PageLayout = require 'pigui.libs.page-layout'
local textTable = require 'pigui.libs.text-table'
local ModalWindow = require 'pigui.libs.modal-win'

local pionillium = ui.fonts.pionillium
local orbiteer = ui.fonts.orbiteer
local colors = ui.theme.colors
local icons = ui.theme.icons

local Lang = require 'Lang'
local l = Lang.GetResource("ui-core")
local Vector2 = _G.Vector2

local rescaleVector = ui.rescaleUI(Vector2(1, 1), Vector2(1920, 1080), true, nil, true)
local uniformScale = math.min(rescaleVector.x, rescaleVector.y)
local widgetSizes = ui.rescaleUI({
	itemSpacing = Vector2(4, 4),
	faceSize = Vector2(440, 420),
	buttonSizeBase = Vector2(64, 34),
}, Vector2(1920, 1080))

widgetSizes.itemSpacing = Vector2(math.ceil(widgetSizes.itemSpacing.x), math.ceil(widgetSizes.itemSpacing.y))
widgetSizes.buttonLaunchSize = Vector2(widgetSizes.buttonSizeBase.x*5, ui.isMobile and 48 or widgetSizes.buttonSizeBase.y)

local commsChildFlags = ui.ChildFlags { 'AlwaysUseWindowPadding', 'Borders' }

local face = nil
local stationSeed = false
local shipDef

local taxStatusBanner = nil
local taxBannerColor = colors.uiPrimaryLight
local residencyStatusBanner = nil
local residencyBannerColor = colors.uiPrimaryLight
local managerStatusBanner = nil
local managerBannerColor = colors.uiPrimaryLight

local civicStatusBanner = nil
local civicBannerColor = colors.uiPrimaryLight
local selectedBallotPartyId = 1
local selectedRefVotes = {}
local selectedLobbyAxisIdx = 1
local lobbyDarkMoney = false
local LOBBY_AXES = {
	{ id = "fuel",    label = "Fuel Subsidies & Refineries",    desc = "Favors Gas Giant Refineries & fuel haulage subsidies." },
	{ id = "food",    label = "Food Relief & Agri-Colonies",    desc = "Favors Habitable Colonial Starports & food price relief." },
	{ id = "ind",     label = "Industrial & Trade Deregulation", desc = "Favors Mining Hubs, tax cuts & looser customs." },
	{ id = "defense", label = "Border Defense & Security",      desc = "Favors Territorial Takeovers, patrols & war readiness." },
	{ id = "science", label = "Deep Frontier Science",          desc = "Favors Distant Science Outposts & Cartography charters." },
}

local REF_IMPACT_HINTS = {
	GRAIN_TAX         = "Impact: +1.5% Faction Income Tax Levy (7-day grace period)",
	FUEL_SUBSIDY      = "Impact: -10% Regional Fuel Price Subsidy (7-day grace period)",
	FREE_PORT_CHARTER = "Impact: -1.0% Tax Cut & Looser Customs Patrols (7-day grace period)",
}

local popupMsg = ''
local popup = ModalWindow.New('lobbyPopup', function(self)
	ui.text(popupMsg)
	ui.dummy(Vector2((ui.getContentRegion().x - 100*rescaleVector.x) / 2, 0))
	ui.sameLine()
	if ui.button("OK", Vector2(100*rescaleVector.x, 0)) then
		self:close()
	end
end)

local renounceCitizenshipModal = ModalWindow.New('renounceCitizenshipModal', function(self)
	local cit = FactionRoles.GetCitizenship()
	local fname = (cit and cit.factionName) or "your faction"
	ui.withFont(orbiteer.heading, function()
		ui.textColored(colors.alertRed, "RENOUNCE CIVIL CITIZENSHIP")
	end)
	ui.separator()
	ui.spacing()
	ui.withFont(pionillium.body, function()
		ui.textWrapped(string.format(
			"Are you sure you want to renounce your citizenship in %s? Any active Deputy Charter held in %s will also be forfeited.",
			fname, fname
		))
	end)
	ui.spacing()
	local btnW = 140 * rescaleVector.x
	if ui.button("Confirm Renounce", Vector2(btnW, 0)) then
		local ok, msg = FactionRoles.RenounceCitizenship()
		residencyStatusBanner = msg
		residencyBannerColor = ok and (colors.econProfit or colors.uiPrimaryLight) or colors.alertRed
		if ok then ui.playSfx("OK") end
		self:close()
	end
	ui.sameLine()
	if ui.button("Cancel", Vector2(btnW, 0)) then
		self:close()
	end
end)
renounceCitizenshipModal.centered = true
renounceCitizenshipModal.size = Vector2(520 * rescaleVector.x, 0)

local incarcerationModal = ModalWindow.New('incarcerationModal', function(self)
	local rec = Insurance.GetIncarcerationRecord()
	if not rec then
		self:close()
		return
	end

	ui.withFont(orbiteer.title, function()
		ui.textColored(colors.alertRed, "DEPARTMENT OF CORRECTIONS // JUDICIAL DISCHARGE RECORD")
	end)
	ui.separator()
	ui.spacing()

	ui.withFont(pionillium.body, function()
		ui.textWrapped("Pilot remand protocol completed. In accordance with Interstellar Judicial Standard Charter 44-B, mandatory holding period and compulsory fine restitution have been satisfied.")
	end)
	ui.spacing()

	local details = {
		{ "Correctional Facility", rec.stationName or "Detention Center" },
		{ "Destroyed Vessel", string.format("%s (%s)", rec.shipName or "Unregistered", rec.hullName or "Unknown") },
		{ "Intake Date", rec.startDateStr or "Unknown" },
		{ "Discharge Date", rec.releaseDateStr or "Present" },
		{ "Statutory Custody Term", string.format("%d Standard Days", rec.baseDays or 0) },
		{ "Unpaid Fine Commutation", (rec.extraDays and rec.extraDays > 0) and string.format("%d Standard Days (commuted at 150 Cr/day)", rec.extraDays) or "0 Days (Fine satisfied)" },
		{ "Total Time Served", string.format("%d Standard Days", rec.totalDays or 0) },
		{ "Outstanding Fines Assessed", Format.Money(rec.totalFine or 0) },
		{ "Liquid Capital Garnished", Format.Money(rec.finePaid or 0) },
		{ "Unpaid Balance Remitted", (rec.unpaidFine and rec.unpaidFine > 0) and string.format("%s (Discharged via Labor)", Format.Money(rec.unpaidFine)) or "0.00 Cr" },
		{ "Criminal Record & Warrants", "CLEARED & EXPUNGED (TIME SERVED)" },
		{ "Current Assigned Vessel", "Insurance Starter Ship (Coronatrix — Claim Pending)" },
		{ "Insurance Claim Status", "Underwriter Claim Open (Rebuy or payout at Insurance Office)" },
	}

	ui.columns(2, "IncarcerationDetails", false)
	ui.setColumnWidth(0, 310 * rescaleVector.x)
	for _, row in ipairs(details) do
		ui.withFont(pionillium.body, function()
			ui.textColored(colors.fontDim, row[1])
		end)
		ui.nextColumn()
		ui.withFont(pionillium.body, function()
			ui.textWrapped(row[2])
		end)
		ui.nextColumn()
	end
	ui.columns(1, "IncarcerationDetailsEnd", false)

	ui.spacing()
	ui.separator()
	ui.spacing()

	local btnText = "ACCEPT DISCHARGE & ENTER CONCOURSE"
	ui.withFont(orbiteer.medlarge, function()
		local btnTextW = ui.calcTextSize(btnText).x
		local btnWidth = math.max(520 * rescaleVector.x, btnTextW + 48 * rescaleVector.x)
		local availW = ui.getContentRegion().x
		if availW > btnWidth then
			ui.dummy(Vector2((availW - btnWidth) / 2, 0))
			ui.sameLine()
		end
		ui.withStyleColors({ Button = colors.uiPrimaryLight }, function()
			if ui.button(btnText, Vector2(btnWidth, widgetSizes.buttonSizeBase.y)) then
				Insurance.DismissIncarcerationRecord()
				self:close()
				if Insurance.HasClaim() then
					StationView:SwitchTo("insurance")
				end
			end
		end)
	end)
end)
incarcerationModal.centered = true
incarcerationModal.size = Vector2(920 * rescaleVector.x, 0)

local requestLaunch = function (station)
	if Insurance.HasClaim() then
		Comms.ImportantMessage("Launch clearance denied: settle your open insurance claim at the Insurance & SAR office first.", station.label)
		popupMsg = "You have an unresolved insurance claim. Please visit the Insurance & SAR tab to either rebuy your ship or claim your payout and keep the starter ship before launching."
		popup:open()
		return
	end

	local _, fine = PlayerState.GetCrimeOutstanding()
	local nearbyTraffic = station:GetNearbyTraffic(50000) -- ships within 50km of station

	if not Game.player:HasCorrectCrew() then
		Comms.ImportantMessage(l.LAUNCH_PERMISSION_DENIED_CREW, station.label)
		popupMsg = l.LAUNCH_PERMISSION_DENIED_CREW
		popup:open()
		return
	elseif fine > 0 then
		Comms.ImportantMessage(l.LAUNCH_PERMISSION_DENIED_FINED, station.label)
		popupMsg = l.LAUNCH_PERMISSION_DENIED_FINED
		popup:open()
		return
	end

	AutoSave.Save()

	if not Game.player:Undock() then
		Comms.ImportantMessage(l.LAUNCH_PERMISSION_DENIED_BUSY, station.label)
		popupMsg = l.LAUNCH_PERMISSION_DENIED_BUSY
		popup:open()
	else
		if popup.isOpen or popup.stackIdx ~= -1 then
			popup:close()
		end
		if nearbyTraffic - (station.numShipsDocked) > 0 then -- station radar picking up stuff nearby
			Comms.Message(l.LAUNCH_PERMISSION_GRANTED_WATCH_TRAFFIC, station.label)
		elseif station.numDocks - (station.numShipsDocked + 1) < station.numShipsDocked * 0.2 then -- busy station, pads almost full
			Comms.Message(l.LAUNCH_PERMISSION_GRANTED_DEPART_QUICK, station.label)
		else
			Comms.Message(l.LAUNCH_PERMISSION_GRANTED, station.label)
		end
		Game.SwitchView()
	end
end

local function drawCivilAdministrationSection(station)
	local resInfo = TaxAuthority.GetResidencyInfo()
	local assess = TaxAuthority.GetTaxAssessment()
	local mgr = TaxAuthority.GetManagerInfo(station)
	local playerMoney = PlayerState.GetMoney()

	local okPenal, PenalSystem = pcall(require, 'modules.Penal.PenalSystem')
	local isPrison = okPenal and PenalSystem and PenalSystem.IsPrisonStation(station)

	ui.spacing()
	ui.separator()
	ui.spacing()

	-- Header
	ui.withFont(orbiteer.heading, function()
		ui.textColored(colors.uiPrimaryLight, "INTERSTELLAR REVENUE SERVICE & CIVIL ADMINISTRATION")
	end)
	ui.spacing()

	local availWidth = ui.getContentRegion().x
	local stackCivilTax = ui.isMobile
	if not stackCivilTax then
		local col0Width = math.floor(availWidth * 0.50)
		ui.columns(2, "LobbyCivilTaxCols", false)
		ui.setColumnWidth(0, col0Width)
	end

	-- Left Column: Residency & Civic Allegiance
	ui.group(function()
		ui.withFont(orbiteer.body, function()
			ui.textColored(colors.uiPrimaryLight, "CIVIL RESIDENCY & JURISDICTION")
		end)
		ui.spacing()

		local cit = FactionRoles.GetCitizenship()
		local activeMil = FactionRoles.GetActiveEnlistment()
		local sysFactionName = (Game.system and Game.system.faction and Game.system.faction.name) or "Independent Systems"

		local residencyStatusStr
		if resInfo.isResident then
			if resInfo.canChange then
				residencyStatusStr = "Term Expired (Eligible to Transfer)"
			else
				residencyStatusStr = string.format("Active (Locked: %d days remaining)", resInfo.remainingDays)
			end
		else
			residencyStatusStr = "Stateless / Transient Pilot"
		end

		local citizenshipStr
		if cit then
			citizenshipStr = cit.factionName .. (cit.lockedByMilitary and " (Military Service Lock)" or "")
		elseif resInfo.isResident and not FactionRoles.IsStatelessFaction(resInfo.homeFaction) then
			citizenshipStr = string.format("Stateless (Eligible to Claim in %s)", resInfo.homeFaction)
		else
			citizenshipStr = "Stateless"
		end

		local rateStr = string.format("%.1f%% (Faction %.1f%% + System %+.1f%%)",
			resInfo.effectiveRate * 100,
			resInfo.baselineRate * 100,
			resInfo.systemModifier * 100)

		textTable.draw({
			{ "Current Port of Call", (station and station.label) or "Unknown Station" },
			{ "Registered Home Station", resInfo.homeStationName },
			{ "Home System", resInfo.homeSystemName },
			{ "Governing Faction", resInfo.homeFaction },
			{ "Citizenship", citizenshipStr },
			{ "Residency Status", residencyStatusStr },
			{ "Effective Tax Rate", rateStr },
		})

		ui.spacing()
		if resInfo.isResident and not resInfo.canChange then
			local termNote = activeMil
				and string.format("90-Day Residency Commitment: %d / %d Days (Transfers locked to %s)", resInfo.termDaysTotal - resInfo.remainingDays, resInfo.termDaysTotal, activeMil)
				or string.format("90-Day Residency Commitment: %d / %d Days", resInfo.termDaysTotal - resInfo.remainingDays, resInfo.termDaysTotal)
			ui.textColored(colors.fontDim, termNote)
			local gaugeHeight = math.max(math.ceil(18 * uniformScale), pionillium.details.size + 6)
			local gaugeWidth = ui.getContentRegion().x
			local gaugePos = ui.getCursorScreenPos()
			gaugePos.y = gaugePos.y + gaugeHeight * 0.5
			ui.dummy(Vector2(gaugeWidth, gaugeHeight))
			ui.gauge(gaugePos, resInfo.progress * 100, '', "%d%% Term Elapsed",
				0, 100, icons.station or icons.info, false, colors.gaugeEquipmentMarket, '',
				gaugeWidth, gaugeHeight, pionillium.details)
		end

		ui.spacing()

		ui.withFont(orbiteer.body, function()
			ui.textColored(isPrison and colors.alertRed or colors.fontDim, isPrison and "HIGH-SECURITY CORRECTIONAL FACILITY" or "RESIDENCY PRIVILEGES & INCENTIVES")
		end)

		local actionBtnH = math.max(ui.getFrameHeight() + 6, math.ceil(30 * uniformScale))

		if isPrison then
			ui.bulletText("Incarceration Jurisdiction: Station strictly serves penal and judicial functions.")
			ui.bulletText("Civil Status Suspended: Commercial residency and tax domicile are strictly prohibited.")
			ui.bulletText("Starport Flight Clearance: Granted only to discharged pilots or verified couriers.")
			ui.spacing()
			local actionBtnSize = Vector2(ui.getContentRegion().x, actionBtnH)
			ui.withStyleColors({ Button = ui.theme.buttonColors.disabled.normal, Text = colors.fontDim }, function()
				ui.button("CIVIL RESIDENCY PROHIBITED AT CORRECTIONAL FACILITY##lobbyRes", actionBtnSize)
			end)
		else
			ui.bulletText("Subsidized Ship Insurance: 40% reduction on rebuy deductible (3% vs 5%).")
			ui.bulletText("Academic Cartography Credit: +10% scan value & 25% tax rebate at Home Port.")
			ui.bulletText("Home Fiduciary Rebate: 20% discount on Financial Manager onboarding fee at Home Port.")
			ui.bulletText("Faction Legal Standing: System defense patrol protection in core lanes.")

			ui.spacing()
			if station then
				local isCurrentHome = (resInfo.isResident and resInfo.homeStationName == station.label)
				local actionBtnSize = Vector2(ui.getContentRegion().x, actionBtnH)
				local canMoveFaction, lockReason = FactionRoles.CanChangeResidencyToFaction(sysFactionName)
				if isCurrentHome then
					ui.withStyleColors({ Button = ui.theme.buttonColors.disabled.normal, Text = colors.fontDim }, function()
						ui.button("CURRENT REGISTERED HOME STATION##lobbyRes", actionBtnSize)
					end)
				elseif not resInfo.canChange then
					ui.withStyleColors({ Button = ui.theme.buttonColors.disabled.normal, Text = colors.fontDim }, function()
						ui.button(string.format("RESIDENCY LOCKED (%d DAYS REMAINING)##lobbyRes", resInfo.remainingDays), actionBtnSize)
					end)
				elseif not canMoveFaction then
					ui.withStyleColors({ Button = ui.theme.buttonColors.disabled.normal, Text = colors.alertRed }, function()
						ui.button(string.format("RESIDENCY TRANSFER LOCKED TO %s (ACTIVE MILITARY SERVICE)##lobbyRes", string.upper(activeMil or "")), actionBtnSize)
					end)
					if ui.isItemHovered() and lockReason then
						ui.setTooltip(lockReason)
					end
				else
					local regLabel = string.format("REGISTER RESIDENCY AT %s (90-DAY TERM)##lobbyRes", string.upper(station.label))
					if ui.button(regLabel, actionBtnSize) then
						local ok, msg = TaxAuthority.RegisterResidency(station)
						if ok then
							residencyStatusBanner = msg
							residencyBannerColor = colors.econProfit or colors.uiPrimaryLight
							ui.playSfx("OK")
						else
							residencyStatusBanner = msg
							residencyBannerColor = colors.alertRed
						end
					end
				end

				-- Citizenship Claim / Renounce Actions
				ui.spacing()
				if resInfo.isResident and not isPrison and not FactionRoles.IsStatelessFaction(resInfo.homeFaction)
					and (not cit or cit.factionName ~= resInfo.homeFaction) and not activeMil then
					local claimLabel = string.format("CLAIM CITIZENSHIP IN %s##lobbyCit", string.upper(resInfo.homeFaction))
					if ui.button(claimLabel, actionBtnSize) then
						local ok, msg = FactionRoles.ClaimCitizenship(resInfo.homeFaction)
						residencyStatusBanner = msg
						residencyBannerColor = ok and (colors.econProfit or colors.uiPrimaryLight) or colors.alertRed
						if ok then ui.playSfx("OK") end
					end
				elseif cit and not cit.lockedByMilitary then
					local renLabel = string.format("RENOUNCE %s CITIZENSHIP##lobbyCit", string.upper(cit.factionName))
					if ui.button(renLabel, actionBtnSize) then
						renounceCitizenshipModal:open()
					end
				elseif cit and cit.lockedByMilitary then
					ui.textColored(colors.fontDim, string.format("Citizenship locked to %s during active military service.", activeMil))
				end
			end
		end

		if residencyStatusBanner then
			ui.spacing()
			ui.textColored(residencyBannerColor, residencyStatusBanner)
		end
	end)

	if stackCivilTax then
		ui.spacing()
		ui.separator()
		ui.spacing()
	else
		ui.nextColumn()
	end

	-- Right Column: Quarterly Tax Statements, Current Quarter Accrual & Payment
	ui.group(function()
		ui.withFont(orbiteer.body, function()
			ui.textColored(colors.uiPrimaryLight, "QUARTERLY TAX ASSESSMENT")
		end)
		ui.withFont(pionillium.details, function()
			ui.withStyleColors({ Text = colors.fontDim }, function()
				ui.textWrapped("Quarterly Cycle: Profits report at quarter end (Mar/Jun/Sep/Dec) and remain payable until end of the following quarter.")
			end)
		end)
		ui.spacing()

		local dueStatusStr
		local reportedDue = assess.reportedTaxDue or assess.accruedTax or 0
		if assess.isDelinquent then
			dueStatusStr = "DELINQUENT - 5% LATE PENALTY APPLIED"
		elseif reportedDue > 0 and assess.earliestDueLabel then
			dueStatusStr = string.format("Due by %s (%d days grace remaining)", assess.earliestDueLabel, assess.daysUntilDue or 0)
		elseif (assess.currentQuarterTax or 0) > 0 then
			dueStatusStr = string.format("Accruing %s (Reports %s)", assess.currentQuarterLabel or "Current Qtr", assess.currentQuarterReportLabel or "Quarter End")
		else
			dueStatusStr = "No Reported Taxes Pending"
		end

		local curAccrualStr = string.format("%s (Reports %s, Due %s)",
			Format.Money(assess.currentQuarterTax or 0),
			assess.currentQuarterReportLabel or "Quarter End",
			assess.currentQuarterDueLabel or "Next Quarter End")

		local taxRows = {
			{ "Your Liquid Capital", Format.Money(playerMoney) },
			{ "Quarterly Filing Status", dueStatusStr },
			{ string.format("Current Quarter (%s)", assess.currentQuarterLabel or "Accruing"), curAccrualStr },
			{ "Flagship Trade Net Profit Tax", Format.Money(assess.breakdown.tradeProfitTax or 0) },
			{ "Autonomous Fleet Operations Tax", Format.Money(assess.breakdown.fleetOperationsTax or 0) },
		}
		if (assess.breakdown.stationOperationsTax or 0) > 0 then
			table.insert(taxRows, { "Station & Industrial Ops Tax", Format.Money(assess.breakdown.stationOperationsTax or 0) })
		end
		table.insert(taxRows, { "Contracts, Missions & Bounties Tax", Format.Money(assess.breakdown.bbsJobsTax or 0) })
		table.insert(taxRows, { "Cartographic Survey Tax", Format.Money(assess.breakdown.cartographyTax or 0) })
		table.insert(taxRows, { "Equities & Dividends Tax", Format.Money(assess.breakdown.investmentTax or 0) })
		table.insert(taxRows, { "Lottery Windfall Tax Withheld", string.format("%s (30%% Net Profit Withheld)", Format.Money(assess.breakdown.windfallTaxWithheld or 0)) })
		table.insert(taxRows, { "Crew & Captain Salaries Deducted", Format.Money(assess.breakdown.crewPayrollDeducted or 0) })
		table.insert(taxRows, { "Deductible Operating Expenses", string.format("%s (Pool: %s)", Format.Money(assess.breakdown.operatingExpensesDeducted or 0), Format.Money(assess.deductibleExpensePool or 0)) })
		table.insert(taxRows, { "Total Taxes Paid to Date", Format.Money(assess.stats.totalTaxPaid or 0) })
		textTable.draw(taxRows)

		if assess.statements and #assess.statements > 0 then
			ui.spacing()
			ui.withFont(pionillium.details, function()
				ui.textColored(colors.uiPrimaryLight, "REPORTED QUARTERLY STATEMENTS DUE:")
				for _, stmt in ipairs(assess.statements) do
					local sCol = stmt.isDelinquent and colors.alertRed or colors.alertYellow
					local deadlineText = stmt.isDelinquent
						and string.format("DELINQUENT (+%s penalty)", Format.Money(stmt.penalty or 0))
						or string.format("Payable until %s (%dd left)", stmt.dueLabel or "Next Qtr End", stmt.daysUntilDue or 0)
					ui.textColored(sCol, string.format("• %s: %s  —  %s", stmt.label, Format.Money(stmt.tax or 0), deadlineText))
				end
			end)
		end

		local curPos = ui.getCursorScreenPos()
		local colW = ui.getContentRegion().x
		ui.addLine(curPos, Vector2(curPos.x + colW, curPos.y), colors.border or colors.fontDim, 1.0)
		ui.dummy(Vector2(0, math.ceil(4 * uniformScale)))

		ui.withFont(orbiteer.heading, function()
			local balColor = (reportedDue > 0 and (assess.isDelinquent and colors.alertRed or colors.alertYellow)) or (colors.econProfit or colors.uiPrimaryLight)
			ui.textColored(balColor, string.format("REPORTED TAX DUE: %s", Format.Money(reportedDue)))
		end)

		ui.withFont(pionillium.body, function()
			if (resInfo.effectiveRate or 0) <= 0 then
				ui.textColored(colors.fontDim, "Jurisdiction rate is 0.0% (Anarchy/Lawless). Register at a lawful port for civil coverage.")
			elseif reportedDue > 0 then
				local statusColor = assess.isDelinquent and colors.alertRed or colors.alertYellow
				ui.textColored(statusColor, string.format("Status: %s", dueStatusStr))
			elseif (assess.currentQuarterTax or 0) > 0 then
				ui.textColored(colors.econProfit or colors.uiPrimaryLight,
					string.format("Status: No Reported Balance Due (%s reported %s)", Format.Money(assess.currentQuarterTax), assess.currentQuarterReportLabel or "at quarter end"))
			else
				ui.textColored(colors.econProfit or colors.uiPrimaryLight, "Status: Account in Good Standing")
			end
		end)

		ui.spacing()
		local payBtnSize = Vector2(ui.getContentRegion().x, math.max(ui.getFrameHeight() + 6, math.ceil(30 * uniformScale)))
		if reportedDue > 0 then
			local canAfford = playerMoney >= reportedDue
			local payBtnLabel = string.format("PAY REPORTED TAXES (%s)##lobbyPayTax", Format.Money(reportedDue))

			if canAfford then
				ui.withStyleColors({ Button = colors.uiPrimaryLight, Text = colors.background or colors.font }, function()
					if ui.button(payBtnLabel, payBtnSize) then
						local ok, msg = TaxAuthority.PayTaxes()
						if ok then
							taxStatusBanner = msg
							taxBannerColor = colors.econProfit or colors.uiPrimaryLight
							ui.playSfx("OK")
						else
							taxStatusBanner = msg
							taxBannerColor = colors.alertRed
						end
					end
				end)
			else
				ui.withStyleColors({ Button = ui.theme.buttonColors.disabled.normal, Text = colors.alertRed }, function()
					ui.button("INSUFFICIENT FUNDS TO SETTLE TAX ASSESSMENT##lobbyPayTax", payBtnSize)
				end)
			end
		else
			ui.withStyleColors({ Button = ui.theme.buttonColors.disabled.normal, Text = colors.fontDim }, function()
				ui.button("NO REPORTED TAXES DUE##lobbyPayTax", payBtnSize)
			end)
		end

		if taxStatusBanner then
			ui.spacing()
			ui.textColored(taxBannerColor, taxStatusBanner)
		end
	end)

	if not stackCivilTax then
		ui.columns(1, "LobbyCivilTaxEnd", false)
	end

	-- Financial Manager Section (Automated Quarterly Tax Settlement)
	ui.spacing()
	ui.separator()
	ui.spacing()
	ui.withFont(orbiteer.body, function()
		ui.textColored(colors.uiPrimaryLight, "FINANCIAL MANAGEMENT & AUTOMATED TAX FILING")
	end)
	ui.spacing()

	local mgrColW = math.floor(availWidth * 0.62)
	ui.columns(2, "LobbyManagerCols", false)
	ui.setColumnWidth(0, mgrColW)

	ui.group(function()
		if mgr.hired then
			local mRows = {
				{ "Retained Financial Manager", string.format("%s — %s", mgr.name or "Officer", mgr.title or "Fiduciary Officer") },
				{ "Mandate Status", "ACTIVE — Auto-Paying Reported Quarterly Taxes" },
				{ "Retaining Office", mgr.hiredStation or "Registered Agency" },
				{ "Quarterly Retainer", string.format("%s / quarter (tax-deductible)", Format.Money(mgr.quarterlyFee or 1500)) },
				{ "Taxes Auto-Settled", string.format("%s (%d quarterly statement(s))", Format.Money(mgr.totalTaxesSettled or 0), mgr.statementsSettled or 0) },
			}
			if mgr.lastPaymentNote and mgr.lastPaymentNote ~= "" then
				table.insert(mRows, { "Latest Ledger Note", mgr.lastPaymentNote })
			end
			textTable.draw(mRows)
		else
			ui.withFont(pionillium.details, function()
				ui.textWrapped("Retain a bonded Financial Manager to monitor quarterly tax statements and automatically settle reported assessments on your behalf—preventing late penalties during multi-month deep-space voyages.")
			end)
			ui.spacing()
			local feeText = mgr.isHomeStationDiscount
				and string.format("%s (-%d%% Home Station Discount, std %s; tax-deductible)", Format.Money(mgr.hireFee or 2000), mgr.homeDiscountPct or 20, Format.Money(mgr.baseHireFee or 2500))
				or string.format("%s (tax-deductible operating expense)", Format.Money(mgr.hireFee or 2500))
			textTable.draw({
				{ "Available Fiduciary Officer", string.format("%s — %s", mgr.candidateName or "Elena Vance", mgr.candidateTitle or "Senior Tax & Fiduciary Officer") },
				{ "Onboarding Fee", feeText },
				{ "Quarterly Retainer", string.format("%s / quarter (auto-billed at quarter close)", Format.Money(mgr.quarterlyFee or 1500)) },
			})
		end
	end)

	ui.nextColumn()

	ui.group(function()
		local mgrBtnSize = Vector2(ui.getContentRegion().x, math.max(ui.getFrameHeight() + 6, math.ceil(32 * uniformScale)))
		if mgr.hired then
			if ui.button("DISMISS FINANCIAL MANAGER##lobbyDismissMgr", mgrBtnSize) then
				local ok, msg = TaxAuthority.DismissManager()
				managerStatusBanner = msg
				managerBannerColor = ok and colors.alertYellow or colors.alertRed
			end
		elseif isPrison then
			ui.withStyleColors({ Button = ui.theme.buttonColors.disabled.normal, Text = colors.fontDim }, function()
				ui.button("FIDUCIARY CONTRACTING UNAVAILABLE AT PRISON##lobbyHireMgr", mgrBtnSize)
			end)
		else
			local hireFee = mgr.hireFee or 2500
			local hireBtnLabel = mgr.isHomeStationDiscount
				and string.format("HIRE FINANCIAL MANAGER (%s · -%d%% HOME)##lobbyHireMgr", Format.Money(hireFee), mgr.homeDiscountPct or 20)
				or string.format("HIRE FINANCIAL MANAGER (%s)##lobbyHireMgr", Format.Money(hireFee))
			if playerMoney >= hireFee then
				ui.withStyleColors({ Button = colors.uiPrimaryLight, Text = colors.background or colors.font }, function()
					if ui.button(hireBtnLabel, mgrBtnSize) then
						local ok, msg = TaxAuthority.HireManager(station)
						managerStatusBanner = msg
						managerBannerColor = ok and (colors.econProfit or colors.uiPrimaryLight) or colors.alertRed
						if ok then ui.playSfx("OK") end
					end
				end)
			else
				ui.withStyleColors({ Button = ui.theme.buttonColors.disabled.normal, Text = colors.alertRed }, function()
					ui.button(string.format("INSUFFICIENT FUNDS TO HIRE (%s)##lobbyHireMgr", Format.Money(hireFee)), mgrBtnSize)
				end)
			end
		end

		if managerStatusBanner then
			ui.spacing()
			ui.textColored(managerBannerColor, managerStatusBanner)
		end
	end)

	ui.columns(1, "LobbyManagerEnd", false)
end

local function drawCivicBallotSection(station)
	local okPE, PoliticsEngine = pcall(require, 'modules.MacroGalaxy.PoliticsEngine')
	if not okPE or not PoliticsEngine or not PoliticsEngine.GetFactionFullStatus then
		ui.textColored(colors.alertRed, "Civic & Electoral Registry offline.")
		return
	end

	local sysFac = (Game.system and Game.system.faction and Game.system.faction.name) or nil
	local cit = FactionRoles.GetCitizenship()
	local targetFaction = (cit and cit.factionName) or sysFac
	local st = targetFaction and PoliticsEngine.GetFactionFullStatus(targetFaction, Game.system) or nil

	if not st then
		ui.spacing()
		ui.textColored(colors.fontDim, "Independent or ungoverned jurisdiction — no formal electoral or legislative body registered here.")
		return
	end

	local sum = st.summary or {}
	local elec = st.activeElection
	local playerMoney = PlayerState.GetMoney()
	local curStanding = (FactionStanding and FactionStanding.Get and FactionStanding.Get(st.name)) or 0
	local cardFlags = ui.ChildFlags { 'AlwaysUseWindowPadding', 'Borders', 'AutoResizeY', 'NavFlattened' }
	local actionBtnH = math.max(ui.getFrameHeight() + 6, math.ceil(30 * uniformScale))

	-- Top Civic Summary Header Card
	ui.child("LobbyCivicSummaryCard", Vector2(0, 0), nil, cardFlags, function()
		local ballotTxt = elec
			and string.format("OPEN (%d days remaining)%s", elec.daysLeft or 1, elec.isSnap and " [SNAP]" or "")
			or (sum.nextEventDays and string.format("%s in %d days", sum.nextEventLabel or "Next Cycle", sum.nextEventDays) or "Life / Succession Tenure")
		local ballotCol = elec and (colors.econProfit or colors.uiPrimaryLight) or colors.fontDim

		ui.columns(4, "LobbyCivicHdrCols", false)
		ui.textColored(colors.fontDim, "JURISDICTION")
		ui.textColored(colors.white, st.name)
		ui.nextColumn()
		ui.textColored(colors.fontDim, "GOVERNANCE & LEADER")
		ui.textWrapped(string.format("%s — %s", sum.govLabel or "?", sum.leaderFullName or "Vacant"))
		ui.nextColumn()
		ui.textColored(colors.fontDim, "ACTIVE MANDATE & STANDING")
		ui.textWrapped(string.format("%s  |  Standing: %+.0f", sum.activeMandateName or "Stability", curStanding))
		ui.nextColumn()
		ui.textColored(colors.fontDim, "ELECTORAL STATUS")
		ui.textColored(ballotCol, ballotTxt)
		ui.columns(1, "LobbyCivicHdrEnd", false)
	end)
	ui.spacing()

	local availWidth = ui.getContentRegion().x
	local col0Width = math.floor(availWidth * 0.50)
	ui.columns(2, "LobbyCivicCols", false)
	ui.setColumnWidth(0, col0Width)

	-- Left Column: Early & Mail-In Ballot Office
	ui.group(function()
		ui.child("LobbyBallotCard", Vector2(0, 0), nil, cardFlags, function()
			ui.withFont(orbiteer.body, function()
				ui.textColored(colors.uiPrimaryLight, "EARLY & MAIL-IN BALLOT OFFICE")
			end)
			ui.withFont(pionillium.details, function()
				ui.textColored(colors.fontDim, "50-day voting window before polling close. Requires active Citizenship and 90+ days Residency tenure.")
			end)
			ui.separator()
			ui.spacing()

			if not elec then
				ui.textWrapped(string.format("Polls are currently closed in %s.", st.name))
				if sum.nextEventDays then
					ui.textColored(colors.fontDim, string.format("The next %s is scheduled in %d days. Early ballots open 50 days prior.", sum.nextEventLabel or "election", sum.nextEventDays))
				else
					ui.textColored(colors.fontDim, "This governance model does not hold public citizen ballots. Use Policy Lobbying on the right to influence directives.")
				end
			else
				local elig = elec.eligibility or {}
				ui.textColored(elig.eligible and (colors.econProfit or colors.uiPrimaryLight) or colors.alertYellow, elig.reason or "Checking eligibility...")
				ui.spacing()

				if elec.playerVoted then
					ui.textColored(colors.econProfit or colors.uiPrimaryLight, "RECEIPT CONFIRMED: Your sealed ballot has been transmitted to the Electoral Commission.")
					ui.spacing()
				end

				ui.textColored(colors.white, "Candidate Slate (Select to Vote or Back):")
				ui.spacing()
				local donations = elec.donations or {}
				for _, c in ipairs(elec.candidates or {}) do
					local isSel = (selectedBallotPartyId == c.partyId)
					local backedAmt = donations[c.partyId] or 0
					local backTag = (backedAmt > 0) and string.format("  [Backed: %s]", Format.Money(backedAmt, false)) or ""
					local candLbl = string.format("%s %s — %s%s##cand_%d", isSel and "[x]" or "[ ]", c.candidateName, c.partyName, backTag, c.partyId)
					if ui.selectable(candLbl, isSel, {}) then
						selectedBallotPartyId = c.partyId
					end
					ui.withFont(pionillium.details, function()
						ui.textColored(colors.uiPrimaryLight, string.format("    Mandate: %s", c.platformName or "Stability"))
						if c.platformSummary and c.platformSummary ~= "" then
							ui.textColored(colors.fontDim, "    " .. c.platformSummary)
						end
					end)
					ui.spacing()
				end

				if not elec.playerVoted then
					if elec.referendums and #elec.referendums > 0 then
						ui.separator()
						ui.spacing()
						ui.textColored(colors.white, "Bundled Ballot Referendums:")
						for _, ref in ipairs(elec.referendums) do
							if selectedRefVotes[ref.id] == nil then selectedRefVotes[ref.id] = true end
							local curVal = selectedRefVotes[ref.id]
							local chRef, newRefVal = ui.checkbox(string.format("%s (Vote YES)##ref_%s", ref.name, ref.id), curVal)
							if chRef then
								selectedRefVotes[ref.id] = newRefVal
							end
							local hint = REF_IMPACT_HINTS[ref.id]
							if hint then
								ui.withFont(pionillium.details, function()
									ui.textColored(colors.fontDim, "    " .. hint)
								end)
							end
						end
					end

					ui.spacing()
					local btnSize = Vector2(ui.getContentRegion().x, actionBtnH)
					if elig.eligible then
						ui.withStyleColors({ Button = colors.uiPrimaryLight, Text = colors.background or colors.font }, function()
							if ui.button("TRANSMIT SEALED EARLY BALLOT##lobbyCastBallot", btnSize) then
								local ok, msg = PoliticsEngine.CastPlayerBallot(st.name, selectedBallotPartyId, selectedRefVotes, Game.time or 0)
								civicStatusBanner = msg
								civicBannerColor = ok and (colors.econProfit or colors.uiPrimaryLight) or colors.alertRed
								if ok then ui.playSfx("OK") end
							end
						end)
					else
						ui.withStyleColors({ Button = ui.theme.buttonColors.disabled.normal, Text = colors.fontDim }, function()
							ui.button("BALLOT LOCKED (ELIGIBILITY REQUIRED)##lobbyCastBallot", btnSize)
						end)
					end
				end
			end
		end)
	end)

	ui.nextColumn()

	-- Right Column: Card 1 (Campaign Patronage) + Card 2 (Policy Lobbying)
	ui.group(function()
		-- Card 1: Campaign Patronage
		ui.child("LobbyPatronageCard", Vector2(0, 0), nil, cardFlags, function()
			ui.withFont(orbiteer.body, function()
				ui.textColored(colors.uiPrimaryLight, "CAMPAIGN PATRONAGE (ELECTION FINANCING)")
			end)
			ui.withFont(pionillium.details, function()
				ui.textWrapped("Finance a party's interstellar campaign during an open election window to boost their campaign visibility and turnout. If your backed party wins office, you earn +3 to +10 Faction Standing.")
			end)
			ui.separator()
			ui.spacing()

			if elec then
				local selCand = nil
				for _, c in ipairs(elec.candidates or {}) do
					if c.partyId == selectedBallotPartyId then selCand = c break end
				end
				local partyName = (selCand and selCand.partyName) or ("Party #" .. tostring(selectedBallotPartyId))
				local curDon = (elec.donations and elec.donations[selectedBallotPartyId]) or 0
				local projRep = (curDon > 0) and math.max(3, math.min(10, math.floor(curDon / 15000))) or 0

				ui.text(string.format("Selected Party: %s", partyName))
				ui.textColored(curDon > 0 and (colors.econProfit or colors.uiPrimaryLight) or colors.fontDim,
					string.format("Your Contribution: %s  |  Projected Win Bonus: +%d Standing", Format.Money(curDon, false), projRep))
				ui.textColored(colors.fontDim, string.format("Available Credits: %s", Format.Money(playerMoney, false)))
				ui.spacing()

				local tiers = {
					{ amt = 5000,   lbl = "Supporter\n5,000 Cr (+3 Rep)" },
					{ amt = 25000,  lbl = "Sponsor\n25,000 Cr (+5 Rep)" },
					{ amt = 100000, lbl = "Major Patron\n100,000 Cr (+10 Rep)" },
				}
				local gap = 6
				local tierW = math.floor((ui.getContentRegion().x - gap * (#tiers - 1)) / #tiers)
				local tierH = math.max(math.ceil(42 * uniformScale), ui.getFrameHeight() * 2)
				for i, t in ipairs(tiers) do
					local canAfford = playerMoney >= t.amt
					if canAfford then
						if ui.button(t.lbl .. "##don_" .. t.amt, Vector2(tierW, tierH)) then
							local ok, msg = PoliticsEngine.MakeCampaignDonation(st.name, selectedBallotPartyId, t.amt, Game.time or 0)
							civicStatusBanner = msg
							civicBannerColor = ok and (colors.econProfit or colors.uiPrimaryLight) or colors.alertRed
							if ok then ui.playSfx("OK") end
						end
					else
						ui.withStyleColors({ Button = ui.theme.buttonColors.disabled.normal, Text = colors.fontDim }, function()
							ui.button(t.lbl .. "##donDis_" .. t.amt, Vector2(tierW, tierH))
						end)
					end
					if i < #tiers then ui.sameLine(0, gap) end
				end
			else
				ui.textColored(colors.fontDim, "Campaign Patronage opens during active Early Voting windows (50 days before elections).")
				ui.textColored(colors.fontDim, "Policy Lobbying below remains available year-round.")
			end
		end)

		ui.spacing()

		-- Card 2: Policy Lobbying
		ui.child("LobbyPolicyCard", Vector2(0, 0), nil, cardFlags, function()
			ui.withFont(orbiteer.body, function()
				ui.textColored(colors.uiPrimaryLight, "POLICY LOBBYING (DIRECTIVE & VOTE INFLUENCE)")
			end)
			ui.withFont(pionillium.details, function()
				ui.textWrapped("Commit credits to sway the Governing Body's directive votes for 180 days toward your chosen strategic priority.")
			end)
			ui.separator()
			ui.spacing()

			if st.activeLobbying and #st.activeLobbying > 0 then
				ui.textColored(colors.econProfit or colors.uiPrimaryLight, "Active Lobbying Leverage:")
				for _, al in ipairs(st.activeLobbying) do
					ui.textColored(colors.fontDim, string.format("  • %s: +%d vote weight (%d days remaining)", string.upper(al.axis), math.floor(al.mod + 0.5), al.daysLeft))
				end
				ui.spacing()
			end

			ui.textColored(colors.white, "Target Strategic Priority:")
			for idx, ax in ipairs(LOBBY_AXES) do
				local isAx = (selectedLobbyAxisIdx == idx)
				if ui.selectable((isAx and "[x] " or "[ ] ") .. ax.label .. "##lobAx_" .. ax.id, isAx, {}) then
					selectedLobbyAxisIdx = idx
				end
				ui.withFont(pionillium.details, function()
					ui.textColored(colors.fontDim, "    " .. ax.desc)
				end)
			end

			ui.spacing()
			ui.textColored(colors.white, "Lobbying Channel:")
			local chGap = 6
			local chW = math.floor((ui.getContentRegion().x - chGap) * 0.5)
			local chH = math.max(math.ceil(40 * uniformScale), ui.getFrameHeight() * 2)
			local regStyle = (not lobbyDarkMoney) and ui.theme.buttonColors.selected or ui.theme.buttonColors.default
			if ui.button("Registered (15,000 Cr)\nStandard leverage · Zero risk##lobChReg", Vector2(chW, chH), regStyle) then
				lobbyDarkMoney = false
			end
			ui.sameLine(0, chGap)
			local darkStyle = lobbyDarkMoney and ui.theme.buttonColors.danger or ui.theme.buttonColors.default
			if ui.button("Dark-Money (50,000 Cr)\n~1.8x leverage · Leak risk (-12 Rep)##lobChDark", Vector2(chW, chH), darkStyle) then
				lobbyDarkMoney = true
			end

			ui.spacing()
			local axObj = LOBBY_AXES[selectedLobbyAxisIdx] or LOBBY_AXES[1]
			local cost = lobbyDarkMoney and 50000 or 15000
			local lobBtnSize = Vector2(ui.getContentRegion().x, actionBtnH)
			if playerMoney >= cost then
				ui.withStyleColors({ Button = lobbyDarkMoney and colors.alertRed or colors.uiPrimaryLight, Text = colors.background or colors.font }, function()
					if ui.button(string.format("SUBMIT %s LOBBYING (%s)##lobbySubmit", lobbyDarkMoney and "DARK-MONEY" or "REGISTERED", Format.Money(cost, false)), lobBtnSize) then
						local ok, msg, leaked = PoliticsEngine.LobbyGoverningBody(st.name, axObj.id, cost, lobbyDarkMoney, Game.time or 0)
						civicStatusBanner = msg
						civicBannerColor = (ok and not leaked) and (colors.econProfit or colors.uiPrimaryLight) or colors.alertRed
						if ok then ui.playSfx("OK") end
					end
				end)
			else
				ui.withStyleColors({ Button = ui.theme.buttonColors.disabled.normal, Text = colors.alertRed }, function()
					ui.button(string.format("INSUFFICIENT CREDITS (%s REQUIRED)##lobbySubmit", Format.Money(cost, false)), lobBtnSize)
				end)
			end
		end)

		if civicStatusBanner then
			ui.spacing()
			ui.textColored(civicBannerColor, civicStatusBanner)
		end
	end)

	ui.columns(1, "LobbyCivicEnd", false)
end

local function drawPlayerInfo()
	if Insurance.HasIncarcerationRecord() and not incarcerationModal.isOpen and incarcerationModal.stackIdx == -1 then
		incarcerationModal:open()
	end

	local station = Game.player:GetDockedWith()
	if not shipDef and Game.player then
		shipDef = ShipDef[Game.player.shipId]
	end

	if(not (station and shipDef)) then return end

	local tech_certified

	if station.techLevel == 11 then
		tech_certified = l.TECH_CERTIFIED_MILITARY
	else
		tech_certified = string.interp(l.TECH_CERTIFIED, { tech_level = station.techLevel})
	end

	local station_docks = string.interp(l.STATION_DOCKS, { total_docking_pads = string.format("%d", station.numDocks),})

	local orbit_period = station.path:GetSystemBody().orbitPeriod

	local station_frameBody = Space.GetBody(station.path:GetSystemBody().parent.index)
	local local_gravity_pressure = ""
	if station.type == "STARPORT_SURFACE" then
		if station.path:GetSystemBody().parent.hasAtmosphere then
			local_gravity_pressure = string.format(l.STATION_LOCAL_GRAVITY_PRESSURE, (station.path:GetSystemBody().parent.gravity/9.8), station_frameBody:GetAtmosphericState(station))
		else
			local_gravity_pressure = string.format(l.STATION_LOCAL_GRAVITY, (station.path:GetSystemBody().parent.gravity/9.8))
		end
	end

	local station_orbit_info = ""
	if station.type == "STARPORT_ORBITAL" then
		station_orbit_info =
			string.interp(l.STATION_ORBIT, { orbit_period = string.format("%.2f", orbit_period),
				parent_body = station.path:GetSystemBody().parent.name})
	end

	ui.withFont(pionillium.body, function()
		ui.withStyleVars({ItemSpacing = widgetSizes.itemSpacing}, function()
			PageLayout.drawSinglePanel("StationCivilInfo", "StationLobbyContact", function()
				local stationRows = {
					{ tech_certified, "" },
					{ station_docks, "" },
				}
				if station_orbit_info ~= "" then
					table.insert(stationRows, { station_orbit_info, "" })
				end
				if local_gravity_pressure ~= "" then
					table.insert(stationRows, { local_gravity_pressure, "" })
				end
				textTable.withHeading(station.label, orbiteer.heading, stationRows)

				ui.spacing()
				local ballotOpen = false
				local okPE, PoliticsEngine = pcall(require, 'modules.MacroGalaxy.PoliticsEngine')
				if okPE and PoliticsEngine and PoliticsEngine.GetFactionDossierSummary then
					local cit = FactionRoles.GetCitizenship()
					local chkFac = (cit and cit.factionName) or (Game.system and Game.system.faction and Game.system.faction.name)
					local pol = chkFac and PoliticsEngine.GetFactionDossierSummary(chkFac)
					if pol and pol.ballotOpenDays then
						ballotOpen = true
					end
				end

				local civicLbl = ballotOpen and "Civic / Ballot [OPEN]###lobbyCivic" or "Civic / Ballot & Lobbying###lobbyCivic"
				local lobbyTabs = {
					{ name = "Civil Administration & Tax###lobbyAdmin", draw = drawCivilAdministrationSection },
					{ name = civicLbl, draw = drawCivicBallotSection },
				}
				ui.tabBarFont("lobbyTabs", lobbyTabs, pionillium.heading, station)
			end, function()
				if(face ~= nil) then face:render() end

				ui.spacing()
				ui.separator()
				ui.spacing()
				ui.withFont(pionillium.details, function()
					local lineH = ui.getTextLineHeight()
					ui.icon(icons.comms, Vector2(lineH), colors.uiPrimaryLight)
					ui.sameLine()
					ui.textColored(colors.uiPrimaryLight, "PORT-OPS // TRAFFIC-CTRL")
					local rightText = ui.isMobile and "FLIGHT OPS // TELEMETRY" or "STARPORT FLIGHT OPERATIONS // TELEMETRY LINK"
					if ui.isMobile then
						ui.newLine()
						ui.textColored(colors.fontDim, rightText)
					else
						local rw = ui.calcTextSize(rightText).x
						ui.sameLine()
						local avail = ui.getContentRegion().x
						if avail > rw + 8 then
							ui.addCursorPos(Vector2(avail - rw, 0))
							ui.textColored(colors.fontDim, rightText)
						else
							ui.newLine()
							ui.textColored(colors.fontDim, rightText)
						end
					end
				end)
				ui.separator()
				ui.spacing()
				ui.withFont(pionillium.body, function()
					ui.textWrapped("Starport Flight Operations telemetry link verified. Docking bay clearance and orbital traffic monitoring standing by. Request departure clearance when pre-flight checks are complete.")
				end)
				ui.spacing()

				local size = Vector2(ui.getContentRegion().x, widgetSizes.buttonLaunchSize.y)
				local claim = Insurance.GetActiveClaim()
				if claim and not claim.resolved then
					ui.withFont(pionillium.body, function()
						local claimShipDef = ShipDef[claim.hullId]
						local name = claim.shipName or (claimShipDef and claimShipDef.name) or "destroyed vessel"
						ui.textColored(colors.alertRed, string.format("LAUNCH LOCKED: Open insurance claim pending for %s. Rebuy your ship or claim payout at the Insurance & SAR office.", name))
					end)
					ui.spacing()
					ui.withFont(orbiteer.medlarge, function()
						ui.withStyleColors({ Button = colors.alertRed }, function()
							if ui.button("SETTLE INSURANCE CLAIM TO LAUNCH##lobbyInsurance", size) then
								StationView:SwitchTo("insurance")
							end
						end)
					end)
				else
					ui.withFont(orbiteer.title, function()
						if ui.button(l.REQUEST_LAUNCH, size) then
							requestLaunch(station)
						end
					end)
				end
			end)
		end)
	end)
end

StationView:registerView({
	id = "lobby",
	name = l.LOBBY,
	icon = ui.theme.icons.info,
	securityMode = "signature",
	showView = true,
	draw = drawPlayerInfo,
	refresh = function()
		taxStatusBanner = nil
		residencyStatusBanner = nil
		managerStatusBanner = nil
		civicStatusBanner = nil
		local station = Game.player:GetDockedWith()
		shipDef = ShipDef[Game.player.shipId]

		if (station) then
			if (stationSeed ~= station.seed) then
				stationSeed = station.seed
				local rand = Rand.New(station.seed)
				face = PiGuiFace.New(Character.New({ title = l.STATION_MANAGER }, rand), {itemSpacing = widgetSizes.itemSpacing})
			end
		end

		if Insurance.HasIncarcerationRecord() and not incarcerationModal.isOpen and incarcerationModal.stackIdx == -1 then
			incarcerationModal:open()
		end
	end,
	debugReload = function()
		package.reimport()
	end
})

Event.Register("onPlayerRescued", function()
	if Insurance.HasIncarcerationRecord() and not incarcerationModal.isOpen and incarcerationModal.stackIdx == -1 then
		incarcerationModal:open()
	end
end)
