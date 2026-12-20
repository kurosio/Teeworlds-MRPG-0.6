#include "shootmarker_objective.h"

#include <game/server/gamecontext.h>
#include <game/server/entities/projectile.h>
#include <game/server/core/entities/group/entitiy_group.h>

void CShootmarkerObjective::Progress::AddTarget(int Health)
{
	++m_Targets;
	m_RequiredHits += Health;
}

bool CShootmarkerObjective::Progress::Hit(int ClientID, int64_t Mask, int& Health)
{
	// Check the owner before constructing a bit mask. World projectiles have no player.
	if(Health <= 0 || ClientID < 0 || ClientID >= MAX_PLAYERS || !CmaskIsSet(Mask, ClientID))
		return false;

	++m_Hits;
	if(--Health == 0)
		++m_Destroyed;
	return true;
}

namespace
{
	constexpr int MARKER_HIT_RADIUS = 48;

	void TickMarker(CBaseEntity* pBase, CShootmarkerObjective::Progress& Progress, int& Health)
	{
		if(pBase->IsMarkedForDestroy() || Health <= 0)
			return;

		const auto Mask = pBase->GetMask();
		for(auto* pProj = static_cast<CProjectile*>(pBase->GameWorld()->FindFirst(CGameWorld::ENTTYPE_PROJECTILE));
			pProj; pProj = static_cast<CProjectile*>(pProj->TypeNext()))
		{
			if(pProj->IsMarkedForDestroy() || distance(pBase->GetPos(), pProj->GetCurrentPos()) >= MARKER_HIT_RADIUS)
				continue;
			if(!Progress.Hit(pProj->GetOwnerCID(), Mask, Health))
				continue;

			pProj->MarkForDestroy();
			pBase->GS()->CreateDamage(pBase->GetPos(), pProj->GetOwnerCID(), 1, random_angle(), Mask);
			if(Health == 0)
			{
				// Keep the destruction effect inside this scenario as well.
				pBase->GS()->CreateHammerHit(pBase->GetPos(), Mask);
				pBase->MarkForDestroy();
				break;
			}
		}
	}
}

void CShootmarkerObjective::Setup(CGS* pGS, const std::vector<Marker>& vMarkers, int OwnerID, int64_t Mask)
{
	Reset();

	if(!pGS)
		return;

	m_Mask = Mask;
	for(const auto& Marker : vMarkers)
	{
		if(Marker.m_Health <= 0)
			continue;

		auto groupPtr = CEntityGroup::NewGroup(&pGS->m_World, CGameWorld::ENTTYPE_ACTION, OwnerID);
		if(!groupPtr)
			continue;

		const auto pEntity = groupPtr->CreatePickup(Marker.m_Pos);
		if(!pEntity)
			continue;

		pEntity->SetMask(m_Mask);
		m_pProgress->AddTarget(Marker.m_Health);
		pEntity->RegisterEvent(CBaseEntity::EventTick, [Progress = m_pProgress, Health = Marker.m_Health](CBaseEntity* pBase) mutable
		{
			TickMarker(pBase, *Progress, Health);
		});

		m_vGroups.emplace_back(groupPtr);
	}
}

bool CShootmarkerObjective::SetMask(int64_t Mask)
{
	if(m_Mask == Mask)
		return false;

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
	return true;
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
	// A deferred entity callback from the previous run must never update a new run.
	m_pProgress = std::make_shared<Progress>();
}
