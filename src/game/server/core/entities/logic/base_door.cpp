/* (c) Magnus Auvinen. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at teeworlds.com.                */
#include "base_door.h"

#include <game/server/entities/character.h>
#include <game/server/gamecontext.h>

#include <map>

namespace
{
	//! Snap ids are 16-bit and TEAM_ALL/TEAM_SPECTATORS are -1/-2, so the walls of the game live in
	//! their own negative range: one number per wall instead of one number per door entity.
	constexpr int WALL_NUMBER_BASE = -1000;

	//! State of one wall: how many doors stand on it, and how deep its tiles reach.
	struct SWall
	{
		int m_RefCount {};
		//! Start of the deepest door of the wall: the tiles of all doors end on the same wall, so
		//! the union of the segments is "deepest start .. wall".
		vec2 m_DeepestPos {};
	};

	//! The walls that currently hold tiles, keyed by their number.
	std::map<int, SWall> s_Walls;
}

CBaseDoor::CBaseDoor(CGameWorld* pGameWorld, int EnttypeID, vec2 Pos, int Radius, vec2 Direction, bool OffsetStartline)
	: CEntity(pGameWorld, EnttypeID, Pos, Radius)
{
	GS()->Collision()->FillLengthWall(Direction, &m_Pos, &m_PosTo, 32, true, OffsetStartline);
	m_WallNumber = WALL_NUMBER_BASE - GS()->Collision()->GetPureMapIndex(m_PosTo);
	BuildWall();

	SWall& Wall = s_Walls[m_WallNumber];
	if(!Wall.m_RefCount || distance(Wall.m_DeepestPos, m_PosTo) < distance(m_Pos, m_PosTo))
		Wall.m_DeepestPos = m_Pos;
	++Wall.m_RefCount;

	GameWorld()->InsertEntity(this);
}

void CBaseDoor::BuildWall() const
{
	// The number belongs to the wall, not to the entity: every door of this wall writes the same
	// one, so two doors never overwrite each other's tiles. Who is stopped by the wall is decided
	// per character in Tick(), through the hit set of the character.
	GS()->Collision()->SetDoorFromToCollisionAt(m_Pos, m_PosTo, TILE_STOPA, 0, m_WallNumber);
}

CBaseDoor::~CBaseDoor()
{
	auto* pGS = GS();
	if(!pGS || !pGS->Collision())
		return;

	// The tiles outlive entities, so the last door of a wall takes it out of the map. A door that
	// still stands on the same wall wrote the very same number, so the tiles stay untouched.
	const auto It = s_Walls.find(m_WallNumber);
	if(It == s_Walls.end() || --It->second.m_RefCount > 0)
		return;

	const vec2 DeepestPos = It->second.m_DeepestPos;
	s_Walls.erase(It);
	pGS->Collision()->ClearDoorFromToCollisionAt(DeepestPos, m_PosTo, m_WallNumber);
}

bool CBaseDoor::IsVisibleFor(int SnappingClient) const
{
	(void)SnappingClient;
	return true;
}

void CBaseDoor::Tick()
{
	// A drawn door is a solid door: if the tiles of the wall are gone, the wall is written again.
	// The check is a single tile lookup per door and tick. A tile that belongs to another wall is
	// not taken back: that wall is somebody else's (two different walls may cross in one tile).
	CDoorTile Tile {};
	GS()->Collision()->GetDoorTile(GS()->Collision()->GetPureMapIndex(m_Pos), &Tile);
	if(!Tile.m_Index)
		BuildWall();

	// One loop for every door of the game: the only difference between them is `Blocks()`.
	m_StoppedAnyone = false;
	for(auto* pChar = (CCharacter*)GameWorld()->FindFirst(CGameWorld::ENTTYPE_CHARACTER); pChar; pChar = (CCharacter*)pChar->TypeNext())
	{
		if(!Blocks(pChar))
			continue;

		if(!is_within_distance_to_segment_sq(DOOR_ACTIVATION_RADIUS_SQUARED, m_Pos, m_PosTo, pChar->GetPos()))
			continue;

		pChar->SetDoorHit(m_WallNumber);
		m_StoppedAnyone = true;
		OnStopped(pChar);
	}
}

void CBaseDoor::Snap(int SnappingClient)
{
	if(!DrawLaser() || !IsVisibleFor(SnappingClient))
		return;

	if(NetworkClipped(SnappingClient) && NetworkClipped(SnappingClient, m_PosTo))
		return;

	GS()->SnapLaser(SnappingClient, GetID(), m_Pos, m_PosTo, Server()->Tick() - 2, LASERTYPE_DOOR);
}
