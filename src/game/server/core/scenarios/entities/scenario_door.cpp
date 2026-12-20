#include "scenario_door.h"

#include <game/server/gamecontext.h>

namespace
{
	//! Doors always grow downwards to the next wall, like every door of the game.
	const vec2 DOOR_SCAN_DIRECTION { 0.f, -1.f };

	//! The collision map stores a door per tile, not per pixel.
	int TileCoordinate(float Value) { return round_to_int(Value) / 32; }

	//! A door is a vertical segment, so it writes its tiles in one column of the collision map:
	//! two doors of the same column are one wall and share those tiles.
	bool IsSameColumn(const CEntity* pDoor, const CEntity* pOther)
	{
		return TileCoordinate(pDoor->GetPos().x) == TileCoordinate(pOther->GetPos().x);
	}
}

CEntityScenarioDoor::CEntityScenarioDoor(CGameWorld* pGameWorld, vec2 Pos)
	: CEntity(pGameWorld, CGameWorld::ENTTYPE_DEFAULT_DOOR, Pos, 64)
{
	GS()->Collision()->FillLengthWall(DOOR_SCAN_DIRECTION, &m_Pos, &m_PosTo);
	BuildCollision();

	GameWorld()->InsertEntity(this);
}

void CEntityScenarioDoor::BuildCollision()
{
	// the entity id doubles as the door number: a character touching this door is marked with
	// it, which makes exactly this door solid for that character (see CCollision::GetMoveRestrictions)
	GS()->Collision()->SetDoorFromToCollisionAt(m_Pos, m_PosTo, TILE_STOPA, 0, GetID());
}

CEntityScenarioDoor::~CEntityScenarioDoor()
{
	// The collision tiles outlive entities, so a removed door has to clear its own tiles.
	// Otherwise the map keeps a door that no entity owns any more (and a later door that
	// reuses this snap id would become solid at the old position as well).
	auto* pGS = GS();
	if(!pGS || !pGS->Collision())
		return;

	pGS->Collision()->ClearDoorFromToCollisionAt(m_Pos, m_PosTo, GetID());

	// A tile carries one door number, so a wall built by two scenarios belongs to the door that
	// wrote it last. Removing that door would open the wall for the door that still stands
	// there (two players on the same tutorial gate), so the survivor writes its number again.
	// Rebuilding is idempotent: a door of the same column that never touched these tiles costs
	// nothing here.
	if(auto* pTwin = FindDoorOnSameColumn())
		pTwin->BuildCollision();
}

CEntityScenarioDoor* CEntityScenarioDoor::FindDoorOnSameColumn()
{
	for(auto* pEntity = GameWorld()->FindFirst(CGameWorld::ENTTYPE_DEFAULT_DOOR); pEntity; pEntity = pEntity->TypeNext())
	{
		if(pEntity == this || pEntity->IsMarkedForDestroy())
			continue;

		auto* pDoor = dynamic_cast<CEntityScenarioDoor*>(pEntity);
		if(pDoor && IsSameColumn(this, pDoor))
			return pDoor;
	}

	return nullptr;
}

void CEntityScenarioDoor::Tick()
{
	// A drawn door is a solid door: if nothing owns its tiles any more (a stale number, another
	// door of the world that cleared them), the wall is written again. The handover in the
	// destructor already keeps a shared wall alive; this is the cheap guard that a door can
	// never stay visible and open at the same time.
	CDoorTile Tile {};
	GS()->Collision()->GetDoorTile(GS()->Collision()->GetPureMapIndex(m_Pos), &Tile);
	if(!Tile.m_Index)
		BuildCollision();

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
