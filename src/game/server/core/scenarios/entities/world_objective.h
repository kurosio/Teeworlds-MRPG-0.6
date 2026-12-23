#ifndef GAME_SERVER_SCENARIOS_ENTITIES_WORLD_OBJECTIVE_H
#define GAME_SERVER_SCENARIOS_ENTITIES_WORLD_OBJECTIVE_H

#include <base/vmath.h>
#include <cstdint>
#include <memory>

class CGS;
class CEntityGroup;

// The world owns the entities. No entity callback retains the scenario.
class CWorldObjective
{
	std::weak_ptr<CEntityGroup> m_Group;
	int m_BarID = -1;
	int m_DestinationID = -1;

public:
	CWorldObjective() = default;
	CWorldObjective(const CWorldObjective&) = delete;
	CWorldObjective& operator=(const CWorldObjective&) = delete;
	~CWorldObjective() { Reset(); }

	void Setup(CGS* pGS, int Owner, int64_t Mask, vec2 Position, const vec2* pDestination);
	void Update(int64_t Mask, vec2 Position, float Progress);
	void Reset();
};

#endif
