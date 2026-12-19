// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#ifndef _SHIPAIPATH_H
#define _SHIPAIPATH_H

#include "FrameId.h"
#include "vector3.h"

class CollisionSpace;
class Geom;

namespace Graphics {
	class Renderer;
} // namespace Graphics

// Shared autopilot path-sensing helpers (not station-specific).

constexpr double AI_PATH_PROBE_RAY_LEN = 200.0;

// Ship-radius cylinder along dir for dist: centre ray + concentric rings. True if clear.
bool IsTubeClearOfObstacles(CollisionSpace *cspace, const vector3d &shipPos, const vector3d &dir, double dist, double shipRad, const Geom *ignore, FrameId frame);

// Clearance-weighted cube-face probes; returns preferred open heading (biased by exitDir).
vector3d ProbeSurroundingsForObstacles(CollisionSpace *cspace, const vector3d &shipPos, const vector3d &exitDir, const Geom *ignore, double shipClearance, double &outNearestHit, FrameId frame);

void AIPathSetDebugDrawRays(bool enabled);
bool AIPathGetDebugDrawRays();
void AIPathRenderDebugRays(Graphics::Renderer *r, FrameId cameraFrame);

#endif
