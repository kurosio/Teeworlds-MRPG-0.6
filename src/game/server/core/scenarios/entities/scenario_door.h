#ifndef GAME_SERVER_CORE_SCENARIOS_ENTITIES_SCENARIO_DOOR_H
#define GAME_SERVER_CORE_SCENARIOS_ENTITIES_SCENARIO_DOOR_H

#include <game/server/entity.h>

/**
 * @brief A door created by a scenario step.
 *
 * One class for every scenario kind. The door is a solid barrier for the clients in its
 * client mask and invisible for everybody else, so a single-player scenario passes the mask
 * of its one player and a dungeon/world passes the mask of its participants — the door itself
 * does not know which kind of scenario it belongs to.
 *
 * The shape comes from the map, not from the blueprint: from the given position the door scans
 * down to the next wall and blocks the whole segment, exactly like the other doors of the game
 * (houses, dungeon entrance). A blueprint therefore only provides a position.
 */
class CEntityScenarioDoor final : public CEntity
{
	int64_t m_ClientMask {};

public:
	CEntityScenarioDoor(CGameWorld* pGameWorld, vec2 Pos, int64_t ClientMask);
	~CEntityScenarioDoor() override;

	//! Participants changed (a player joined or left): the door follows the new mask.
	void SetClientMask(int64_t ClientMask) { m_ClientMask = ClientMask; }
	int64_t GetClientMask() const { return m_ClientMask; }

	//! Stops the characters of the mask that stand on the door segment.
	void Tick() override;
	//! Sends the door laser to the clients of the mask only.
	void Snap(int SnappingClient) override;
};

#endif
