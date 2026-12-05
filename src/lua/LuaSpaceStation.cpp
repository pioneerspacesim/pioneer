// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "LuaConstants.h"
#include "LuaObject.h"
#include "LuaUtils.h"
#include "LuaVector.h"
#include "Ship.h"
#include "ShipType.h"
#include "SpaceStation.h"
#include "SpaceStationType.h"

/*
 * Class: SpaceStation
 *
 * Class representing a space station. Inherits from <ModelBody>
 */

/*
 * Method: GetGroundPosition
 *
 * Get latitude, longitude of a station on the ground or nil if this is an orbital station
 *
 * > latitude, longitude = station:GetGroundPosition()
 *
 * Returns:
 *
 *   latitude - the latitude of the station in radians
 *   longitude - the longitude of the station in radians
 *
 * Examples:
 *
 * > -- Get ground position of L.A. when starting on Earth
 * > local la = Game.player:GetDockedWith()
 * > local lat, long = la:GetGroundPosition()
 * > lat = math.rad2deg(lat)
 * > long = math.rad2deg(long)
 */
static int l_spacestation_get_ground_position(lua_State *l)
{
	SpaceStation *s = LuaObject<SpaceStation>::CheckFromLua(1);
	if (!s->IsGroundStation())
		return 0;

	vector3d pos = s->GetPosition();
	double latitude = atan2(pos.y, sqrt(pos.x * pos.x + pos.z * pos.z));
	double longitude = atan2(pos.x, pos.z);
	lua_pushnumber(l, latitude);
	lua_pushnumber(l, longitude);
	return 2;
}

/*
 * Method: RequestDockingClearance
 *
 * Request docking clearance for a specific ship.
 *
 * > clearanceGranted = station:RequestDockingClearance(ship)
 *
 * NOTE: This method will queue an `onDockingClearanceGranted` or
 * `onDockingClearanceDenied` event on success/failure, as the expectation is
 * that requesting docking clearance will eventually be an asynchronous
 * operation.
 *
 * Returns:
 *   clearanceGranted - a boolean indicating whether the ship has been
 *                      approved by ATC to land at this station.
 */
static int l_spacestation_request_docking_clearance(lua_State *l)
{
	SpaceStation *ss = static_cast<SpaceStation *>(LuaObject<Body>::CheckFromLua(1));
	Ship *s = LuaObject<Ship>::CheckFromLua(2);
	bool ok = ss->GetDockingClearance(s);
	lua_pushboolean(l, ok);
	return 1;
}

/*
 * Method: GetAssignedBayNumber
 *
 * Get the assigned docking bay or landing pad for this ship, if any.
 *
 * > bayNumber = station:GetAssignedBayNumber(ship)
 *
 * Returns:
 *   bayNumber - the zero-based index of the landing pad or docking bay this
 *               ship is cleared to land at, or nil if this ship has not
 *               requested docking permission.
 *
 * Examples:
 * > -- Get our current bay number and print it
 * > local num = station:GetAssignedBayNumber(Game.player)
 * > Game.AddCommsLogLine(string.interp("Please proceed to dock at bay {}, thank you!", num + 1), station)
 */
static int l_spacestation_get_assigned_bay_number(lua_State *l)
{
	SpaceStation *ss = static_cast<SpaceStation *>(LuaObject<Body>::CheckFromLua(1));
	Ship *s = LuaObject<Ship>::CheckFromLua(2);
	int number = ss->GetMyDockingPort(s);
	lua_pushnumber(l, number);
	return 1;
}

/*
 * Method: GetAssignedBayNavError
 *
 * Get the position and orientation error relative to the defined docking
 * transform for the assigned bay, if any.
 *
 * > pos, rot = station:GetAssignedBayNavError(ship)
 *
 * Returns:
 *   pos - Vector3, the ship-space position component of the navigation error
 *   dev - Vector3, the heading, pitch, and roll deviation in degrees between the ship's orientation
 *         and the orientation of the docking bay.
 */
static int l_spacestation_get_assigned_bay_nav_error(lua_State *l)
{
	SpaceStation *ss = static_cast<SpaceStation *>(LuaObject<Body>::CheckFromLua(1));
	Ship *s = LuaObject<Ship>::CheckFromLua(2);
	int number = ss->GetMyDockingPort(s);
	if (number < 0) {
		lua_pushnil(l);
		return 1;
	}

	matrix4x4f dockedTransform = ss->GetStationType()->GetStageTransform(number, DockStage::DOCKED);

	const matrix3x3d &orient = ss->GetInterpOrient();
	const vector3d dock_location = orient * vector3d(dockedTransform.GetTranslate());
	const vector3d pos_error = ss->GetInterpPositionRelTo(s);
	const matrix3x3d ship_orient = s->GetInterpOrientRelTo(ss->GetFrame());
	LuaPush(l, (pos_error * s->GetInterpOrient()) + dock_location * ship_orient);

	const matrix3x3d bay_orient = orient * matrix3x3d(dockedTransform.GetOrient());

	vector3d deviation = ship_orient.DeviationAngles(bay_orient);
	LuaPush(l, deviation);

	return 2;
}

/*
 * Method: CanAccommodateShipType
 *
 * Check whether a docked ship can be replaced with another ship type using
 * this station's current bay or another free bay of sufficient size.
 *
 * > ok = station:CanAccommodateShipType(ship, type)
 *
 * Parameters:
 *
 *   ship - the docked <Ship> being replaced
 *   type - the ship type id string (e.g. 'xylophis')
 *
 * Returns:
 *
 *   ok - true if a suitable bay exists
 */
static int l_spacestation_can_accommodate_ship_type(lua_State *l)
{
	SpaceStation *station = LuaObject<SpaceStation>::CheckFromLua(1);
	Ship *ship = LuaObject<Ship>::CheckFromLua(2);
	const char *type = luaL_checkstring(l, 3);

	if (!ShipType::Get(type))
		luaL_error(l, "Unknown ship type '%s'", type);

	lua_pushboolean(l, station->CanAccommodateShipType(ship, type));
	return 1;
}

/*
 * Method: GetNearbyTraffic
 *
 * Gets the number of ships within a specified radius in meters of this station.
 *
 * > nearby = station:GetNearbyTraffic(50000) -- meters
 *
 * Returns:
 *   nearby - the number of ships within the specified radius of the station.
 */
static int l_spacestation_get_nearby_traffic(lua_State *l)
{
	SpaceStation *ss = static_cast<SpaceStation *>(LuaObject<Body>::CheckFromLua(1));
	double radius = LuaPull<double>(l, 2);
	int nearby = ss->GetNearbyTraffic(radius);
	lua_pushnumber(l, nearby);
	return 1;
}

/*
 * Attribute: numDocks
 *
 * The number of docking ports a spacestation has.
 */
static int l_spacestation_attr_num_docks(lua_State *l)
{
	SpaceStation *s = LuaObject<SpaceStation>::CheckFromLua(1);
	lua_pushinteger(l, s->GetDockingPortCount());
	return 1;
}

/*
 * Attribute: numShipsDocked
 *
 * The number of ships docked at spacestation
 */
static int l_spacestation_attr_num_ships_docked(lua_State *l)
{
	SpaceStation *s = LuaObject<SpaceStation>::CheckFromLua(1);
	lua_pushinteger(l, s->NumShipsDocked());
	return 1;
}

/*
 * Attribute: isGroundStation
 *
 * true if station is on the ground, false if its an orbital
 */
static int l_spacestation_attr_is_ground_station(lua_State *l)
{
	SpaceStation *s = LuaObject<SpaceStation>::CheckFromLua(1);
	lua_pushboolean(l, s->IsGroundStation());
	return 1;
}

template <>
const char *LuaObject<SpaceStation>::s_type = "SpaceStation";

template <>
void LuaObject<SpaceStation>::RegisterClass()
{
	const char *l_parent = "ModelBody";

	static const luaL_Reg l_methods[] = {
		{ "GetGroundPosition", l_spacestation_get_ground_position },
		{ "RequestDockingClearance", l_spacestation_request_docking_clearance },
		{ "GetAssignedBayNumber", l_spacestation_get_assigned_bay_number },
		{ "GetAssignedBayNavError", l_spacestation_get_assigned_bay_nav_error },
		{ "CanAccommodateShipType", l_spacestation_can_accommodate_ship_type },
		{ "GetNearbyTraffic", l_spacestation_get_nearby_traffic },

		{ 0, 0 }
	};

	static luaL_Reg l_attrs[] = {
		{ "numDocks", l_spacestation_attr_num_docks },
		{ "isGroundStation", l_spacestation_attr_is_ground_station },
		{ "numShipsDocked", l_spacestation_attr_num_ships_docked },

		{ 0, 0 }
	};

	LuaObjectBase::CreateClass(s_type, l_parent, l_methods, l_attrs, 0);
	LuaObjectBase::RegisterPromotion(l_parent, s_type, LuaObject<SpaceStation>::DynamicCastPromotionTest);
}
