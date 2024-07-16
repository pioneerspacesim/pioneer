-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

local Engine = require 'Engine'
local Event = require 'Event'
local Format = require 'Format'
local Game = require 'Game'
local Lang = require 'Lang'

local NewsEvent = require 'modules.NewsEvent.NewsEvent'

local debugView = require 'pigui.views.debug'
local ui = require 'pigui'


local l = Lang.GetResource("module-newsobituary")

-- number of adverts, indexed in en.json 1,...,9
local news_indicies = 9

-- Hold all different types of advice/rumours available:
local flavours = {}

-- Hold the ones published on the BBS:
local ads = {}

-- track if player has viewed this news before
local interacted = {}

local eventProbability = 1 -- xxx 0.2 -- probability of news generated when entering system
local maxNumberNews = 1    -- max one (obituary) news at any given time
local minTime = 0          -- xxx 2592000      -- no news the first 1 month of a new game (sec)

-- add Traveller strings to flavours-table:
for i = 1, news_indicies do
	table.insert(flavours, {
		headline = l["NEWS_" .. i .. "_HEADLINE"], -- primary headline
		bodytext = l["NEWS_" .. i .. "_BODYTEXT"], -- article text body
		description = l["NEWS_" .. i .. "_DESCRIPTION"], -- secondary headline
	})

	-- keep track of if we have clicked the advert before or not
	table.insert(interacted, false)
end


local function createNewsEvent(date)
	-- determine which flavour of news to generate
	local n = Engine.rand:Integer(1, #flavours)

	-- (default to local system)
	NewsEvent.MakeNews({
		type     = "obituary",
		date     = date,
		flavour  = n,
		desc     = Format.DateOnly(date) .. " " .. flavours[n].description,
		headline = flavours[n].headline,
		body     = string.interp(flavours[n].bodytext, { date = Format.Date(date) })
	})
end


local function onEnterSystem(player)
	-- only one news of this flavour at a time
	-- xxx should maxNumberNews be for all types {Commodity | Obituary}?

	if NewsEvent.Count("obituary") > maxNumberNews then return end

	local timeInHyper = Game.time - NewsEvent.JumpDate
	local date = Game.time - Engine.rand:Number(0.1, 0.9) * timeInHyper

	-- to test:
	createNewsEvent(date)
	date = Game.time - Engine.rand:Number(0.1, 0.9) * timeInHyper

	if Engine.rand:Number(0, 1) < eventProbability and Game.GetStartTime() > minTime then
		createNewsEvent(date)
	end
end


Event.Register("onEnterSystem", onEnterSystem)


-- NewsEvents.RegisterType("obituary", handler)
NewsEvent.RegisterType("obituary", { createEvent = createNewsEvent })
