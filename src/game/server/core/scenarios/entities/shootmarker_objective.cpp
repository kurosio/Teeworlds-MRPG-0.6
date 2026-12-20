#include "shootmarker_objective.h"

#include <game/server/gamecontext.h>
#include <game/server/entities/projectile.h>
#include <game/server/core/entities/group/entitiy_group.h>

namespace
{
	constexpr int MARKER_HIT_RADIUS = 48;
	constexpr int MARKER_EXPLOSION_PARTICLES = 6;
	constexpr float MARKER_EXPLOSION_RADIUS = 64.f;

	/**
	 * @brief One tick of a marker entity: explodes when its health is gone, otherwise
	 * absorbs projectiles of the scenario participants.
	 */
	void TickMarker(CBaseEntity* pBase)
	{
		const auto groupPtr = pBase->GetGroup();
		if(!groupPtr)
		{
			pBase->MarkForDestroy();
			return;
		}

		int& Health = groupPtr->GetRefConfig("health", 0);
		if(Health <= 0)
		{
			pBase->GS()->CreateCircleExplosion(MARKER_EXPLOSION_PARTICLES, MARKER_EXPLOSION_RADIUS, pBase->GetPos(), -1, WEAPON_WORLD, 0);
			pBase->MarkForDestroy();
			return;
		}

		for(auto* pProj = (CProjectile*)pBase->GameWorld()->FindFirst(CGameWorld::ENTTYPE_PROJECTILE); pProj; pProj = (CProjectile*)pProj->TypeNext())
		{
			if(!CmaskIsSet(pBase->GetMask(), pProj->GetOwnerCID()))
				continue;

			if(distance(pBase->GetPos(), pProj->GetCurrentPos()) >= MARKER_HIT_RADIUS)
				continue;

			--Health;
			pBase->GS()->CreateDamage(pBase->GetPos(), pBase->GetClientID(), 1, random_angle(), pBase->GetMask());
			pProj->MarkForDestroy();
		}
	}
}

void CShootmarkerObjective::Setup(CGS* pGS, const std::vector<Marker>& vMarkers, int OwnerID, int64_t Mask)
{
	Reset();

	m_pGS = pGS;
	if(!m_pGS)
		return;

	m_Mask = Mask;
	for(const auto& Marker : vMarkers)
	{
		if(Marker.m_Health <= 0)
			continue;

		auto groupPtr = CEntityGroup::NewGroup(&m_pGS->m_World, CGameWorld::ENTTYPE_ACTION, OwnerID);
		if(!groupPtr)
			continue;

		groupPtr->SetConfig("health", Marker.m_Health);

		const auto pEntity = groupPtr->CreatePickup(Marker.m_Pos);
		if(!pEntity)
			continue;

		pEntity->SetMask(m_Mask);
		pEntity->RegisterEvent(CBaseEntity::EventTick, TickMarker);

		m_vGroups.emplace_back(groupPtr);
		++m_Total;
	}
}

void CShootmarkerObjective::SetMask(int64_t Mask)
{
	if(m_Mask == Mask)
		return;

	m_Mask = Mask;
	for(const auto& weakGroup : m_vGroups)
	{
		if(const auto groupPtr = weakGroup.lock())
		{
			groupPtr->ForEachEntity([Mask](CBaseEntity* pEntity)
			{
				pEntity->SetMask(Mask);
			});
		}
	}
}

void CShootmarkerObjective::Reset()
{
	for(const auto& weakGroup : m_vGroups)
	{
		if(const auto groupPtr = weakGroup.lock())
		{
			groupPtr->ForEachEntity([](CBaseEntity* pEntity)
			{
				pEntity->MarkForDestroy();
			});
		}
	}

	m_vGroups.clear();
	m_Total = 0;
}

int CShootmarkerObjective::GetRemaining() const
{
	return static_cast<int>(std::count_if(m_vGroups.begin(), m_vGroups.end(), [](const std::weak_ptr<CEntityGroup>& weakGroup)
	{
		return !weakGroup.expired();
	}));
}
