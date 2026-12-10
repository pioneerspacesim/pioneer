// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#ifndef _SHIPAINAVIGATESTATION_H
#define _SHIPAINAVIGATESTATION_H

#include "vector3.h"

class DynamicBody;
class Propulsion;
class SpaceStation;

// Current probe / exit steering state for station-interior navigation.
// Owned by AI commands that need interior avoidance (FlyTo, Kill).
struct StationNavigateHeading {
	vector3d heading = vector3d(0.0, 0.0, -1.0);
	double clearance = 1e9;
	double probeTime = -1e9;
	bool valid = false;
};

// If a ship is inside the given orbital station (same frame, within parking
// distance) and not yet past the nearest exit, steer toward that exit with
// obstacle avoidance and return true. Otherwise return false.
bool AIStationNavigateInterior(DynamicBody *ship, Propulsion *prop, SpaceStation *station, StationNavigateHeading &navState);

#endif
