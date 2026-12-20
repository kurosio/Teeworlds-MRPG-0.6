/* (c) Magnus Auvinen. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at teeworlds.com.                */
#include "botwall.h"

#include <game/server/entities/character.h>
#include <game/server/gamecontext.h>
#include <game/server/player.h>
#include <game/server/playerbot.h>

CBotWall::CBotWall(CGameWorld* pGameWorld, vec2 Pos, vec2 Direction, int Flags)
	: CBaseDoor(pGameWorld, CGameWorld::ENTTYPE_BOT_DOOR, Pos, 64, Direction), m_Flags(Flags)
{
}

bool CBotWall::Blocks(const CCharacter* pChar) const
{
	auto* pPlayer = pChar->GetPlayer();
	if(!pPlayer || !pPlayer->IsBot())
		return false;

	switch(static_cast<CPlayerBot*>(pPlayer)->GetBotType())
	{
		case TYPE_BOT_MOB:
			return (m_Flags & WALLLINEFLAG_MOB_BOT) != 0;

		case TYPE_BOT_NPC:
			// the guardian of a quest area is not a mob of the world: it may leave the wall
			return (m_Flags & WALLLINEFLAG_NPC_BOT) != 0 &&
				NpcBotInfo::ms_aNpcBot[static_cast<CPlayerBot*>(pPlayer)->GetBotMobID()].m_Function != FUNCTION_NPC_GUARDIAN;

		case TYPE_BOT_QUEST:
			return (m_Flags & WALLLINEFLAG_QUEST_BOT) != 0;

		default:
			return false;
	}
}
