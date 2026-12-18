-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

local Event       = require 'Event'
local Commodities = require 'Commodities'
local Game        = require 'Game'
local Lang        = require 'Lang'

local lc = Lang.GetResource("core")

-- Utility functions to handle fuel and cargo scooping.
-- These callbacks are triggered from C++ or Lua and are responsible for
-- providing UI feedback about the scooping process.
--
-- Fuel storage itself is handled by Ship:OnScoopFuel (cargo) and by
-- Ship::StaticUpdate (thruster tank).

-- phase:
--   "tank" / "cargo" - scoop engaged for that destination (once per phase)
--   "stop"           - left scoop range
--   "collected"      - whole tonnes added to cargo (amount is the tonne count)
Event.Register("onShipScoopFuel", function(ship, phase, amount)
	if ship ~= Game.player then return end

	if phase == "tank" then
		Game.AddCommsLogLine(lc.FUEL_SCOOP_ACTIVE_FILLING_MAIN_TANK)
	elseif phase == "cargo" then
		Game.AddCommsLogLine(lc.FUEL_SCOOP_ACTIVE_FILLING_CARGO)
	elseif phase == "stop" then
		Game.AddCommsLogLine(lc.FUEL_SCOOP_DEACTIVATED)
	elseif phase == "collected" then
		---@type CargoManager
		local cargoMgr = ship:GetComponent('CargoManager')
		Game.AddCommsLogLine((lc.FUEL_SCOOP_ACTIVE_N_TONNES_H_COLLECTED:gsub('%%quantity',
			cargoMgr:CountCommodity(Commodities.hydrogen))))
	end
end)

Event.Register("onShipScoopCargo", function (ship, success, cargoType)
	if ship ~= Game.player then return end

	if success then
		Game.AddCommsLogLine((lc.CARGO_SCOOP_ACTIVE_1_TONNE_X_COLLECTED:gsub('%%item',
			cargoType:GetName())))
	else
		Game.AddCommsLogLine(lc.CARGO_SCOOP_ATTEMPTED)
	end
end)
