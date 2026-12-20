/* (c) Magnus Auvinen. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at teeworlds.com.                */
#ifndef GAME_SERVER_ENTITIES_NPCWALL_H
#define GAME_SERVER_ENTITIES_NPCWALL_H

#include <game/server/core/entities/logic/base_door.h>

/**
 * @brief A wall that holds the creatures of the world, not the players.
 *
 * A bot wall is a door whose key belongs to a kind of bot: it stops the kinds named by its flags
 * (`WALLLINEFLAG_MOB_BOT`, ...) and lets the players pass. The wall itself is the common door logic
 * of `CBaseDoor`.
 */
class CBotWall : public CBaseDoor
{
public:
	enum Flags
	{
		WALLLINEFLAG_NPC_BOT = 1 << 0,
		WALLLINEFLAG_QUEST_BOT = 1 << 1,
		WALLLINEFLAG_MOB_BOT = 1 << 2,

		WALLLINEFLAG_FRIENDLY_BOT = WALLLINEFLAG_NPC_BOT | WALLLINEFLAG_QUEST_BOT,
		WALLLINEFLAG_AGGRESSED_BOT = WALLLINEFLAG_MOB_BOT
	};

	CBotWall(CGameWorld* pGameWorld, vec2 Pos, vec2 Direction, int Flag);

private:
	int m_Flags {};

	//! A bot of a stopped kind; the players and the guardian of a quest area pass.
	bool Blocks(const CCharacter* pChar) const override;
	//! The laser is drawn while the wall holds a bot (it is invisible for a player-only scene).
	bool DrawLaser() const override { return m_StoppedAnyone; }
};

#endif
