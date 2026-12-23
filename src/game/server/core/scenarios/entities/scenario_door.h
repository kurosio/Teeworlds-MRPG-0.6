#ifndef GAME_SERVER_CORE_SCENARIOS_ENTITIES_SCENARIO_DOOR_H
#define GAME_SERVER_CORE_SCENARIOS_ENTITIES_SCENARIO_DOOR_H

#include <game/server/core/entities/logic/base_door.h>

/**
 * @brief The door of a scenario step: it holds the participants of the scenario and its mobs.
 *
 * A player of another scenario — the second player in a single-player scenario on the same map —
 * walks through, so single-player scenarios stay independent. Only the participants see the laser.
 */
class CEntityScenarioDoor final : public CBaseDoor
{
	int64_t m_ClientMask {};

	//! Participants of the scenario, plus its mobs.
	bool Blocks(const CCharacter* pChar) const override;
	bool IsVisibleFor(int SnappingClient) const override;

public:
	CEntityScenarioDoor(CGameWorld* pGameWorld, vec2 Pos, int64_t ClientMask);

	//! The participants changed: the door follows the new mask.
	void SetClientMask(int64_t ClientMask) { m_ClientMask = ClientMask; }
};

#endif
