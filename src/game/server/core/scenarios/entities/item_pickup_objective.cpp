#include "item_pickup_objective.h"

#include <game/server/gamecontext.h>
#include <game/server/player.h>
#include <game/server/core/entities/items/drop_items.h>

bool CItemPickupObjective::Setup(CGS* pGS, vec2 Pos, const CItem& Item, const std::vector<CPlayer*>& vpPlayers)
{
	Reset();

	m_pGS = pGS;
	m_Collected = 0;
	if(!m_pGS || !Item.IsValid() || vpPlayers.empty())
		return false;

	const bool Stackable = Item.Info()->IsStackable();
	for(auto* pPlayer : vpPlayers)
	{
		if(!pPlayer)
			continue;

		// an unique item the participant already owns is not a task for him
		if(!Stackable && pPlayer->GetItem(Item)->HasItem())
			continue;

		// the drop lies on the ground, the force is only used for thrown items
		constexpr float Angle = 0.f;
		if(auto* pEntity = new CEntityDropItem(&m_pGS->m_World, Pos, vec2 {}, Angle, Item, pPlayer->GetCID()))
		{
			// the objective item of one player must not show up in the world of the others
			pEntity->SetPersonal();
			m_vDrops.push_back({ pPlayer->GetCID(), pEntity });
		}
	}

	return !m_vDrops.empty();
}

void CItemPickupObjective::RefreshLifetime(int Ticks)
{
	PruneCollected();

	for(auto& Drop : m_vDrops)
		Drop.m_pEntity->SetLifetime(Ticks);
}

void CItemPickupObjective::Reset()
{
	for(const auto& Drop : m_vDrops)
	{
		if(m_pGS && Drop.m_pEntity && m_pGS->m_World.ExistEntity(Drop.m_pEntity))
			Drop.m_pEntity->MarkForDestroy();
	}

	m_vDrops.clear();
	m_Collected = 0;
}

bool CItemPickupObjective::IsCompleted()
{
	PruneCollected();
	return m_vDrops.empty();
}

void CItemPickupObjective::PruneCollected()
{
	if(!m_pGS)
	{
		m_vDrops.clear();
		return;
	}

	std::erase_if(m_vDrops, [this](const Drop& Drop)
	{
		const bool Collected = !Drop.m_pEntity || !m_pGS->m_World.ExistEntity(Drop.m_pEntity);
		if(Collected)
			++m_Collected;
		return Collected;
	});
}
