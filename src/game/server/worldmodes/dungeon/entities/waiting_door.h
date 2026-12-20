#ifndef GAME_SERVER_WORLDMODES_DUNGEON_ENTITIES_WAITING_DOOR_H
#define GAME_SERVER_WORLDMODES_DUNGEON_ENTITIES_WAITING_DOOR_H

#include <game/server/core/entities/logic/base_door.h>

/**
 * @brief The door of the dungeon arena that keeps the players inside the waiting room.
 *
 * It stops everybody — the players of the dungeon and the creatures alike — until the dungeon
 * opens it. The wall, its tiles and the marking of the characters are the common door logic of
 * `CBaseDoor`.
 */
class CEntityDungeonWaitingDoor : public CBaseDoor
{
	bool m_Closed { true };

	//! A closed waiting room holds everyone; an open one holds nobody and draws no laser.
	bool Blocks(const CCharacter* pChar) const override;
	bool DrawLaser() const override { return m_Closed; }

public:
	CEntityDungeonWaitingDoor(CGameWorld* pGameWorld, vec2 Pos);

	void Open() { m_Closed = false; }
	void Close() { m_Closed = true; }
};

#endif
