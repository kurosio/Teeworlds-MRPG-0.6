#ifndef GAME_SERVER_CORE_SCENARIOS_ENTITIES_SCENARIO_DOOR_H
#define GAME_SERVER_CORE_SCENARIOS_ENTITIES_SCENARIO_DOOR_H

#include <game/server/core/entities/logic/base_door.h>

/**
 * @brief A door created by a scenario step.
 *
 * One class for every scenario kind: the door belongs to the scenario that built it, so it stops
 * the players of that scenario (and the mobs that belong to it) and nobody else — a player who
 * runs his own single-player scenario in the same world walks through it, and a scenario never has
 * to wait for a stranger. Only the participants see the laser.
 *
 * The wall itself (segment, collision tiles, per-character marking) is the common door logic of
 * `CBaseDoor`; a blueprint only provides a position.
 */
class CEntityScenarioDoor final : public CBaseDoor
{
	int64_t m_ClientMask {};

	//! Participants of the scenario, plus the mobs: they live in the scenario, not in the world.
	bool Blocks(const CCharacter* pChar) const override;
	bool IsVisibleFor(int SnappingClient) const override;

public:
	CEntityScenarioDoor(CGameWorld* pGameWorld, vec2 Pos, int64_t ClientMask);

	//! Participants changed (a player joined or left): the door follows the new mask.
	void SetClientMask(int64_t ClientMask) { m_ClientMask = ClientMask; }
};

#endif
