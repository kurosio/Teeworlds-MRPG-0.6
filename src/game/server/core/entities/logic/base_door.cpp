/* (c) Magnus Auvinen. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at teeworlds.com.                */
#include "base_door.h"

#include <game/server/entities/character.h>
#include <game/server/gamecontext.h>

#include <map>

namespace
{
	//! Snap ids are 16-bit and TEAM_ALL/TEAM_SPECTATORS are -1/-2: the walls live in their own
	//! negative range.
	constexpr int WALL_NUMBER_BASE = -1000;

	//! Doors that stand on one wall, and the deepest start among their segments: all segments end
	//! on the same wall, so their union is "deepest start .. wall".
	struct SWall
	{
		int m_RefCount {};
		vec2 m_DeepestPos {};
	};

	std::map<std::pair<int, int>, SWall> s_Walls;
}

CBaseDoor::CBaseDoor(CGameWorld* pGameWorld, int EnttypeID, vec2 Pos, int Radius, vec2 Direction, bool OffsetStartline)
	: CEntity(pGameWorld, EnttypeID, Pos, Radius)
{
	GS()->Collision()->FillLengthWall(Direction, &m_Pos, &m_PosTo, 32, true, OffsetStartline);
	m_WallNumber = WALL_NUMBER_BASE - GS()->Collision()->GetPureMapIndex(m_PosTo);
	BuildWall();

	SWall& Wall = s_Walls[{GS()->GetWorldID(), m_WallNumber}];
	if(!Wall.m_RefCount || distance(Wall.m_DeepestPos, m_PosTo) < distance(m_Pos, m_PosTo))
		Wall.m_DeepestPos = m_Pos;
	++Wall.m_RefCount;

	GameWorld()->InsertEntity(this);
}

void CBaseDoor::BuildWall() const
{
	// The number belongs to the wall: every door of this wall writes the same one, and who is
	// stopped is decided per character in Tick().
	GS()->Collision()->SetDoorFromToCollisionAt(m_Pos, m_PosTo, TILE_STOPA, 0, m_WallNumber);
}

CBaseDoor::~CBaseDoor()
{
	auto* pGS = GS();
	if(!pGS || !pGS->Collision())
		return;

	// The tiles outlive entities: the last door of a wall takes it out of the map.
	const auto It = s_Walls.find({pGS->GetWorldID(), m_WallNumber});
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
	// A drawn door is solid: restore the wall if its tiles are gone. A tile of another wall is
	// not taken back, two walls may cross in one tile.
	CDoorTile Tile {};
	GS()->Collision()->GetDoorTile(GS()->Collision()->GetPureMapIndex(m_Pos), &Tile);
	if(!Tile.m_Index)
		BuildWall();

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
