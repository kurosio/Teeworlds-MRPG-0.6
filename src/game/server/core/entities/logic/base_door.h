/* (c) Magnus Auvinen. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at teeworlds.com.                */
#ifndef GAME_SERVER_CORE_ENTITIES_LOGIC_BASE_DOOR_H
#define GAME_SERVER_CORE_ENTITIES_LOGIC_BASE_DOOR_H

#include <game/server/entity.h>

class CCharacter;

/**
 * @brief One wall of the game: the segment of door tiles a door writes, plus the rule that
 *        decides which characters it stops.
 *
 * The mechanics follow the door of Teeworlds 0.7 and DDNet (`CDoor`): a door tile carries a
 * *number*, and whether that number stops a character is decided per character —
 * `CCharacter::m_vDoorHitSet` is filled by the door and read by `CCollision::GetMoveRestrictions`
 * — and not per tile. Three properties come from that, and they are the reason every blocking
 * door of the game derives from here:
 *
 *  - the number names the **wall**, not the entity, so several doors may stand on one wall (the
 *    same gate of two independent single-player scenarios) without overwriting each other;
 *  - each door marks only the characters it stops, so one loop serves a personal door (a scenario,
 *    a house key), a group door (a dungeon) and a bot-only wall (`CBotWall`);
 *  - the last door of a wall removes its tiles, and the wall of a door that still stands is left
 *    alone, so the map never keeps a phantom door and never loses a wall it still needs.
 *
 * A subclass only answers `Blocks()`, and optionally `DrawLaser()` (an open door draws nothing)
 * and `IsVisibleFor()` (a personal door is invisible for the other clients).
 */
class CBaseDoor : public CEntity
{
	//! The number of the wall in the collision map; the same for every door of that wall.
	int m_WallNumber {};

	//! The question every door answers: does it stop this character right now?
	virtual bool Blocks(const CCharacter* pChar) const = 0;
	//! Whether the laser is drawn right now: an open or exhausted door draws nothing.
	virtual bool DrawLaser() const { return true; }
	//! Whether the client sees the laser: a door of one scenario is invisible for the others.
	virtual bool IsVisibleFor(int SnappingClient) const;
	//! Called for every character the door stops, right after the character is marked.
	virtual void OnStopped(CCharacter* pChar) const { (void)pChar; }

	//! Writes the wall into the collision map with the number of the wall.
	void BuildWall() const;

protected:
	//! Set by Tick(): the door stopped at least one character during this tick.
	bool m_StoppedAnyone {};

	/**
	 * @brief Builds the wall from Pos and registers this door as one of its owners.
	 * @param Direction grow direction of the segment; it ends on the first wall of the map.
	 * @param OffsetStartline start the tiles one tile behind Pos, like `FillLengthWall` does by
	 *        default; the house doors pass false to keep their exact geometry.
	 */
	CBaseDoor(CGameWorld* pGameWorld, int EnttypeID, vec2 Pos, int Radius = 0,
		vec2 Direction = vec2(0.f, -1.f), bool OffsetStartline = true);

public:
	~CBaseDoor() override;

	//! Keeps the wall in the collision map and marks every character the door stops.
	void Tick() override;
	//! Draws the door laser for the clients that may see it.
	void Snap(int SnappingClient) override;
};

#endif
