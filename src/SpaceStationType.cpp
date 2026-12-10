// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "SpaceStationType.h"
#include "FileSystem.h"
#include "JsonUtils.h"
#include "MathUtil.h"
#include "Pi.h"
#include "Ship.h"
#include "StringF.h"
#include "scenegraph/Tag.h"
#include "scenegraph/Model.h"
#include "utils.h"
#include "EnumStrings.h"

#include <algorithm>
#include <map>

// TODO: Fix the horrible control flow that makes this exception type necessary.
struct StationTypeLoadError {};

std::vector<SpaceStationType *> SpaceStationType::surfaceTypes;
std::vector<SpaceStationType *> SpaceStationType::orbitalTypes;

static std::map<std::string, SpaceStationType> s_allTypes;

// How far past the real exit the on-rails undock finishes
static const float UNDOCK_EXIT_MARGIN = 500.0f;

static void SetPortExitFromTag(SpaceStationType::SPort &port, const matrix4x4f &tag)
{
	matrix4x4f m = tag;
	m.Renormalize();
	port.exitDir = (-m.Back()).Normalized();
	port.exitPos = m.GetTranslate();
	port.hasExit = true;
}

SpaceStationType::SpaceStationType(const std::string &id_, const std::string &path_) :
	id(id_),
	model(0),
	modelName(""),
	angVel(0.f),
	dockMethod(SURFACE),
	numDockingPorts(0),
	lastDockStage(DockStage::DOCK_ANIMATION_NONE),
	lastUndockStage(DockStage::UNDOCK_ANIMATION_NONE),
	parkingDistance(0),
	parkingGapSize(0),
	customOnly(false)
{
	Json data = JsonUtils::LoadJsonDataFile(path_);
	if (data.is_null()) {
		Output("couldn't read station def '%s'\n", path_.c_str());
		throw StationTypeLoadError();
	}

	modelName = data.value("model", "");

	const std::string type = data.value("type", "");
	if (type == "surface")
		dockMethod = SURFACE;
	else if (type == "orbital")
		dockMethod = ORBITAL;
	else {
		Output("couldn't parse station def '%s': unknown type '%s'\n", path_.c_str(), type.c_str());
		throw StationTypeLoadError();
	}

	angVel = data.value("angular_velocity", 0.0f);

	parkingDistance = data.value("parking_distance", 0.0f);
	parkingGapSize = data.value("parking_gap_size", 0.0f);

	padOffset = data.value("pad_offset", 150.f);

	customOnly = data.value("custom_only", false);

	model = Pi::FindModel(modelName, /* allowPlaceholder = */ false);
	if (!model) {
		Output("couldn't initialize station type '%s' because the corresponding model ('%s') could not be found.\n", path_.c_str(), modelName.c_str());
		throw StationTypeLoadError();
	}
	OnSetupComplete();
}

void SpaceStationType::OnSetupComplete()
{
	// Since the model contains (almost) all of the docking information we have to extract that
	// and then generate any additional locators and information the station will need from it.

	// First we gather the MatrixTransforms that contain the location and orientation of the docking
	// locators/waypoints. We store some information within the name of these which needs parsing too.

	// Next we build the additional information required for docking ships with SPACE stations
	// on autopilot - this is the only option for docking with SPACE stations currently.
	// This mostly means offsetting from one locator to create the next in the sequence.

	// gather the tags
	std::vector<SceneGraph::Tag *> entrance_mts;
	std::vector<SceneGraph::Tag *> locator_mts;
	std::vector<SceneGraph::Tag *> exit_mts;
	model->FindTagsByStartOfName("entrance_", entrance_mts);
	model->FindTagsByStartOfName("loc_", locator_mts);
	model->FindTagsByStartOfName("exit_", exit_mts);

	Output("%s has:\n %lu entrances,\n %lu pads,\n %lu exits\n", modelName.c_str(), entrance_mts.size(), locator_mts.size(), exit_mts.size());

	// Add the partially initialised ports
	for (SceneGraph::Tag *tag : entrance_mts) {
		int portId;
		PiVerify(1 == sscanf(tag->GetName().c_str(), "entrance_port%d", &portId));
		PiVerify(portId > 0);

		const matrix4x4f &trans = tag->GetGlobalTransform();

		SPort new_port;
		new_port.portId = portId;
		new_port.name = tag->GetName();

		if (SURFACE == dockMethod) {
			const vector3f offDir = trans.Up().Normalized();
			new_port.m_approach[DockStage::APPROACH1] = trans;
			new_port.m_approach[DockStage::APPROACH1].SetTranslate(trans.GetTranslate() + (offDir * 500.0f));
		} else {
			const vector3f offDir = -trans.Back().Normalized();
			new_port.m_approach[DockStage::APPROACH1] = trans;
			new_port.m_approach[DockStage::APPROACH1].SetTranslate(trans.GetTranslate() + (offDir * 1500.0f));
		}
		new_port.m_approach[DockStage::APPROACH2] = trans;
		new_port.m_approach[DockStage::APPROACH1].Renormalize();
		new_port.m_approach[DockStage::APPROACH2].Renormalize();
		m_ports.push_back(new_port);
	}

	// Get the landing pad exit waypoints from the model
	for (SceneGraph::Tag *exitTag : exit_mts) {
		int exitPort = 0;
		if (1 != sscanf(exitTag->GetName().c_str(), "exit_port%d", &exitPort) || exitPort <= 0)
			continue;
		for (SPort &port : m_ports) {
			if (port.portId != exitPort)
				continue;
			SetPortExitFromTag(port, exitTag->GetGlobalTransform());
			break;
		}
	}
	// Also get the approach waypoint
	for (SPort &port : m_ports) {
		if (port.hasExit)
			continue;
		TMapBayIDMat::const_iterator ap2 = port.m_approach.find(DockStage::APPROACH2);
		if (ap2 == port.m_approach.end())
			continue;
		SetPortExitFromTag(port, ap2->second);
	}

	for (auto locIter : locator_mts) {
		int bay, portId;
		int minSize, maxSize;
		char padname[8];
		matrix4x4f locTransform = locIter->GetGlobalTransform();
		locTransform.Renormalize();

		// eg:loc_A001_p01_s0_500_b01
		PiVerify(5 == sscanf(locIter->GetName().c_str(), "loc_%4s_p%d_s%d_%d_b%d", &padname[0], &portId, &minSize, &maxSize, &bay));
		PiVerify(bay > 0 && portId > 0);

		// find the port and setup the rest of it's information
		SPort *port = nullptr;
		matrix4x4f approach1(0.0);
		matrix4x4f approach2(0.0);
		for (auto &rPort : m_ports) {
			if (rPort.portId == portId) {
				port = &rPort;
				rPort.minShipSize = std::min(minSize, rPort.minShipSize);
				rPort.maxShipSize = std::max(maxSize, rPort.maxShipSize);
				rPort.bayIDs.push_back(std::make_pair(bay - 1, padname));
				approach1 = rPort.m_approach[DockStage::APPROACH1];
				approach2 = rPort.m_approach[DockStage::APPROACH2];
				break;
			}
		}
		assert(port);

		// now build the docking/leaving waypoints
		if (SURFACE == dockMethod) {
			// ground stations don't have leaving waypoints.
			m_bayPaths[bay][DockStage::DOCKED] = locTransform; // final (docked)
			lastDockStage = DockStage::DOCK_ANIMATION_NONE;
			lastUndockStage = DockStage::UNDOCK_ANIMATION_NONE;
		} else {
			struct TPointLine {
				// for reference: http://paulbourke.net/geometry/pointlineplane/
				static bool ClosestPointOnLine(const vector3f &Point, const vector3f &LineStart, const vector3f &LineEnd, vector3f &Intersection)
				{
					const float LineMag = (LineStart - LineEnd).Length();

					const float U = (((Point.x - LineStart.x) * (LineEnd.x - LineStart.x)) +
										((Point.y - LineStart.y) * (LineEnd.y - LineStart.y)) +
										((Point.z - LineStart.z) * (LineEnd.z - LineStart.z))) /
						(LineMag * LineMag);

					if (U < 0.0f || U > 1.0f)
						return false; // closest point does not fall within the line segment

					Intersection.x = LineStart.x + U * (LineEnd.x - LineStart.x);
					Intersection.y = LineStart.y + U * (LineEnd.y - LineStart.y);
					Intersection.z = LineStart.z + U * (LineEnd.z - LineStart.z);

					return true;
				}
			};

			// create the docking locators

			// above the pad
			vector3f intersectionPos(0.0f);
			const vector3f approach1Pos = approach1.GetTranslate();
			const vector3f approach2Pos = approach2.GetTranslate();
			{
				const vector3f p0 = locTransform.GetTranslate();			   // plane position
				const vector3f l = (approach2Pos - approach1Pos).Normalized(); // ray direction
				const vector3f l0 = approach1Pos + (l * 10000.0f);

				if (!TPointLine::ClosestPointOnLine(p0, approach1Pos, l0, intersectionPos)) {
					Output("No point found on line segment");
				}
			}
			m_bayPaths[bay][DockStage::DOCK_ANIMATION_1] = locTransform;
			m_bayPaths[bay][DockStage::DOCK_ANIMATION_1].SetTranslate(intersectionPos);
			// final (docked)
			m_bayPaths[bay][DockStage::DOCK_ANIMATION_2] = locTransform;
			lastDockStage = DockStage::DOCK_ANIMATION_2;

			m_bayPaths[bay][DockStage::DOCKED] = locTransform;

			// Leaving: rise onto the corridor axis (pad facing), then fly along
			// the exit tag's forward axis, extended by 500m for a safety margin
			matrix4x4f midOrient = locTransform;
			midOrient.SetTranslate(intersectionPos);

			matrix4x4f endOrient = midOrient;
			if (port->hasExit) {
				const vector3f leaveDir = port->exitDir;
				const vector3f back = (-leaveDir).Normalized();
				vector3f up = midOrient.Up();
				up = up - back * up.Dot(back);
				if (up.LengthSqr() < 1e-6f) {
					up = midOrient.Right();
					up = up - back * up.Dot(back);
				}
				up = up.Normalized();
				const vector3f right = up.Cross(back).Normalized();
				up = back.Cross(right).Normalized();
				endOrient = matrix4x4f(matrix3x3f::FromVectors(right, up, back),
					port->exitPos + leaveDir * UNDOCK_EXIT_MARGIN);
			}

			m_bayPaths[bay][DockStage::UNDOCK_ANIMATION_1] = midOrient;
			m_bayPaths[bay][DockStage::UNDOCK_ANIMATION_2] = endOrient;
			lastUndockStage = DockStage::UNDOCK_ANIMATION_2;
		}
	}

	numDockingPorts = m_bayPaths.size();

	assert(!m_bayPaths.empty());
}

const SpaceStationType::SPort *SpaceStationType::FindPortByBay(const int zeroBaseBayID) const
{
	for (TPorts::const_iterator bayIter = m_ports.begin(), grpEnd = m_ports.end(); bayIter != grpEnd; ++bayIter) {
		for (auto idIter : (*bayIter).bayIDs) {
			if (idIter.first == zeroBaseBayID) {
				return &(*bayIter);
			}
		}
	}
	// is it safer to return that the bay is locked?
	return 0;
}

SpaceStationType::SPort *SpaceStationType::GetPortByBay(const int zeroBaseBayID)
{
	for (TPorts::iterator bayIter = m_ports.begin(), grpEnd = m_ports.end(); bayIter != grpEnd; ++bayIter) {
		for (auto idIter : (*bayIter).bayIDs) {
			if (idIter.first == zeroBaseBayID) {
				return &(*bayIter);
			}
		}
	}
	// is it safer to return that the bay is locked?
	return 0;
}

bool SpaceStationType::GetShipApproachWaypoints(const unsigned int port, DockStage stage, positionOrient_t &outPosOrient) const
{
	bool gotOrient = false;

	const SPort *pPort = FindPortByBay(port);
	if (pPort) {
		TMapBayIDMat::const_iterator stageDataIt = pPort->m_approach.find(stage);
		if (stageDataIt != pPort->m_approach.end()) {
			const matrix4x4f &mt = pPort->m_approach.at(stage);
			outPosOrient.pos = vector3d(mt.GetTranslate());
			outPosOrient.xaxis = vector3d(mt.GetOrient().VectorX());
			outPosOrient.yaxis = vector3d(mt.GetOrient().VectorY());
			outPosOrient.zaxis = vector3d(mt.GetOrient().VectorZ());
			outPosOrient.xaxis = outPosOrient.xaxis.Normalized();
			outPosOrient.yaxis = outPosOrient.yaxis.Normalized();
			outPosOrient.zaxis = outPosOrient.zaxis.Normalized();
			gotOrient = true;
		}
	}
	return gotOrient;
}

bool SpaceStationType::GetNearestEntrance(const vector3d &stationLocalPos, vector3d &outPos, vector3d &outDir) const
{
	bool found = false;
	double bestDistSqr = 0.0;

	for (const SPort &port : m_ports) {
		TMapBayIDMat::const_iterator ap2 = port.m_approach.find(DockStage::APPROACH2);
		if (ap2 == port.m_approach.end())
			continue;

		const matrix4x4f &mt = ap2->second;
		const vector3d pos(mt.GetTranslate());
		const double distSqr = (pos - stationLocalPos).LengthSqr();
		if (!found || distSqr < bestDistSqr) {
			bestDistSqr = distSqr;
			outPos = pos;
			outDir = vector3d((-mt.Back()).Normalized());
			found = true;
		}
	}
	return found;
}

bool SpaceStationType::GetNearestExit(const vector3d &stationLocalPos, vector3d &outPos, vector3d &outDir) const
{
	bool found = false;
	double bestDistSqr = 0.0;

	for (const SPort &port : m_ports) {
		if (!port.hasExit)
			continue;

		const vector3d pos(port.exitPos);
		const double distSqr = (pos - stationLocalPos).LengthSqr();
		if (!found || distSqr < bestDistSqr) {
			bestDistSqr = distSqr;
			outPos = pos;
			outDir = vector3d(port.exitDir);
			found = true;
		}
	}
	return found;
}
/*static*/
void SpaceStationType::Init()
{
	PROFILE_SCOPED()
	static bool isInitted = false;
	if (isInitted)
		return;
	isInitted = true;

	// load all station definitions
	namespace fs = FileSystem;
	for (fs::FileEnumerator files(fs::gameDataFiles, "stations", 0); !files.Finished(); files.Next()) {
		const fs::FileInfo &info = files.Current();
		if (ends_with_ci(info.GetPath(), ".json")) {

			const std::string id(info.GetName().substr(0, info.GetName().size() - 5));
			SpaceStationType *sst = nullptr;

			try {
				SpaceStationType st = SpaceStationType(id, info.GetPath());
				sst = &s_allTypes.try_emplace(st.id, std::move(st)).first->second;
			} catch (StationTypeLoadError) {
				// TODO: Actual error handling would be nice.
				Error("Error while loading Space Station data (check stdout/output.txt).\n");
			}

			if (!sst->customOnly) {
				switch (sst->dockMethod) {
				case SURFACE: surfaceTypes.push_back(sst); break;
				case ORBITAL: orbitalTypes.push_back(sst); break;
				}
			}

		}
	}
}

/*static*/
const SpaceStationType *SpaceStationType::RandomStationType(Random &random, const bool bIsGround)
{
	if (bIsGround) {
		return surfaceTypes[random.Int32(SpaceStationType::surfaceTypes.size())];
	}

	return orbitalTypes[random.Int32(SpaceStationType::orbitalTypes.size())];
}

/*static*/
const SpaceStationType *SpaceStationType::FindByName(const std::string &name)
{
	auto iter = s_allTypes.find(name);
	if (iter == s_allTypes.end())
		return nullptr;

	return &iter->second;
}

DockStage SpaceStationType::PivotStage(DockStage s) const {
	switch (s) {
		// at these stages, the position of the ship relative to the station has
		// already been calculated and is in the shipDocking_t data
		case DockStage::TOUCHDOWN:
		case DockStage::JUST_DOCK:
		case DockStage::LEVELING:
		case DockStage::REPOSITION:
			return DockStage::MANUAL;
		// at these stages, the station does not control the position of the ship
		case DockStage::CLEARANCE_GRANTED:
		case DockStage::LEAVE:
		case DockStage::APPROACH1:
		case DockStage::APPROACH2:
		case DockStage::UNDOCK_BEGIN: // Ground no-rail undock waits here for a clear takeoff tube.
			return DockStage::NONE;
		default: return s;
	}
}

const char *SpaceStationType::DockStageName(DockStage s) const {
	return EnumStrings::GetString("DockStage", int(s));
}

matrix4x4f SpaceStationType::GetStageTransform(int bay, DockStage stage) const
{
	return m_bayPaths.at(bay + 1).at(stage);
}
