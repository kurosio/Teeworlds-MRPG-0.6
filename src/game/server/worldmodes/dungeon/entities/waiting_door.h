#ifndef GAME_SERVER_WORLDMODES_DUNGEON_ENTITIES_WAITING_DOOR_H
#define GAME_SERVER_WORLDMODES_DUNGEON_ENTITIES_WAITING_DOOR_H

#include <game/server/core/entities/logic/base_door.h>

/**
 * @brief The door that keeps the players inside the dungeon waiting room.
 *
 * It stops everybody until the dungeon opens it.
 */
class CEntityDungeonWaitingDoor : public CBaseDoor
{
	bool m_Closed { true };

	bool Blocks(const CCharacter* pChar) const override;
	bool DrawLaser() const override { return m_Closed; }

public:
	CEntityDungeonWaitingDoor(CGameWorld* pGameWorld, vec2 Pos);

	void Open() { m_Closed = false; }
	void Close() { m_Closed = true; }
};

#endif
