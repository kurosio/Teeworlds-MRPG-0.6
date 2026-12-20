#ifndef GAME_SERVER_CORE_SCENARIOS_ENTITIES_SCENARIO_DOOR_H
#define GAME_SERVER_CORE_SCENARIOS_ENTITIES_SCENARIO_DOOR_H

#include <game/server/entity.h>

/**
 * @brief A door created by a scenario step.
 *
 * One class for every scenario kind, and one physical meaning: the door is part of the world,
 * like the doors of houses and of the dungeon entrance. It is solid for every character that
 * stands next to it — the participants, a player who walks past, a mob — and visible to every
 * client. Scoping the barrier to a client mask is what used to let a mob or a second player
 * walk through a door that existed for somebody else.
 *
 * The shape comes from the map, not from the blueprint: from the given position the door scans
 * down to the next wall and blocks the whole segment, exactly like the other doors of the game
 * (houses, dungeon entrance). A blueprint therefore only provides a position.
 *
 * Two scenarios may build a door on the same wall (the same step of two players on one map).
 * They are one wall: the collision map keeps a single door number per tile column, so such doors
 * share their tiles and a removed door hands the wall over to the one that still stands.
 */
class CEntityScenarioDoor final : public CEntity
{
	//! Puts the wall into the collision map; the entity id is the door number of its tiles.
	void BuildCollision();
	//! The door of another scenario in the same column, if one still stands.
	CEntityScenarioDoor* FindDoorOnSameColumn();

public:
	CEntityScenarioDoor(CGameWorld* pGameWorld, vec2 Pos);
	~CEntityScenarioDoor() override;

	//! Keeps every character that stands on the door segment from passing it.
	void Tick() override;
	//! Sends the door laser to the client; every client sees the same door.
	void Snap(int SnappingClient) override;
};

#endif
