#ifndef GAME_SERVER_SCENARIOS_ENTITIES_WORLD_OBJECTIVE_H
#define GAME_SERVER_SCENARIOS_ENTITIES_WORLD_OBJECTIVE_H

#include <base/vmath.h>
#include <cstdint>
#include <memory>
#include <vector>

class CGS;
class CEntityGroup;
class CBaseEntity;

// The world owns the entities. No entity callback retains the scenario.
class CWorldObjective
{
	struct MovingLine
	{
		CBaseEntity *m_pEntity {};
		vec2 m_FromOffset {};
		vec2 m_ToOffset {};
	};

	std::weak_ptr<CEntityGroup> m_Group;
	std::vector<MovingLine> m_vMovingLines;
	CBaseEntity* m_pBar {};
	CBaseEntity* m_pObjective {};
	int64_t m_Mask {};

	void SetupInternal(CGS* pGS, int Owner, int64_t Mask, vec2 Position, const vec2* pDestination,
		float Radius, bool ShowProgress, bool ShowCenter);

public:
	CWorldObjective() = default;
	CWorldObjective(const CWorldObjective&) = delete;
	CWorldObjective& operator=(const CWorldObjective&) = delete;
	~CWorldObjective() { Reset(); }

	void Setup(CGS* pGS, int Owner, int64_t Mask, vec2 Position, const vec2* pDestination, float Radius = 0.f);
	void SetupArea(CGS* pGS, int Owner, int64_t Mask, vec2 Position, float Radius);
	void Update(int64_t Mask, vec2 Position, float Progress);
	void Reset();
};

#endif
