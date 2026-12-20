#include "scenario_door.h"

#include <game/server/gamecontext.h>
#include <game/server/player.h>
#include <game/server/playerbot.h>

CEntityScenarioDoor::CEntityScenarioDoor(CGameWorld* pGameWorld, vec2 Pos, int64_t ClientMask)
	: CBaseDoor(pGameWorld, CGameWorld::ENTTYPE_DEFAULT_DOOR, Pos, 64), m_ClientMask(ClientMask)
{
}

bool CEntityScenarioDoor::Blocks(const CCharacter* pChar) const
{
	const CPlayer* pPlayer = pChar->GetPlayer();
	if(!pPlayer)
		return false;

	// A mob is a creature of the scenario that spawned it: it must not leave the arena through a
	// closed door, otherwise an objective waits for a kill that is impossible.
	if(pPlayer->IsBot() && static_cast<const CPlayerBot*>(pPlayer)->GetBotType() == TYPE_BOT_MOB)
		return true;

	// Everybody else has to be a participant of the scenario that built this door. A player of
	// another scenario — the second player in a single-player scenario on the same map — walks
	// through: single-player scenarios are independent, nobody waits for a stranger.
	return CmaskIsSet(m_ClientMask, pPlayer->GetCID());
}

bool CEntityScenarioDoor::IsVisibleFor(int SnappingClient) const
{
	// SnappingClient -1 is the "not tied to a client" snapshot (see CEntity::NetworkClipped)
	return SnappingClient < 0 || CmaskIsSet(m_ClientMask, SnappingClient);
}
