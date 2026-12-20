/* (c) Magnus Auvinen. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at teeworlds.com.                */
#ifndef GAME_SERVER_CORE_ENTITIES_LOGIC_BASE_DOOR_H
#define GAME_SERVER_CORE_ENTITIES_LOGIC_BASE_DOOR_H

#include <game/server/entity.h>

class CCharacter;

/**
 * @brief The wall of a door and the rule that decides which characters it stops.
 *
 * Follows the door of Teeworlds 0.7 and DDNet (`CDoor`): a door tile carries a *number*, and
 * whether that number holds a character is decided per character (`CCharacter::m_vDoorHitSet`,
 * read by `CCollision::GetMoveRestrictions`), not per tile. The number names the wall and not the
 * entity, so several doors share one wall without overwriting each other, and the last door of a
 * wall removes its tiles.
 *
 * A subclass answers `Blocks()` and overrides the rest only if it needs to.
 */
class CBaseDoor : public CEntity
{
	//! The number of the wall in the collision map, shared by every door of that wall.
	int m_WallNumber {};

	//! Whether the door stops this character right now.
	virtual bool Blocks(const CCharacter* pChar) const = 0;
	//! An open or exhausted door draws nothing.
	virtual bool DrawLaser() const { return true; }
	//! A door of one scenario is invisible for the other clients.
	virtual bool IsVisibleFor(int SnappingClient) const;
	//! Called for every character the door stops, right after it is marked.
	virtual void OnStopped(CCharacter* pChar) const { (void)pChar; }

	void BuildWall() const;

protected:
	//! Set by Tick(): the door stopped someone during this tick.
	bool m_StoppedAnyone {};

	/**
	 * @param Direction grows the wall to the first wall of the map.
	 * @param OffsetStartline starts the tiles one tile behind Pos, like `FillLengthWall` does;
	 *        the house doors pass false to keep their exact geometry.
	 */
	CBaseDoor(CGameWorld* pGameWorld, int EnttypeID, vec2 Pos, int Radius = 0,
		vec2 Direction = vec2(0.f, -1.f), bool OffsetStartline = true);

public:
	~CBaseDoor() override;

	//! Keeps the wall in the collision map and marks every character the door stops.
	void Tick() override;
	void Snap(int SnappingClient) override;
};

#endif
