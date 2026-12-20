#ifndef GAME_SERVER_CORE_SCENARIOS_ENTITIES_SCENARIO_DOOR_H
#define GAME_SERVER_CORE_SCENARIOS_ENTITIES_SCENARIO_DOOR_H

#include <game/server/entity.h>

/**
 * @brief A door created by a scenario step.
 *
 * One class for every scenario kind: the door belongs to the scenario that built it, so it
 * stops the players of that scenario (and the mobs that belong to it) and nobody else — a
 * player who runs his own single-player scenario in the same world walks through it, and a
 * scenario never has to wait for a stranger.
 *
 * The shape comes from the map, not from the blueprint: from the given position the door scans
 * up to the next wall and blocks the whole segment, exactly like the other doors of the game
 * (houses, dungeon entrance). A blueprint therefore only provides a position.
 *
 * Several doors may stand on one wall (the same step of two players whose scenarios are
 * independent). The collision map keeps a single number per tile, so the tiles are named after
 * the wall, not after the entity: every door of that wall writes the same number and only the
 * doors that belong to a character put it into that character's hit set. A removed door hands
 * the tiles over to the door that still stands.
 */
class CEntityScenarioDoor final : public CEntity
{
	int64_t m_ClientMask {};

	//! The number of the wall in the collision map: one number for every door of that wall.
	int WallNumber() const;
	//! Writes the wall into the collision map with WallNumber().
	void BuildCollision() const;
	//! The door of another scenario in the same tile column, if one still stands.
	CEntityScenarioDoor* FindDoorOnSameColumn();
	//! True when this door stops the player: a participant, or a mob of the scenario.
	static bool Blocks(const CPlayer* pPlayer, int64_t ClientMask);

public:
	CEntityScenarioDoor(CGameWorld* pGameWorld, vec2 Pos, int64_t ClientMask);
	~CEntityScenarioDoor() override;

	//! Participants changed (a player joined or left): the door follows the new mask.
	void SetClientMask(int64_t ClientMask) { m_ClientMask = ClientMask; }

	//! Keeps the characters of the scenario from passing the door.
	void Tick() override;
	//! Sends the door laser to the clients of the scenario; the others do not see the door.
	void Snap(int SnappingClient) override;
};

#endif
