#include "world_objective.h"

#include <game/server/gamecontext.h>
#include <game/server/core/entities/group/entitiy_group.h>
#include <generated/server_data.h>

#include "scenario_visuals.h"

#include <algorithm>

namespace
{
	constexpr float OBJECTIVE_ROUTE_DASH = 64.f;
	constexpr float OBJECTIVE_ROUTE_GAP = 56.f;

	void AddObjectiveLine(const std::shared_ptr<CEntityGroup>& Group, int64_t Mask, vec2 From, vec2 To)
	{
		if(!Group || distance(From, To) < 1.f)
			return;
		if(auto* pLaser = Group->CreateLaser(From, To, LASERTYPE_FREEZE))
			pLaser->SetMask(Mask);
	}

	void AddEscortRoute(const std::shared_ptr<CEntityGroup>& Group, int64_t Mask, vec2 From, vec2 To)
	{
		const float RouteLength = distance(From, To);
		if(RouteLength < 1.f)
			return;

		const vec2 Direction = (To - From) / RouteLength;
		const vec2 Side(-Direction.y, Direction.x);
		const float Period = OBJECTIVE_ROUTE_DASH + OBJECTIVE_ROUTE_GAP;
		for(float Offset = 0.f; Offset < RouteLength; Offset += Period)
		{
			const float End = std::min(RouteLength, Offset + OBJECTIVE_ROUTE_DASH);
			AddObjectiveLine(Group, Mask, From + Direction * Offset, From + Direction * End);
		}

		const vec2 Tip = To - Direction * 30.f;
		AddObjectiveLine(Group, Mask, Tip, Tip - Direction * 22.f + Side * 16.f);
		AddObjectiveLine(Group, Mask, Tip, Tip - Direction * 22.f - Side * 16.f);
	}
}

void CWorldObjective::Setup(CGS* pGS, int Owner, int64_t Mask, vec2 Position, const vec2* pDestination, float Radius)
{
	SetupInternal(pGS, Owner, Mask, Position, pDestination, Radius, true, true);
}

void CWorldObjective::SetupArea(CGS* pGS, int Owner, int64_t Mask, vec2 Position, float Radius)
{
	SetupInternal(pGS, Owner, Mask, Position, nullptr, Radius, false, false);
}

void CWorldObjective::SetupInternal(CGS* pGS, int Owner, int64_t Mask, vec2 Position, const vec2* pDestination,
	float Radius, bool ShowProgress, bool ShowCenter)
{
	Reset();
	if(!pGS)
		return;

	auto Group = CEntityGroup::NewGroup(&pGS->m_World, CGameWorld::ENTTYPE_ACTION, Owner);
	if(!Group)
		return;
	m_Group = Group;
	m_Mask = Mask;

	if(ShowCenter)
	{
		if(auto* pObjective = Group->CreatePickup(Position, POWERUP_ARMOR))
		{
			m_pObjective = pObjective;
			pObjective->SetMask(Mask);
		}
	}
	if(ShowProgress)
	{
		if(auto* pBar = Group->CreateLaser(Position, Position, LASERTYPE_FREEZE))
		{
			m_pBar = pBar;
			pBar->SetMask(Mask);
		}
	}

	if(pDestination)
	{
		if(auto* pGoal = Group->CreatePickup(*pDestination, POWERUP_HEALTH))
			pGoal->SetMask(Mask);
		AddEscortRoute(Group, Mask, Position, *pDestination);

		// Use one shared, bounded geometry budget for every world-space objective ring.
		const int Segments = ScenarioVisuals::CircleSegmentCount(Radius);
		m_vMovingLines.reserve(Segments);
		ScenarioVisuals::DrawCircleOutline(Position, Radius, [&](vec2 From, vec2 To)
		{
			if(auto* pLine = Group->CreateLaser(From, To, LASERTYPE_FREEZE))
			{
				pLine->SetMask(Mask);
				m_vMovingLines.push_back({pLine, From - Position, To - Position});
			}
		});
	}
	else if(Radius > 0.f)
	{
		ScenarioVisuals::DrawCircleOutline(Position, Radius, [&](vec2 From, vec2 To)
		{
			AddObjectiveLine(Group, Mask, From, To);
		});
	}

	Update(Mask, Position, 0.f);
}

void CWorldObjective::Update(int64_t Mask, vec2 Position, float Progress)
{
	const auto Group = m_Group.lock();
	if(!Group)
		return;

	// Participant masks rarely change. Avoid walking every visual entity on every server tick.
	if(Mask != m_Mask)
	{
		m_Mask = Mask;
		Group->ForEachEntity([Mask](CBaseEntity* pEntity)
		{
			pEntity->SetMask(Mask);
		});
	}

	if(m_pObjective && !m_pObjective->IsMarkedForDestroy())
		m_pObjective->SetPos(Position);

	if(m_pBar && !m_pBar->IsMarkedForDestroy())
	{
		const vec2 Left = Position + vec2(-40.f, -44.f);
		m_pBar->SetPos(Left);
		m_pBar->SetPosTo(Left + vec2(80.f * clamp(Progress, 0.f, 1.f), 0.f));
	}

	for(const auto& Line : m_vMovingLines)
	{
		if(!Line.m_pEntity || Line.m_pEntity->IsMarkedForDestroy())
			continue;
		Line.m_pEntity->SetPos(Position + Line.m_FromOffset);
		Line.m_pEntity->SetPosTo(Position + Line.m_ToOffset);
	}
}

void CWorldObjective::Reset()
{
	if(auto Group = m_Group.lock())
		Group->ForEachEntity([](CBaseEntity* pEntity) { pEntity->MarkForDestroy(); });

	m_vMovingLines.clear();
	m_Group.reset();
	m_pBar = nullptr;
	m_pObjective = nullptr;
	m_Mask = 0;
}
