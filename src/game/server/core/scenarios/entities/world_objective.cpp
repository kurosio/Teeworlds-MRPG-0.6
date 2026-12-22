#include "world_objective.h"

#include <game/server/gamecontext.h>
#include <game/server/core/entities/group/entitiy_group.h>

void CWorldObjective::Setup(CGS* pGS, int Owner, int64_t Mask, vec2 Position, const vec2* pDestination)
{
	Reset();
	auto Group = CEntityGroup::NewGroup(&pGS->m_World, CGameWorld::ENTTYPE_ACTION, Owner);
	m_Group = Group;
	Group->CreatePickup(Position, POWERUP_ARMOR);
	if(auto* pBar = Group->CreateLaser(Position, Position))
		m_BarID = pBar->GetSnapID();
	if(pDestination)
	{
		if(auto* pGoal = Group->CreatePickup(*pDestination, POWERUP_HEALTH))
			m_DestinationID = pGoal->GetSnapID();
	}
	Update(Mask, Position, 0.f);
}

void CWorldObjective::Update(int64_t Mask, vec2 Position, float Progress)
{
	if(auto Group = m_Group.lock())
	{
		Group->ForEachEntity([&](CBaseEntity* pEntity)
		{
			pEntity->SetMask(Mask);
			if(pEntity->GetSnapID() == m_BarID)
			{
				const vec2 Left = Position + vec2(-40.f, -36.f);
				pEntity->SetPos(Left);
				pEntity->SetPosTo(Left + vec2(80.f * Progress, 0.f));
			}
			else if(pEntity->GetSnapID() != m_DestinationID)
				pEntity->SetPos(Position);
		});
	}
}

void CWorldObjective::Reset()
{
	if(auto Group = m_Group.lock())
		Group->ForEachEntity([](CBaseEntity* pEntity) { pEntity->MarkForDestroy(); });
	m_Group.reset();
	m_BarID = m_DestinationID = -1;
}
