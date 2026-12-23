#include "world_objective.h"

#include <game/server/gamecontext.h>
#include <game/server/core/entities/group/entitiy_group.h>

#include <generated/server_data.h>

#include <algorithm>
#include <cmath>

namespace
{
	constexpr float OBJECTIVE_ROUTE_DASH = 32.f;
	constexpr float OBJECTIVE_ROUTE_GAP = 24.f;
	constexpr int OBJECTIVE_RADIUS_SEGMENTS = 24;

	void AddObjectiveLine(const std::shared_ptr<CEntityGroup>& Group, int64_t Mask, vec2 From, vec2 To)
	{
		if(!Group || distance(From, To) < 1.f)
			return;
		if(auto* pLaser = Group->CreateLaser(From, To, LASERTYPE_DOOR))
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
		// The arrow head is kept short so it remains readable beside the destination pickup.
		const vec2 Tip = To - Direction * 30.f;
		AddObjectiveLine(Group, Mask, Tip, Tip - Direction * 22.f + Side * 16.f);
		AddObjectiveLine(Group, Mask, Tip, Tip - Direction * 22.f - Side * 16.f);
	}

	void AddStaticObjectiveRadius(const std::shared_ptr<CEntityGroup>& Group, int64_t Mask, vec2 Center, float Radius)
	{
		if(Radius <= 0.f)
			return;
		for(int i = 0; i < OBJECTIVE_RADIUS_SEGMENTS; ++i)
		{
			const float A0 = 2.f * pi * i / OBJECTIVE_RADIUS_SEGMENTS;
			const float A1 = 2.f * pi * (i + 1) / OBJECTIVE_RADIUS_SEGMENTS;
			AddObjectiveLine(Group, Mask,
				Center + vec2(std::cos(A0), std::sin(A0)) * Radius,
				Center + vec2(std::cos(A1), std::sin(A1)) * Radius);
		}
	}
}

void CWorldObjective::Setup(CGS* pGS, int Owner, int64_t Mask, vec2 Position, const vec2* pDestination, float Radius)
{
	Reset();
	if(!pGS)
		return;

	auto Group = CEntityGroup::NewGroup(&pGS->m_World, CGameWorld::ENTTYPE_ACTION, Owner);
	if(!Group)
		return;
	m_Group = Group;

	if(auto* pObjective = Group->CreatePickup(Position, POWERUP_ARMOR))
		m_ObjectiveID = pObjective->GetSnapID();
	if(auto* pBar = Group->CreateLaser(Position, Position, LASERTYPE_DOOR))
		m_BarID = pBar->GetSnapID();

	if(pDestination)
	{
		if(auto* pGoal = Group->CreatePickup(*pDestination, POWERUP_HEALTH))
			m_DestinationID = pGoal->GetSnapID();
		AddEscortRoute(Group, Mask, Position, *pDestination);

		// Escort radius follows the moving cargo and matches the component's distance check.
		if(Radius > 0.f)
		{
			for(int i = 0; i < OBJECTIVE_RADIUS_SEGMENTS; ++i)
			{
				const float A0 = 2.f * pi * i / OBJECTIVE_RADIUS_SEGMENTS;
				const float A1 = 2.f * pi * (i + 1) / OBJECTIVE_RADIUS_SEGMENTS;
				const vec2 FromOffset = vec2(std::cos(A0), std::sin(A0)) * Radius;
				const vec2 ToOffset = vec2(std::cos(A1), std::sin(A1)) * Radius;
				if(auto* pLine = Group->CreateLaser(Position + FromOffset, Position + ToOffset, LASERTYPE_DOOR))
				{
					pLine->SetMask(Mask);
					m_vMovingLines.push_back({pLine, FromOffset, ToOffset});
				}
			}
		}
	}
	else if(Radius > 0.f)
		AddStaticObjectiveRadius(Group, Mask, Position, Radius);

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
				const vec2 Left = Position + vec2(-40.f, -44.f);
				pEntity->SetPos(Left);
				pEntity->SetPosTo(Left + vec2(80.f * clamp(Progress, 0.f, 1.f), 0.f));
			}
			else if(pEntity->GetSnapID() == m_ObjectiveID)
				pEntity->SetPos(Position);
		});

		for(const auto& Line : m_vMovingLines)
		{
			if(!Line.m_pEntity)
				continue;
			Line.m_pEntity->SetMask(Mask);
			Line.m_pEntity->SetPos(Position + Line.m_FromOffset);
			Line.m_pEntity->SetPosTo(Position + Line.m_ToOffset);
		}
	}
}

void CWorldObjective::Reset()
{
	if(auto Group = m_Group.lock())
		Group->ForEachEntity([](CBaseEntity* pEntity) { pEntity->MarkForDestroy(); });
	m_vMovingLines.clear();
	m_Group.reset();
	m_BarID = m_DestinationID = m_ObjectiveID = -1;
}
