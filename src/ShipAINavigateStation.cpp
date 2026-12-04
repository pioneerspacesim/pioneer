// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "ShipAINavigateStation.h"

#include "Frame.h"
#include "Game.h"
#include "MathUtil.h"
#include "ModelBody.h"
#include "Pi.h"
#include "SpaceStation.h"
#include "collider/CollisionContact.h"
#include "collider/CollisionSpace.h"
#include "gameconsts.h"
#include "ship/Propulsion.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace {

static const int TUBE_RING_RAYS = 16;
static const int PROBE_FACE_SIZE = 8; // must be >= 2
static const double PROBE_RAY_LEN = 200.0;
static const double PROBE_EXIT_BIAS = 0.25;

static const double MAX_TUBE_SPEED = 25.0;
static const double MAX_PROBE_SPEED = 10.0;
static const double MAX_ANGLE_FOR_MOVING = DEG2RAD(15.0);
static const double CLEARANCE_SAFETY_MARGIN = 10.0;

// In-universe seconds between probe refreshes for a given ship.
static const double PROBE_INTERVAL = 1.0;

struct ShipToConsider {
	DynamicBody *body;
	double probeTime;
};

// Ships that called the interior navigation function during the previous physics step.
std::vector<ShipToConsider> s_considering;

// Bodies allowed to run probes this physics step (chosen from s_considering).
std::vector<DynamicBody *> s_probing;
double s_schedGameTime = -1.0;

bool ShouldProbeThisFrame(DynamicBody *dBody, const StationNavigateHeading &navState)
{
	const double now = Pi::game->GetTime();
	if (now != s_schedGameTime) {
		s_probing.clear();
		const float accel = Pi::game->GetTimeAccelRate();
		if (accel > 0.0f && !s_considering.empty()) {
			std::sort(s_considering.begin(), s_considering.end(),
				[](const ShipToConsider &a, const ShipToConsider &b) {
					return a.probeTime < b.probeTime;
				});

			// Every ship should get one probe frame every PROBE_INTERVAL.
			// So for multiple ships playing in realtime we can handle up to 60 ships by
			// doing one per frame. At high time accel we're basically doing every ship every frame.
			const int n = int(s_considering.size());
			const int budget = 1 + int(n * double(accel) / double(PHYSICS_HZ));

			for (const ShipToConsider &c : s_considering) {
				if (int(s_probing.size()) >= budget)
					break;
				if ((now - c.probeTime) >= PROBE_INTERVAL)
					s_probing.push_back(c.body);
			}
		}
		s_considering.clear();
		s_schedGameTime = now;
	}

	s_considering.push_back({ dBody, navState.probeTime });

	if (!navState.valid)
		return true;

	return std::find(s_probing.begin(), s_probing.end(), dBody) != s_probing.end();
}

double TraceClearance(CollisionSpace *cspace, const vector3d &start, const vector3d &dir, double maxDist, const Geom *ignore)
{
	CollisionContact contact;
	cspace->TraceRay(start, dir, maxDist, &contact, ignore);
	if (contact.userData1)
		return contact.distance;
	return maxDist;
}

// True if a ship-radius sized cylinder toward the exit is free of hits.
bool ExitTubeClear(CollisionSpace *cspace, const vector3d &shipPos, const vector3d &exitDir, double exitDist, double shipRad, const Geom *ignore)
{
	vector3d side = exitDir.Cross(vector3d(0.0, 1.0, 0.0));
	if (side.LengthSqr() < 1e-8)
		side = exitDir.Cross(vector3d(1.0, 0.0, 0.0));
	side = side.NormalizedSafe();
	const vector3d up = side.Cross(exitDir).NormalizedSafe();

	if (TraceClearance(cspace, shipPos, exitDir, exitDist, ignore) < exitDist - 1e-3)
		return false;

	for (int i = 0; i < TUBE_RING_RAYS; ++i) {
		const double a = (2.0 * M_PI * i) / TUBE_RING_RAYS;
		const vector3d offset = (side * cos(a) + up * sin(a)) * shipRad;
		if (TraceClearance(cspace, shipPos + offset, exitDir, exitDist, ignore) < exitDist - 1e-3)
			return false;
	}
	return true;
}

// Add clearance-weighted probe rays for one cube face.
// Does (PROBE_FACE_SIZE-1)*(PROBE_FACE_SIZE-1) rays with u,v in [-1, +1] so the +1
// edge is owned by the opposite-facing pass / neighbouring face start.
// Rays shorter than shipClearance are recorded as forbidden (no weight into sum).
void ProbeOneCubeFace(CollisionSpace *cspace, const vector3d &shipPos, const Geom *ignore, double shipClearance,
	int fixedAxis, double fixedVal,	vector3d &sum, double &nearestHit, std::vector<vector3d> &forbidden)
{
	const int n = PROBE_FACE_SIZE - 1;
	for (int i = 0; i < n; ++i) {
		for (int j = 0; j < n; ++j) {
			const double a = -1.0 + 2.0 * double(i) / double(PROBE_FACE_SIZE - 1);
			const double b = -1.0 + 2.0 * double(j) / double(PROBE_FACE_SIZE - 1);
			vector3d p(0.0);
			if (fixedAxis == 0)
				p = vector3d(fixedVal, a, b);
			else if (fixedAxis == 1)
				p = vector3d(a, fixedVal, b);
			else
				p = vector3d(a, b, fixedVal);

			const vector3d dir = p.NormalizedSafe();
			const double clear = TraceClearance(cspace, shipPos, dir, PROBE_RAY_LEN, ignore);
			nearestHit = std::min(nearestHit, clear);
			if (clear < shipClearance) {
				// We're really close to an obstacle in this direction - add it to the forbidden list
				forbidden.push_back(dir);
				continue;
			}
			const double t = clear / PROBE_RAY_LEN;
			sum += dir * (t * t);
		}
	}
}

// Clearance-weighted net ray sum: each probe ray adds along its direction, so blocked rays
// barely count and open ones dominate. Net direction is therefore "most open space".
// This is how the ship navigates out of obstructed areas.
// Rays that get really close to obstacles are added to a forbidden list and then those are
// used to zero out that direction in the result, so that walls are fully avoided.
vector3d ProbeShipSurroundings(CollisionSpace *cspace, const vector3d &shipPos,
	const vector3d &exitDir, const Geom *ignore, double shipClearance, double &outNearestHit)
{
	vector3d sum(0.0);
	double nearestHit = PROBE_RAY_LEN;
	std::vector<vector3d> forbidden;

	ProbeOneCubeFace(cspace, shipPos, ignore, shipClearance, 0, 1.0, sum, nearestHit, forbidden);
	ProbeOneCubeFace(cspace, shipPos, ignore, shipClearance, 0, -1.0, sum, nearestHit, forbidden);
	ProbeOneCubeFace(cspace, shipPos, ignore, shipClearance, 1, 1.0, sum, nearestHit, forbidden);
	ProbeOneCubeFace(cspace, shipPos, ignore, shipClearance, 1, -1.0, sum, nearestHit, forbidden);
	ProbeOneCubeFace(cspace, shipPos, ignore, shipClearance, 2, 1.0, sum, nearestHit, forbidden);
	ProbeOneCubeFace(cspace, shipPos, ignore, shipClearance, 2, -1.0, sum, nearestHit, forbidden);

	sum += exitDir * PROBE_EXIT_BIAS;
	outNearestHit = nearestHit;

	// Remove any remaining component along forbidden directions (when the ship is close to an obstacle).
	for (const vector3d &f : forbidden) {
		const double d = sum.Dot(f);
		if (d > 0.0)
			sum -= f * d;
	}

	if (sum.LengthSqr() < 1e-8)
		return exitDir;
	return sum.NormalizedSafe();
}

} // namespace

bool AIStationNavigateInterior(DynamicBody *ship, Propulsion *prop, SpaceStation *station, StationNavigateHeading &navState)
{
	const SpaceStationType *stype = station->GetStationType();
	if (!stype->IsOrbitalStation())
		return false;

	// If the ship isn't even in the station's frame, then no need to consider further
	if (ship->GetFrame() != station->GetFrame())
		return false;

	// Check that the ship is within the parking distance - if not then no need to consider further
	const vector3d rel = ship->GetPositionRelTo(station);
	if (rel.Length() > stype->ParkingDistance())
		return false;

	Frame *frame = Frame::GetFrame(ship->GetFrame());
	const vector3d shipPos = ship->GetPosition();
	const vector3d stationPos = station->GetPosition();
	const double shipRad = ship->GetPhysRadius();

	// We're measuring positions based on the center of the ship, so add the ship's radius and
	// a safety margin to ensure that we always clear obstacles.
	const double shipClearance = shipRad + CLEARANCE_SAFETY_MARGIN;

	const matrix3x3d stationOrient = station->GetOrient();
	const vector3d localPos = rel * stationOrient;

	vector3d entranceLocalPos, entranceLocalDir;
	if (!stype->GetNearestEntrance(localPos, entranceLocalPos, entranceLocalDir))
		return false;

	vector3d exitLocalPos, exitLocalDir;
	if (!stype->GetNearestExit(localPos, exitLocalPos, exitLocalDir))
		return false;

	const vector3d entranceOut = stationOrient * entranceLocalDir;
	const vector3d exitOut = stationOrient * exitLocalDir;
	// Pad both entrance and exit to ensure that large ships stay in interior mode until the hull clears.
	const vector3d entrancePos = stationPos + (stationOrient * entranceLocalPos) + (entranceOut * shipClearance);
	const vector3d exitPos = stationPos + (stationOrient * exitLocalPos) + (exitOut * shipClearance);

	// If the ship hasn't yet reached the entrance, then we're not inside the station.
	if ((shipPos - entrancePos).Dot(entranceOut) >= 0)
		return false;

	// If the ship is beyond the exit, then we're not inside the station.
	if ((shipPos - exitPos).Dot(exitOut) > 0)
		return false;

	const vector3d toExit = exitPos - shipPos;
	const double exitDist = toExit.Length();
	const vector3d exitDir = (exitDist > 0.0) ? (toExit / exitDist) : exitOut;

	if (ShouldProbeThisFrame(ship, navState)) {
		CollisionSpace *cspace = frame->GetCollisionSpace();
		const Geom *ignore = static_cast<ModelBody *>(ship)->GetGeom();

		vector3d heading = exitDir;
		double clearance = exitDist;

		if (ExitTubeClear(cspace, shipPos, exitDir, exitDist, shipClearance, ignore)) {
			// There is a clear ship-sized corridor to the exit - go straight there
			heading = exitDir;
			clearance = exitDist;
		} else {
			// Path blocked - try to move into open space until we can see the exit
			heading = ProbeShipSurroundings(cspace, shipPos, exitDir, ignore, shipClearance, clearance);
		}

		navState.heading = heading;
		navState.clearance = clearance;
		navState.probeTime = Pi::game->GetTime();
		navState.valid = true;
	}

	const vector3d heading = navState.valid ? navState.heading : exitDir;
	double maxSpeed = navState.valid ? MAX_TUBE_SPEED : MAX_PROBE_SPEED;
	// Slow down when boxed in - we're still trying to find a way out
	if (navState.valid && navState.clearance < PROBE_RAY_LEN * 0.25)
		maxSpeed = std::min(maxSpeed, std::max(5.0, navState.clearance * 0.35));

	// Allow sequential thrusters - when we're manouvering inside a station the autopilot needs all the help it can get
	prop->EndAISequentialThrusters();

	// If we're turning a lot, then stop while doing so. If we're only adjusting heading a little bit then allow moving too.
	const double ang = prop->AIFaceDirection(exitDir);
	if (ang < MAX_ANGLE_FOR_MOVING)
		prop->AIMatchVel(heading * maxSpeed);
	else
		prop->AIMatchVel(vector3d(0.0));

	return true;
}
