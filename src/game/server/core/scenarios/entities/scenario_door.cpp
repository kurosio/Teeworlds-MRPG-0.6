#include "scenario_door.h"

#include <game/server/gamecontext.h>

namespace
{
	//! Doors always grow downwards to the next wall, like every door of the game.
	const vec2 DOOR_SCAN_DIRECTION { 0.f, -1.f };
}

CEntityScenarioDoor::CEntityScenarioDoor(CGameWorld* pGameWorld, vec2 Pos)
	: CEntity(pGameWorld, CGameWorld::ENTTYPE_DEFAULT_DOOR, Pos, 64)
{
	GS()->Collision()->FillLengthWall(DOOR_SCAN_DIRECTION, &m_Pos, &m_PosTo);

	// the entity id doubles as the door number: a character touching this door is marked with
	// it, which makes exactly this door solid for that character (see CCollision::GetMoveRestrictions)
	GS()->Collision()->SetDoorFromToCollisionAt(m_Pos, m_PosTo, TILE_STOPA, 0, GetID());

	GameWorld()->InsertEntity(this);
}

CEntityScenarioDoor::~CEntityScenarioDoor()
{
	// The collision tiles outlive entities, so a removed door has to clear its own tiles.
	// Otherwise the map keeps a door that no entity owns any more (and a later door that
	// reuses this snap id would become solid at the old position as well).
	if(auto* pGS = GS(); pGS && pGS->Collision())
		pGS->Collision()->ClearDoorFromToCollisionAt(m_Pos, m_PosTo, GetID());
}

void CEntityScenarioDoor::Tick()
{
	// A door is a wall for everyone: the same rule the doors of houses and of the dungeon
	// entrance use. A client mask here would leave a hole for every character outside it — a
	// mob that wanders through a closed dungeon door, a second player on a tutorial gate.
	for(auto* pChar = (CCharacter*)GameWorld()->FindFirst(CGameWorld::ENTTYPE_CHARACTER); pChar; pChar = (CCharacter*)pChar->TypeNext())
	{
		if(is_within_distance_to_segment_sq(DOOR_ACTIVATION_RADIUS_SQUARED, m_Pos, m_PosTo, pChar->GetPos()))
			pChar->SetDoorHit(GetID());
	}
}

void CEntityScenarioDoor::Snap(int SnappingClient)
{
	if(NetworkClipped(SnappingClient))
		return;

	GS()->SnapLaser(SnappingClient, GetID(), m_Pos, m_PosTo, Server()->Tick(), LASERTYPE_DOOR);
}
