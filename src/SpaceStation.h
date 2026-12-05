// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#ifndef _SPACESTATION_H
#define _SPACESTATION_H

#include "ModelBody.h"
#include "Quaternion.h"
#include "SpaceStationType.h"

#define MAX_DOCKING_PORTS 240 //256-(0x10), 0x10 is used because the collision surfaces use it as an identifying flag
#define DOCKING_CLEARANCE_TIMEOUT (10.0 * 60.0)  // (10 min)

class Body;
class Camera;
class CityOnPlanet;
class Frame;
class NavLights;
class Ship;
class Space;
class SystemBody;

namespace Graphics {
	class Renderer;
}

namespace SceneGraph {
	class Animation;
}

class SpaceStation : public ModelBody {
public:
	OBJDEF(SpaceStation, ModelBody, SPACESTATION);
	static void Init();

	enum class DockingRefusedReason { // <enum scope='SpaceStation::DockingRefusedReason' name='DockingRefusedReason' public>
		ClearanceAlreadyGranted,
		TooFarFromStation,
		NoBaysAvailable
	};

	SpaceStation() = delete;
	// Should point to SystemBody in Pi::currentSystem
	SpaceStation(const SystemBody *);
	SpaceStation(const Json &jsonObj, Space *space);

	virtual ~SpaceStation();
	vector3d GetAngVelocity() const override { return vector3d(0, m_type->AngVel(), 0); }
	bool OnCollision(Body *b, Uint32 flags, double relVel) override;
	bool DoShipDamage(Ship *s, Uint32 flags, double relVel);
	// If this ship has clearance and is laterally on its assigned pad, start
	// docking (used when terrain is hit instead of the pad mesh).
	bool TryDockShipFromTerrain(Ship *s);
	void Render(Graphics::Renderer *r, const Camera *camera, const vector3d &viewCoords, const matrix4x4d &viewTransform) override;
	void StaticUpdate(const float timeStep) override;
	void TimeStepUpdate(const float timeStep) override;

	const SystemBody *GetSystemBody() const override { return m_sbody; }
	void PostLoadFixup(Space *space) override;
	void NotifyRemoved(const Body *const removedBody) override;

	void SetLabel(const std::string &label) override;

	// should call Ship::Undock and Ship::SetDockedWith instead
	// Returns true on success, false if permission denied
	bool LaunchShip(Ship *ship, const int port);
	void SetDocked(Ship *ship, const int port);
	void SwapDockedShipsPort(const int oldPort, const int newPort);

	// True if dockedShip's current bay, or another free bay, can hold typeId's AABB.
	bool CanAccommodateShipType(const Ship *dockedShip, const std::string &typeId) const;
	// After a docked ship changes type: revalidate bay size, relocate if needed,
	// and apply the new hull's landing offset immediately. Returns false if no bay fits
	// (Still repositions on the current bay so landing height stays correct).
	bool UpdateDockedShip(Ship *ship);

	int GetNearbyTraffic(double radius);

	bool GetDockingClearance(Ship *s);
	int GetDockingPortCount() const { return m_type->NumDockingPorts(); }
	int GetFreeDockingPort(const Ship *s) const; // returns -1 if none free
	int GetFreeDockingPort(double bboxRad, int treatBayAsFree = -1) const;
	int GetMyDockingPort(const Ship *s) const;
	int NumShipsDocked() const;

	const SpaceStationType *GetStationType() const { return m_type; }
	bool IsGroundStation() const;

	bool AllocateStaticSlot(int &slot);

	// use docking bay position, if player has been granted permission
	vector3d GetTargetIndicatorPosition() const override;

	// need this now because stations rotate in their frame
	void UpdateInterpTransform(double alpha) override;

	// Return true if any lightning changes were applied, only do so if body is inside
	// or near enough to the station
	bool CalcInteriorLighting(const Body *b, Color4ub& sLight, double& sIntensity) const;


protected:
	void SaveToJson(Json &jsonObj, Space *space) override;

private:
	void DockingUpdate(const double timeStep);
	void PositionDockingShip(Ship *ship, int port) const;
	void PositionDockedShip(Ship *ship, int port) const;
	bool LevelShip(Ship *ship, int port, const float timeStep);
	void DoLawAndOrder(const double timeStep);
	bool IsPortLocked(const int bay) const;
	void LockPort(const int bay, const bool lockIt);
	double GetDockAnimStageDuration(const int bay, const DockStage stage) const;
	double GetUndockAnimStageDuration(const int bay, const DockStage stage) const;

	struct shipDocking_t {
		shipDocking_t() :
			ship(0),
			shipIndex(0),
			stage(DockStage::NONE),
			stagePos(0),
			fromPos(0.0),
			fromRot(1.0, 0.0, 0.0, 0.0),
			maxOffset(0)
		{}

		Ship *ship;
		int shipIndex; // deserialisation
		DockStage stage;
		double stagePos;  // 0 -> 1.0
		vector3d fromPos; // in station model coords
		Quaterniond fromRot;
		double maxOffset;
	};
	typedef std::vector<shipDocking_t>::const_iterator constShipDockingIter;
	typedef std::vector<shipDocking_t>::iterator shipDockingIter;
	std::vector<shipDocking_t> m_shipDocking;

	SpaceStationType::TPorts m_ports;

	double m_oldAngDisplacement;

	void SwitchToStage(Uint32 bay, DockStage stage);
	void StartDocking(Ship *s, Uint32 bay, bool touchOrbitalPad);
	matrix4x4d GetBayTransform(Uint32 bay) const;

	void InitStation();
	const SpaceStationType *m_type;
	const SystemBody *m_sbody;
	CityOnPlanet *m_adjacentCity;
	enum { NUM_STATIC_SLOTS = 4 };
	bool m_staticSlot[NUM_STATIC_SLOTS];

	SceneGraph::Animation *m_doorAnimation;
	double m_doorAnimationStep;
	double m_doorAnimationState;

	std::unique_ptr<NavLights> m_navLights;
};

#endif /* _SPACESTATION_H */
