#include "scenario_door.h"

#include <game/server/gamecontext.h>

namespace
{
	//! Doors always grow upwards to the next wall, like every door of the game.
	const vec2 DOOR_SCAN_DIRECTION { 0.f, -1.f };

	//! Snap ids are 16-bit and TEAM_ALL/TEAM_SPECTATORS are -1/-2, so the walls of the scenarios
	//! live in their own negative range: one number per wall instead of one per door.
	constexpr int WALL_NUMBER_BASE = -1000;

	//! The collision map stores a door per tile, not per pixel.
	int TileCoordinate(float Value) { return round_to_int(Value) / 32; }
}

CEntityScenarioDoor::CEntityScenarioDoor(CGameWorld* pGameWorld, vec2 Pos, int64_t ClientMask)
	: CEntity(pGameWorld, CGameWorld::ENTTYPE_DEFAULT_DOOR, Pos, 64), m_ClientMask(ClientMask)
{
	GS()->Collision()->FillLengthWall(DOOR_SCAN_DIRECTION, &m_Pos, &m_PosTo);
	BuildCollision();

	GameWorld()->InsertEntity(this);
}

int CEntityScenarioDoor::WallNumber() const
{
	// The segment ends on the wall it grows to, so that tile names the wall; the collision rect of
	// a door is a single tile column, so the index of the end tile is unique per wall.
	return WALL_NUMBER_BASE - GS()->Collision()->GetPureMapIndex(m_PosTo);
}

void CEntityScenarioDoor::BuildCollision() const
{
	// The number belongs to the wall, not to the entity: every door of this wall writes the same
	// number, so two doors of independent scenarios never overwrite each other. Who is stopped by
	// the wall is decided per character in Tick(), through the hit set of the character.
	GS()->Collision()->SetDoorFromToCollisionAt(m_Pos, m_PosTo, TILE_STOPA, 0, WallNumber());
}

CEntityScenarioDoor::~CEntityScenarioDoor()
{
	// The collision tiles outlive entities, so a removed door has to clear its own tiles.
	// Otherwise the map keeps a door that nobody owns any more.
	auto* pGS = GS();
	if(!pGS || !pGS->Collision())
		return;

	pGS->Collision()->ClearDoorFromToCollisionAt(m_Pos, m_PosTo, WallNumber());

	// The tiles of a wall are shared by every door that stands on it, so removing one door has to
	// give the wall back to a door of another scenario that still stands there — otherwise the
	// last removed door would open the wall for everybody. Rebuilding is idempotent.
	if(auto* pTwin = FindDoorOnSameColumn())
		pTwin->BuildCollision();
}

CEntityScenarioDoor* CEntityScenarioDoor::FindDoorOnSameColumn()
{
	// a door is a vertical segment, so it writes its tiles in exactly one column of the collision
	// map: a door of the same column may share them (a deeper wall than the scan reaches keeps
	// the two doors of one column apart by their end tile, but not by their tiles)
	const int Column = TileCoordinate(m_Pos.x);
	for(auto* pEntity = GameWorld()->FindFirst(CGameWorld::ENTTYPE_DEFAULT_DOOR); pEntity; pEntity = pEntity->TypeNext())
	{
		if(pEntity == this || pEntity->IsMarkedForDestroy())
			continue;

		auto* pDoor = dynamic_cast<CEntityScenarioDoor*>(pEntity);
		if(pDoor && TileCoordinate(pDoor->m_Pos.x) == Column)
			return pDoor;
	}

	return nullptr;
}

bool CEntityScenarioDoor::Blocks(const CPlayer* pPlayer, int64_t ClientMask)
{
	if(!pPlayer)
		return false;

	// A mob is a creature of the scenario that spawned it: it must not leave the arena through a
	// closed door, otherwise an objective waits for a kill that is impossible.
	if(pPlayer->IsBot() && static_cast<const CPlayerBot*>(pPlayer)->GetBotType() == TYPE_BOT_MOB)
		return true;

	// Everybody else has to be a participant of the scenario that built this door. A player of
	// another scenario — the second player in a single-player scenario on the same map — walks
	// through: single-player scenarios are independent, nobody waits for a stranger.
	return CmaskIsSet(ClientMask, pPlayer->GetCID());
}

void CEntityScenarioDoor::Tick()
{
	// A drawn door is a solid door: if nothing owns its tiles any more (a stale number, another
	// door of the world that cleared them), the wall is written again. The handover in the
	// destructor already keeps a shared wall alive; this is the cheap guard that a door can never
	// stay visible and open at the same time.
	CDoorTile Tile {};
	GS()->Collision()->GetDoorTile(GS()->Collision()->GetPureMapIndex(m_Pos), &Tile);
	if(!Tile.m_Index)
		BuildCollision();

	const int Number = WallNumber();
	for(auto* pChar = (CCharacter*)GameWorld()->FindFirst(CGameWorld::ENTTYPE_CHARACTER); pChar; pChar = (CCharacter*)pChar->TypeNext())
	{
		if(!Blocks(pChar->GetPlayer(), m_ClientMask))
			continue;

		if(is_within_distance_to_segment_sq(DOOR_ACTIVATION_RADIUS_SQUARED, m_Pos, m_PosTo, pChar->GetPos()))
			pChar->SetDoorHit(Number);
	}
}

void CEntityScenarioDoor::Snap(int SnappingClient)
{
	// SnappingClient -1 is the "not tied to a client" snapshot (see CEntity::NetworkClipped)
	if(SnappingClient >= 0 && !CmaskIsSet(m_ClientMask, SnappingClient))
		return;

	if(NetworkClipped(SnappingClient))
		return;

	GS()->SnapLaser(SnappingClient, GetID(), m_Pos, m_PosTo, Server()->Tick(), LASERTYPE_DOOR);
}
