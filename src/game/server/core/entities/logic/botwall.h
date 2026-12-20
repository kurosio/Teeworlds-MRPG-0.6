/* (c) Magnus Auvinen. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at teeworlds.com.                */
#ifndef GAME_SERVER_ENTITIES_NPCWALL_H
#define GAME_SERVER_ENTITIES_NPCWALL_H

#include <game/server/core/entities/logic/base_door.h>

/**
 * @brief A wall that holds the creatures of the world, not the players.
 *
 * It stops the bot kinds named by its flags and lets everybody else pass.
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

	//! A bot of a stopped kind: the players and the guardian of a quest area pass.
	bool Blocks(const CCharacter* pChar) const override;
	//! Drawn only while the wall holds someone.
	bool DrawLaser() const override { return m_StoppedAnyone; }
};

#endif
