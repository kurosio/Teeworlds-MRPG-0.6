#include "waiting_door.h"

#include <game/server/entities/character.h>

CEntityDungeonWaitingDoor::CEntityDungeonWaitingDoor(CGameWorld* pGameWorld, vec2 Pos)
	: CBaseDoor(pGameWorld, CGameWorld::ENTTYPE_DUNGEON_DOOR, Pos)
{
}

bool CEntityDungeonWaitingDoor::Blocks(const CCharacter* pChar) const
{
	(void)pChar;
	return m_Closed;
}
