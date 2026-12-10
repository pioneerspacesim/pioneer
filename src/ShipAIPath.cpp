// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "ShipAIPath.h"

#include "Color.h"
#include "Frame.h"
#include "Game.h"
#include "MathUtil.h"
#include "Pi.h"
#include "collider/CollisionContact.h"
#include "collider/CollisionSpace.h"
#include "graphics/Drawables.h"
#include "graphics/Material.h"
#include "graphics/RenderState.h"
#include "graphics/Renderer.h"
#include "graphics/Types.h"
#include "scenegraph/CollisionGeometry.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>

namespace {

static const double TUBE_RING_RADIUS = 10.0;
static const int TUBE_RING_RAYS = 4;

static const int PROBE_FACE_SIZE = 8; // must be >= 2
static const double PROBE_EXIT_BIAS = 0.25;

struct DebugRay {
	vector3d start;
	vector3d end;
	FrameId frame;
	Color color;
};

bool s_debugDrawRays = false;
std::vector<DebugRay> s_debugRays;
double s_debugRayGameTime = -1.0;

Graphics::Drawables::Lines s_debugLines;
std::unique_ptr<Graphics::Material> s_debugLineMat;

void ClearDebugRaysIfNewFrame()
{
	const double t = Pi::game->GetTime();
	if (t != s_debugRayGameTime) {
		s_debugRays.clear();
		s_debugRayGameTime = t;
	}
}

void RecordDebugRay(const vector3d &start, const vector3d &dir, double length, FrameId frame, bool hit)
{
	// If the debug setting to show collision rays is on then we record every ray and draw lines for them.
	// Red lines for rays that had a collision, and green lines for rays that didn't.
	if (!s_debugDrawRays)
		return;
	ClearDebugRaysIfNewFrame();
	const Color color = hit ? Color(255, 64, 64, 220) : Color(64, 255, 96, 160);
	s_debugRays.push_back({ start, start + dir * length, frame, color });
}

void RecordDebugDir(const vector3d &start, const vector3d &dir, FrameId frame, const Color &color)
{
	// If the ray represents a direction only, then draw it at a fixed length
	if (!s_debugDrawRays || dir.LengthSqr() < 1e-8)
		return;
	ClearDebugRaysIfNewFrame();
	s_debugRays.push_back({ start, start + dir.NormalizedSafe() * 80.0, frame, color });
}

double TraceClearance(CollisionSpace *cspace, const vector3d &start, const vector3d &dir, double maxDist, const Geom *ignore, FrameId frame)
{
	// ENTRANCE and DOCKING meshes are trigger volumes, not solid obstacles.
	// So ignore them when considering "Is anything in the way?".
	static const int TRIGGER_FLAGS = int(SceneGraph::CollisionGeometry::DOCKING) | int(SceneGraph::CollisionGeometry::ENTRANCE);

	double traveled = 0.0;
	for (;;) {
		const double remaining = maxDist - traveled;
		if (remaining <= 1e-4) {
			RecordDebugRay(start, dir, maxDist, frame, false);
			return maxDist;
		}

		CollisionContact contact;
		cspace->TraceRay(start + dir * traveled, dir, remaining, &contact, ignore);
		if (!contact.userData1) {
			RecordDebugRay(start, dir, maxDist, frame, false);
			return maxDist;
		}
		if (contact.geomFlag & TRIGGER_FLAGS) {
			// Move a short distance past the trigger surface and continue.
			traveled += contact.distance + 0.05;
			continue;
		}

		const double clear = traveled + contact.distance;
		RecordDebugRay(start, dir, clear, frame, true);
		return clear;
	}
}

// Add clearance-weighted probe rays for one cube face.
// Does (PROBE_FACE_SIZE-1)*(PROBE_FACE_SIZE-1) rays with u,v in [-1, +1] so the +1
// edge is owned by the opposite-facing pass / neighbouring face start.
// Rays shorter than shipClearance are recorded as forbidden and then subtracted
// from the final vector so that the ship always avoids walls.
void ProbeOneCubeFace(CollisionSpace *cspace, const vector3d &shipPos, const Geom *ignore, double shipClearance,
	int fixedAxis, double fixedVal, vector3d &sum, double &nearestHit, std::vector<vector3d> &forbidden, FrameId frame)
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
			const double clear = TraceClearance(cspace, shipPos, dir, AI_PATH_PROBE_RAY_LEN, ignore, frame);
			nearestHit = std::min(nearestHit, clear);
			if (clear < shipClearance) {
				forbidden.push_back(dir);
				continue;
			}
			const double t = clear / AI_PATH_PROBE_RAY_LEN;
			sum += dir * (t * t);
		}
	}
}

} // namespace

bool IsTubeClearOfObstacles(CollisionSpace *cspace, const vector3d &shipPos, const vector3d &dir, double dist, double tubeRadius, const Geom *ignore, FrameId frame)
{
	if (dist <= 0.0)
		return true;

	vector3d side = dir.Cross(vector3d(0.0, 1.0, 0.0));
	if (side.LengthSqr() < 1e-8)
		side = dir.Cross(vector3d(1.0, 0.0, 0.0));
	side = side.NormalizedSafe();
	const vector3d up = side.Cross(dir).NormalizedSafe();

	// A hit only right at the far end still counts as clear.
	const double hitLimit = dist - 1e-3;

	// One ray from the tube centre to the destination. This is the middle of the tube.
	if (TraceClearance(cspace, shipPos, dir, dist, ignore, frame) < hitLimit)
		return false;

	// Concentric rings out to tubeRadius.
	const int nRings = 1 + int(tubeRadius / TUBE_RING_RADIUS);
	for (int i = 1; i <= nRings; ++i) {
		const double ringRad = (double(i) / double(nRings)) * tubeRadius;
		const int nRays = i * TUBE_RING_RAYS;
		// We rotate each ring a little bit to cover more area with each ray, otherwise
		// the rays would line up at 0 and 180 degrees and have larger gaps between them.
		const double phase = DEG2RAD(180.0 / double(nRays));
		for (int j = 0; j < nRays; ++j) {
			const double a = phase + (2.0 * M_PI * double(j)) / double(nRays);
			const vector3d offset = (side * cos(a) + up * sin(a)) * ringRad;
			if (TraceClearance(cspace, shipPos + offset, dir, dist, ignore, frame) < hitLimit)
				return false;
		}
	}
	return true;
}

vector3d ProbeSurroundingsForObstacles(CollisionSpace *cspace, const vector3d &shipPos,	const vector3d &exitDir,
	const Geom *ignore, double shipClearance, double &outNearestHit, FrameId frame)
{
	vector3d sum(0.0);
	double nearestHit = AI_PATH_PROBE_RAY_LEN;
	std::vector<vector3d> forbidden;

	ProbeOneCubeFace(cspace, shipPos, ignore, shipClearance, 0, 1.0, sum, nearestHit, forbidden, frame);
	ProbeOneCubeFace(cspace, shipPos, ignore, shipClearance, 0, -1.0, sum, nearestHit, forbidden, frame);
	ProbeOneCubeFace(cspace, shipPos, ignore, shipClearance, 1, 1.0, sum, nearestHit, forbidden, frame);
	ProbeOneCubeFace(cspace, shipPos, ignore, shipClearance, 1, -1.0, sum, nearestHit, forbidden, frame);
	ProbeOneCubeFace(cspace, shipPos, ignore, shipClearance, 2, 1.0, sum, nearestHit, forbidden, frame);
	ProbeOneCubeFace(cspace, shipPos, ignore, shipClearance, 2, -1.0, sum, nearestHit, forbidden, frame);

	sum += exitDir * PROBE_EXIT_BIAS;
	outNearestHit = nearestHit;

	// Show a blue line for the weighted sum (+ exit bias) before forbidden directions are removed.
	RecordDebugDir(shipPos, sum, frame, Color(64, 128, 255, 255));

	// Strip components that point in a forbidden direction. 
	for (const vector3d &f : forbidden) {
		const double d = sum.Dot(f);
		if (d > 0.0)
			sum -= f * d;
	}

	const vector3d finalDir = (sum.LengthSqr() < 1e-8) ? exitDir : sum.NormalizedSafe();
	// Show a cyan line for the final heading
	RecordDebugDir(shipPos, finalDir, frame, Color(64, 255, 255, 255));
	return finalDir;
}

void AIPathSetDebugDrawRays(bool enabled)
{
	s_debugDrawRays = enabled;
	if (!enabled)
		s_debugRays.clear();
}

bool AIPathGetDebugDrawRays()
{
	return s_debugDrawRays;
}

void AIPathRenderDebugRays(Graphics::Renderer *r, FrameId cameraFrame)
{
	if (!s_debugDrawRays || s_debugRays.empty())
		return;

	// Collision rays are emitted once per second, so clear them after a second has passed
	if (Pi::game->GetTime() - s_debugRayGameTime > 1.0) {
		s_debugRays.clear();
		return;
	}

	if (!s_debugLineMat) {
		Graphics::MaterialDescriptor desc;
		desc.vertexColors = true;
		Graphics::RenderStateDesc rsd;
		rsd.blendMode = Graphics::BLEND_ALPHA;
		rsd.depthWrite = false;
		rsd.primitiveType = Graphics::LINE_SINGLE;
		s_debugLineMat.reset(r->CreateMaterial("vtxColor", desc, rsd, s_debugLines.GetVertexFormat()));
	}

	static std::vector<vector3f> verts;
	static std::vector<Color> colors;
	verts.clear();
	colors.clear();
	verts.reserve(s_debugRays.size() * 2);
	colors.reserve(s_debugRays.size() * 2);

	for (const DebugRay &ray : s_debugRays) {
		matrix4x4d trans;
		Frame::GetFrameTransform(ray.frame, cameraFrame, trans);
		const vector3d s = trans * ray.start;
		const vector3d e = trans * ray.end;
		verts.emplace_back(float(s.x), float(s.y), float(s.z));
		verts.emplace_back(float(e.x), float(e.y), float(e.z));
		colors.push_back(ray.color);
		colors.push_back(ray.color);
	}

	r->SetTransform(matrix4x4f::Identity);
	s_debugLines.SetData(verts.size(), &verts[0], &colors[0]);
	s_debugLines.Draw(r, s_debugLineMat.get());
}
