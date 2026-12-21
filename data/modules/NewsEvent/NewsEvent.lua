-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

-- NewsEvent can register events, that lead to "newspaper articles"
-- (non-interactive adverts) on the BBS. NewsEvents can just be text
-- bulletins, or something that has an effect on the universe, like
-- commodity prices.


-- TODO(?):
-- [ ] Default to date while in hyperspace for publication/event date
--     - both Obituary & Commodity implmeent it
--
-- FUTURE WORK:
-- - After an event has occured, block it from being spawned for some time?
-- - Ideally News should not be placed on BBS but in Lobby, or some new place


local Engine                  = require 'Engine'
local Format                  = require 'Format'
local Game                    = require 'Game'
local Event                   = require 'Event'
local Serializer              = require 'Serializer'
local Lang                    = require 'Lang'

local debugView               = require 'pigui.views.debug'
local ui                      = require 'pigui'

local l                       = Lang.GetResource("module-newsevent")

local NewsEvent               = {}
NewsEvent.JumpDate            = 0   -- track time spent in hyperspace

local types                   = {}  -- name -> handler table (not serialized)
local events                  = {}  -- id -> event (serialized)
local ads                     = {}  -- advert ref -> { id = eventId, station = station
local loaded                  = nil -- data handed over by the serializer, consumed in onGameStart

local nextId                  = 1

-- constants (be members of NewsEvent class?)
local maxIndexOfIndNewspapers = 10
local maxIndexOfTitles        = 5


-- handler fields (all optional):
--   placeAdvert(station, event),      return true to place
--   onDocked(event, station, ship)    player docked in the event's system
--   onUndocked(event, station, ship)  player undocked in the event's system
--   onExpire(event)
--   getBody(event) -> string (body of advert), if absent, event.body is used
--   createEvent(date)                 for debug menu
function NewsEvent.RegisterType(name, handler)
	types[name] = handler or {}

	-- Validate function names in handler
	local valid = { placeAdvert = 1, onDocked = 1, onUndocked = 1, onExpire = 1, getBody = 1, createEvent = 1 }
	for k, _ in pairs(handler) do
		assert(valid[k], "Invalid function name in handler: " .. k)
	end
end

function NewsEvent.MakeNews(spec)
	assert(types[spec.type], "unknown news type: " .. tostring(spec.type))
	local date = spec.date or Game.time
	--- xxx
	local duration = date + (30 * 86400)

	local ev = {
		id       = nextId,
		type     = spec.type,
		date     = date, -- publication date
		syspath  = spec.syspath or Game.system.path,
		expires  = spec.expires or (date + duration),
		headline = spec.headline, -- advert primary headline
		desc     = spec.desc, -- advert secondary headline/description
		body     = spec.body, -- advert body
		data     = spec.data or {}, -- payload
	}
	events[ev.id] = ev
	nextId = nextId + 1
	return ev
end

function NewsEvent.Remove(ev)
	-- remove event
	events[ev.id] = nil

	-- also remove ads pointing to event ev

	--- yyy corner-case: what happens if player has visited several
	--- stations -> they all have advert for event, need to loop
	--- through them as well
	for ref, ad in pairs(ads) do
		print(ad.id, ev.id)
		if ad.id == ev.id then ad.station:RemoveAdvert(ref) end
	end
end

function NewsEvent.Count(typeName)
	local n = 0
	for _, ev in pairs(events) do
		if not typeName or ev.type == typeName then n = n + 1 end
	end
	return n
end

-- 1.0 at start -> 0.0 at end
function NewsEvent.Progress(ev)
	return math.max(0, (ev.expires - Game.time) / (ev.expires - ev.date))
end

function NewsEvent.TravelBasedExpiry(targetSys)
	local dist = targetSys:DistanceTo(Game.system) -- from here to there
	local hyperTime = 6200 * dist ^ 2           -- hyperspace duration to get there
	local inSystemTime = 5 * 86400              -- in system duration to get there

	return Game.time + hyperTime * Engine.rand:Number(0.9, 1.6) + inSystemTime
end

local function get_newspaper(syspath)
	local faction = syspath:GetStarSystem().faction.name
	print('news faction:', faction)

	if faction == "Solar Federation" then
		return l.NEWSPAPER_FED
	elseif faction == "Commonwealth of Independent Worlds" then
		return l.NEWSPAPER_CIW
	elseif faction == "Empire" then
		return l.NEWSPAPER_IMP
	else
		return l["NEWSPAPER_IND_" .. Engine.rand:Integer(0, maxIndexOfIndNewspapers)]
	end
end


local function onChat(form, ref, option)
	local ev = events[ads[ref].id]
	form:Clear()

	local title = string.interp(l["TITLE_" .. Engine.rand:Integer(0, maxIndexOfTitles)],
		{ newspaper = get_newspaper(ev.syspath) })

	form:SetTitle(title .. " " .. ev.headline)

	local handler = types[ev.type]
	local body = handler.getBody and handler.getBody(ev) or ev.body
	form:SetMessage(body)
end


local function onDelete(ref)
	ads[ref] = nil
end


local function placeAdvert(station, ev)
	local newspaper = get_newspaper(ev.syspath)
	local place = true

	-- Allow module user to insert processing & rules
	local handler = types[ev.type]
	if handler and handler.placeAdvert then
		place = handler.placeAdvert(station, ev)
	end
	if not place then return nil end

	local ref = station:AddAdvert({
		title       = newspaper .. ": " .. ev.headline,
		description = ev.desc,
		icon        = "news",
		onChat      = onChat,
		onDelete    = onDelete,
	})
	ads[ref] = { id = ev.id, station = station }
	return ref
end


local function expire()
	for _, ev in pairs(events) do -- assigning nil to existing keys is safe in pairs
		if ev.expires < Game.time then
			local handler = types[ev.type]
			if handler and handler.onExpire then handler.onExpire(ev) end
			NewsEvent.Remove(ev)
		end
	end
end


local function onCreateBB(station)
	-- create ads/"news" for each Event
	for _, ev in pairs(events) do
		placeAdvert(station, ev)
	end
end


local function onLeaveSystem(ship)
	NewsEvent.JumpDate = Game.time
end


local function onEnterSystem(player)
	expire()
end


local function onPlayerDocked(ship, station)
	expire()
	for _, ev in pairs(events) do
		if Game.system.path:IsSameSystem(ev.syspath) then
			local handler = types[ev.type]
			if handler and handler.onDocked then handler.onDocked(ev, station, ship) end
		end
	end
end


local function onPlayerUndocked(ship, station)
	for _, ev in pairs(events) do
		local handler = types[ev.type]
		if handler and handler.onUndocked and Game.system.path:IsSameSystem(ev.syspath) then
			handler.onUndocked(ev, station, ship)
		end
	end
end




-- onGameStart: reset tables, restore events, re-create ads from loaded.ads (by event id)


-- Reset everything that belongs to one game. `types` is deliberately left
-- alone: handlers are registered when scripts are loaded, and the Lua VM is
-- not reset between games, so clearing them would lose them for good.
local function reset()
	events             = {}
	ads                = {}
	nextId             = 1
	NewsEvent.JumpDate = 0
end


local function onGameStart()
	reset()

	-- New game: nothing to restore.
	if not loaded then return end

	events = loaded.events or {}
	NewsEvent.JumpDate = loaded.JumpDate or 0

	-- Keep ids unique even if the saved nextId is missing or behind.
	-- xxx not sure I see the reason, fully - (more robust to future code changes)
	local maxId = 0
	for id in pairs(events) do
		if id > maxId then maxId = id end
	end
	nextId = math.max(loaded.nextId or 1, maxId + 1)

	-- Adverts are not persisted by the engine, so recreate them. The old
	-- refs are meaningless now; addAdvert fills `ads` with fresh ones.
	for _, ad in pairs(loaded.ads or {}) do --- xxx do we need 'or'?
		local ev = events[ad.id]
		if ev and ad.station then
			placeAdvert(ad.station, ev)
		end
	end

	loaded = nil
	-- Expired events are not purged here: their onExpire hooks may touch
	-- the market, which is not ready yet. The next onEnterSystem /
	-- onPlayerDocked runs expire() as usual.
end


-- The Lua VM survives between games, so clean up after ourselves.
local function onGameEnd()
	reset()
	loaded = nil
end


local function serialize()
	return {
		events = events,
		ads = ads,
		nextId = nextId,
		JumpDate = NewsEvent.JumpDate,
	}
end


local function unserialize(data)
	loaded = data
end


Serializer:Register("NewsEvent", serialize, unserialize)

Event.Register("onGameEnd", onGameEnd)
Event.Register("onCreateBB", onCreateBB)
Event.Register("onPlayerDocked", onPlayerDocked)
Event.Register("onPlayerUndocked", onPlayerUndocked)
Event.Register("onLeaveSystem", onLeaveSystem, true)
Event.Register("onEnterSystem", onEnterSystem, true)
Event.Register("onGameStart", onGameStart)


debugView.registerTab("NewsEvent", {
	icon = ui.theme.icons.news,
	label = "NewsEvent",
	show = function() return Game.player ~= nil end,
	draw = function()
		ui.text("NewsEvent")

		for type_name, _ in pairs(types) do
			ui.text(type_name .. ": " .. NewsEvent.Count(type_name))
		end

		for type_name, _ in pairs(types) do
			local handler = types[type_name]
			if handler and handler.createEvent then
				if ui.button("Make event " .. type_name) then
					handler.createEvent(Game.time)
				end
			end
		end

		for _, ev in pairs(events) do
			local dist = ""
			if Game.system then
				dist = string.format("%.2f", ev.syspath:DistanceTo(Game.system))
			end

			local title = ev.type .. ": " .. ev.syspath:GetStarSystem().name .. "\t " .. dist .. " ly"
			if ui.collapsingHeader(ev.id .. ": " .. title, { "DefaultOpen" }) then
				ui.text(ev.headline)
				ui.text(ev.desc)
				ui.text(ev.syspath.sectorX .. ", " .. ev.syspath.sectorY .. ", " .. ev.syspath.sectorZ)
				ui.text("Publication date: " .. Format.Date(ev.date))
				ui.text("Expiration date: " .. Format.Date(ev.expires))

				if ev.data then
					for k, v in pairs(ev.data) do
						ui.text("data: ")
						ui.sameLine()
						ui.text(k)
						ui.sameLine()
						ui.text(v)
					end
				end
				ui.separator()
				ui.textWrapped(ev.body)
			end
		end
	end
})


return NewsEvent
