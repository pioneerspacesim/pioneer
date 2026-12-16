-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

-- copy table by value, rather than the default: by reference.
local copyTable = function(T)
	local t2 = {}
	for k, v in pairs(T) do
		t2[k] = v
	end
	return t2
end

-- TODO
-- [ ] stock not zeroed out when arriving at "mission" destination
-- [ ] check wording of each mission type
-- [ ] re-evaluate length of events, seen 'expires = 7y' (when spawning using debug menu)
-- [ ] fix yyy lines

local Comms = require 'Comms'
local Economy = require 'Economy'
local Engine = require 'Engine'
local Lang = require 'Lang'
local Game = require 'Game'
local Event = require 'Event'
local Format = require 'Format'
local Commodities = require 'Commodities'

local NewsEvent = require 'modules.NewsEvent.NewsEvent'

local l = Lang.GetResource("module-newseventcommodity")

local maxDist = 50 -- max distance for spawning news (ly)
local minTime = 0  --- yyy 15768000 -- no news the first 6 months of a new game (sec)

-- to spawn a new event per hyperjump, provided no other news.
local eventProbability = 1 / 20

-- don't allow too many news at the same time:
local maxNumberNews = 3

-- max index of flavoured variants
local maxIndexOfGreetings = 5

local flavours = {
	{
		-- Which commodity is affected:
		cargo = Commodities.medicines.name, -- flavour 0 in en.json
		-- Change in price (and stock):
		multiplier = 4
	},
	{
		cargo = Commodities.battle_weapons.name, --1
		multiplier = 4
	},
	{
		cargo = Commodities.grain.name, --2
		multiplier = 10
	},
	{
		cargo = Commodities.fruit_and_veg.name, --3
		multiplier = 6
	},
	{
		cargo = Commodities.narcotics.name, --4
		multiplier = -4
	},
	{
		cargo = Commodities.slaves.name, --5
		multiplier = 7
	},
	{
		cargo = Commodities.liquor.name, --6
		multiplier = 3
	},
	{
		cargo = Commodities.industrial_machinery.name, --7
		multiplier = 6
	},
	{
		cargo = Commodities.mining_machinery.name, --8
		multiplier = 6
	},
	{
		cargo = Commodities.live_animals.name, --9
		multiplier = 3
	},
	{
		cargo = Commodities.air_processors.name, --10
		multiplier = 5
	},
	{
		cargo = Commodities.animal_meat.name, --11
		multiplier = 3
	},
	{
		cargo = Commodities.computers.name, --12
		multiplier = 3
	},
	{
		cargo = Commodities.robots.name, --13
		multiplier = -4
	},
	{
		cargo = Commodities.plastics.name, --14
		multiplier = 3
	},
	{
		cargo = Commodities.narcotics.name, --15
		multiplier = 4
	},
	{
		cargo = Commodities.farm_machinery.name, --16
		multiplier = 5
	},
	{
		cargo = Commodities.metal_ore.name, --17
		multiplier = -10
	},
	{
		cargo = Commodities.consumer_goods.name, --18
		multiplier = 3
	},
	{
		cargo = Commodities.precious_metals.name, --19
		multiplier = -3
	},
	{
		cargo = Commodities.fertilizer.name, --20
		multiplier = -3
	},
	{
		cargo = Commodities.nerve_gas.name, --21
		multiplier = -4
	},
	{
		cargo = Commodities.hand_weapons.name, --22
		multiplier = 3
	},
	{
		cargo = Commodities.metal_alloys.name, --23
		multiplier = 3
	}
}


-- add strings to flavours
for i = 1, #flavours do
	local f = flavours[i]
	f.headline = l["FLAVOUR_" .. i - 1 .. "_HEADLINE"]
	f.newsbody = l["FLAVOUR_" .. i - 1 .. "_NEWSBODY"]
end

-- is a table of systems, news only travel so far (defined by maxDist)
local nearbySystems

local function createNewsEvent(timeInHyper)
	-- publication date for the news shown on the BBS, i.e. some time
	-- during players time in hyperspace
	local date = Game.time - Engine.rand:Number(0.1, 0.9) * timeInHyper

	-- find system for event, excluding the current one
	if nearbySystems == nil then
		local dist = maxDist * Engine.rand:Number(0.4, 1.0)
		nearbySystems = Game.system:GetNearbySystems(dist, function(s) return #s:GetStationPaths() > 0 end)
	end

	-- scrap news if no systems with stations
	if #nearbySystems == 0 then return end

	local maxChecks, i = 3, 0
	local flavour, cargo, system

	-- make maxChecks attempts to find a flavour whose commodity is
	-- not illegal in all systems in nearbySystems
	repeat
		i = i + 1
		flavour = Engine.rand:Integer(1, #flavours)
		cargo = flavours[flavour].cargo
		local candidateSystems = copyTable(nearbySystems)
		repeat
			local index = Engine.rand:Integer(1, #candidateSystems)
			system = candidateSystems[index]

			if system:IsCommodityLegal(cargo) then
				--print("cargo,", cargo, "is legal in:", system.name)
			else
				--print("cargo,", cargo, "is legal in:", system.name)
				system = nil
			end
			table.remove(candidateSystems, index)
		until system ~= nil or #candidateSystems == 0
	until system ~= nil or maxChecks == i

	-- no system with the commodity found, abort.
	if system == nil then return end

	-- expiration time depends on distance to event
	local distance = system:DistanceTo(Game.system) -- from here to there
	local hyperTime = 6200 * distance ^ 2        -- hyperspace time to get there
	local inSystemTime = 5 * 86400               -- in system time to get there

	--- yyy becomes 7 years?
	local expires = Game.time + hyperTime * Engine.rand:Number(0.9, 1.6) + inSystemTime

	local body = string.interp(flavours[flavour].newsbody, {
		system  = system.path:GetStarSystem().name,
		sectorx = system.path.sectorX,
		sectory = system.path.sectorY,
		sectorz = system.path.sectorZ,
	})

	local headline = string.interp(flavours[flavour].headline, {
		system = system.name,
		cargo  = Commodities[cargo]:GetName(),
	})

	-- Turn string "23:09:27 3 Jan 3200" into "3 Jan 3200:"
	local description = Format.DateOnly(date)

	NewsEvent.MakeNews({
		type     = "commodity",
		syspath  = system.path,
		expires  = expires,
		date     = date,
		desc     = description,
		headline = headline,
		body     = body,
		data     = { cargo = cargo, multiplier = flavours[flavour].multiplier },
	})
end


-- Don't place adverts in the "mission" system, refering to it in 3rd person
local function placeAdvert(station, event)
	-- a system path that points to the current star system
	local currentSystem = Game.system.path

	if currentSystem:IsSameSystem(event.syspath) then
		return false
	end
	return true
end


local function onEnterSystem(player)
	-- remove old news before making new

	local timeInHyperspace = Game.time - NewsEvent.JumpDate

	-- create a news event with low probability
	if Engine.rand:Number(0, 1) < eventProbability and

		NewsEvent.Count("commodity") < maxNumberNews and Game.GetStartTime() > minTime then
		createNewsEvent(timeInHyperspace)
	end
end


local function onLeaveSystem(ship)
	nearbySystems = nil
end

local cache = nil

local onDocked = function(event, station, ship)
	local currentSystem = Game.system.path

	-- if this is the system of the news
	if currentSystem:IsSameSystem(event.syspath) then
		-- send a grateful greeting from the station if the player cargo is right
		local cargo_item = Commodities[event.data.cargo]
		local id = cargo_item.name

		if ship:GetComponent('CargoManager'):CountCommodity(cargo_item) > 0 and event.data.multiplier > 0 then
			local greeting = string.interp(l["GRATEFUL_GREETING_" .. Engine.rand:Integer(0, maxIndexOfGreetings)],
				{ cargo = cargo_item:GetName() })
			Comms.Message(greeting)
		end

		local price = station:GetCommodityPrice(cargo_item)
		local market = station:GetCommodityMarket()

		local supply, demand = market.supply[id], market.demand[id]
		local stock = market.stock[id]

		-- Store original stats for commodity, to reset to later
		cache = { commodity = cargo_item, price = price, supply = supply, demand = demand, stock = stock }

		-- How close to finish? Linear decrease from 1.0 at start -> 0 at end of event
		local progress = (event.expires - Game.time) / (event.expires - event.date)

		local newPrice, newSupply, newDemand
		local multiplier = event.data.multiplier
		if multiplier > 0 then
			newPrice = multiplier * price                    -- increase price
			newSupply = 0                                    -- remove all production
			newDemand = demand * math.ceil(1 + progress * multiplier) -- increase demand
		elseif multiplier < 0 then
			newPrice = math.ceil(price / (1 + math.abs(multiplier))) -- dump price
			newSupply = math.ceil(math.abs(multiplier * supply)) -- spam supply
			newDemand = 0                                    -- station does not buy/consume it
		end

		local newStock = Economy.GetCommodityStockTargetEquilibrium(station:GetSystemBody(), id, newSupply, newDemand)

		-- Blend from absolutely no stock to normal stock levels for this demand as the event goes on
		if newDemand > 0 then
			newStock = math.ceil(newStock * (1.0 - progress) ^ 2)
		end

		-- print("--- NewsEvent old:", cargo_item:GetName(), "price:", price, "stock:", stock, "demand:", demand)
		-- print("--- NewsEvent new:", cargo_item:GetName(), "price:", newPrice, "stock:", newStock, "demand", newDemand)

		station:SetCommodityPrice(cargo_item, newPrice)
		station:SetCommodityStock(cargo_item, newStock, newSupply, newDemand)
	end
end


-- Reset when we leave the station. With current implementation of
-- economy, it would gradually have returned to equilibrium in 12
-- weeks time.
local function onPlayerUndocked(ship, station)
	if cache then
		station:SetCommodityPrice(cache.commodity, cache.price)
		station:SetCommodityStock(cache.commodity, cache.stock, cache.supply, cache.demand)

		-- print("Reset price, stock, demand: ")
		-- local price = station:GetCommodityPrice(cache.commodity)
		-- print("\tprice:", price)
		-- local flow, affinity = Economy.GetStationFlowParams(station, cache.commodity)
		-- local stock, demand = Economy.GetCommodityStockFromFlow(cache.commodity, flow, affinity)
		-- print("\tstock", stock)
		-- print("\tdemand", demand)
		cache = nil
	end
end


-- at the moment, Lua virtual machine is not reset between games,
-- we must clean up after us.
local function onGameEnd()
	nearbySystems = nil
end


Event.Register("onEnterSystem", onEnterSystem)
Event.Register("onLeaveSystem", onLeaveSystem)
Event.Register("onPlayerUndocked", onPlayerUndocked)
Event.Register("onGameEnd", onGameEnd)


NewsEvent.RegisterType("commodity", { placeAdvert = placeAdvert, onDocked = onDocked, createEvent = createNewsEvent })
