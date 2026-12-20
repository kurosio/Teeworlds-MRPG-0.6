#include "shootmarker_objective.h"

#include <game/server/gamecontext.h>
#include <game/server/entities/projectile.h>
#include <game/server/core/entities/group/entitiy_group.h>

#include <algorithm>
#include <numeric>

namespace
{
	constexpr int MARKER_HIT_RADIUS = 48;
	constexpr int MARKER_EXPLOSION_PARTICLES = 6;
	constexpr float MARKER_EXPLOSION_RADIUS = 64.f;

	//! The marker is used up: one explosion, one removal, and no hit is taken afterwards.
	void DestroyMarker(CBaseEntity* pBase)
	{
		pBase->GS()->CreateCircleExplosion(MARKER_EXPLOSION_PARTICLES, MARKER_EXPLOSION_RADIUS, pBase->GetPos(), -1, WEAPON_WORLD, 0);
		pBase->MarkForDestroy();
	}

	/**
	 * @brief One tick of a marker entity: explodes when its health is gone, otherwise
	 * absorbs projectiles of the scenario participants.
	 */
	void TickMarker(CBaseEntity* pBase)
	{
		// the step already took the marker away (Reset on step end): it is not a target any more
		if(pBase->IsMarkedForDestroy())
			return;

		const auto groupPtr = pBase->GetGroup();
		if(!groupPtr)
		{
			pBase->MarkForDestroy();
			return;
		}

		int& Health = groupPtr->GetRefConfig("health", 0);
		if(Health <= 0)
		{
			DestroyMarker(pBase);
			return;
		}

		const int64_t Mask = pBase->GetMask();
		for(auto* pProj = (CProjectile*)pBase->GameWorld()->FindFirst(CGameWorld::ENTTYPE_PROJECTILE); pProj; pProj = (CProjectile*)pProj->TypeNext())
		{
			const int OwnerCID = pProj->GetOwnerCID();

			// CmaskOne() shifts by the client id, so an owner outside the player range (a
			// projectile of the world, or one whose player is gone) has to be rejected before
			// the mask is read, not after: the shift itself would be undefined.
			if(OwnerCID < 0 || OwnerCID >= MAX_PLAYERS || !CmaskIsSet(Mask, OwnerCID))
				continue;

			if(distance(pBase->GetPos(), pProj->GetCurrentPos()) >= MARKER_HIT_RADIUS)
				continue;

			// one projectile is one hit: a shot that already took a marker must not take a second
			// one that happens to overlap it in the same tick
			if(pProj->IsMarkedForDestroy())
				continue;

			--Health;
			pProj->MarkForDestroy();
			pBase->GS()->CreateDamage(pBase->GetPos(), OwnerCID, 1, random_angle(), Mask);

			// The last hit ends the marker right here: the rest of the projectiles in this loop
			// must not take a marker that is already gone, and the hit they would count does not
			// exist. Waiting for the next tick left it alive with zero health for one more tick.
			if(Health <= 0)
			{
				DestroyMarker(pBase);
				break;
			}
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

		m_vGroups.push_back({groupPtr, Marker.m_Health});
		++m_Total;
	}
}

void CShootmarkerObjective::SetMask(int64_t Mask)
{
	if(m_Mask == Mask)
		return;

	m_Mask = Mask;
	for(const auto& Target : m_vGroups)
	{
		if(const auto groupPtr = Target.m_Group.lock())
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
	for(const auto& Target : m_vGroups)
	{
		if(const auto groupPtr = Target.m_Group.lock())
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
	return static_cast<int>(std::count_if(m_vGroups.begin(), m_vGroups.end(), [](const Target& Marker)
	{
		return !Marker.m_Group.expired();
	}));
}

int CShootmarkerObjective::GetTotalHits() const
{
	return std::accumulate(m_vGroups.begin(), m_vGroups.end(), 0, [](int Sum, const Target& Marker)
	{
		return Sum + Marker.m_InitialHealth;
	});
}

int CShootmarkerObjective::GetHits() const
{
	return std::accumulate(m_vGroups.begin(), m_vGroups.end(), 0, [](int Sum, const Target& Marker)
	{
		const auto groupPtr = Marker.m_Group.lock();

		// a destroyed marker takes its entity group with it: all of its health was taken
		const int Health = groupPtr ? groupPtr->GetConfig("health", 0) : 0;
		return Sum + Marker.m_InitialHealth - std::clamp(Health, 0, Marker.m_InitialHealth);
	});
}
