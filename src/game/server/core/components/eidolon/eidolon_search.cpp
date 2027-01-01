#include "eidolon_search.h"
#include "eidolon_catalog.h"

#include <game/server/core/entities/items/gathering_node.h>
#include <game/server/gamecontext.h>
#include <game/server/playerbot.h>

namespace EidolonWork
{
	bool Occupied(CGS* pGS, vec2 Pos)
	{
		for(int i = 0; i < MAX_PLAYERS; ++i)
		{
			auto* pChar = pGS->GetPlayerChar(i);
			if(pChar && BlocksPoint(distance_squared(Pos, pChar->GetPos())))
				return true;
		}
		return false;
	}

	bool CanReach(CGS* pGS, vec2 Pos, vec2 Target)
	{
		vec2 Hit;
		auto* pCollision = pGS->Collision();
		// Resource sprites can be anchored to the solid surface itself.
		return !pCollision->IntersectLineDoor(Pos, Target) &&
			(!pCollision->IntersectLine(Pos, Target, &Hit, nullptr) || distance_squared(Hit, Target) <= 4.f * 4.f);
	}

	static std::optional<vec2> Landing(CGS* pGS, vec2 Target)
	{
		for(vec2 Offset : {vec2(0,-32), vec2(-32,0), vec2(32,0), vec2(0,32), vec2(0,0)})
		{
			const vec2 Pos = Target + Offset;
			if(!pGS->Collision()->TestBox(Pos, vec2(28,28), CCollision::COLFLAG_SOLID | CCollision::COLFLAG_DEATH) &&
				CanReach(pGS, Pos, Target) && !Occupied(pGS, Pos))
				return Pos;
		}
		return std::nullopt;
	}

	std::optional<WorkPoint> FindPoint(CGS* pGS, const CEidolonSite& Site, vec2 From, bool Teleport)
	{
		const bool Hunt = Site.m_Task == EEidolonTask::Farming;
		const int Type = Hunt ? CGameWorld::ENTTYPE_CHARACTER : CGameWorld::ENTTYPE_GATHERING_NODE;
		float Best = Teleport ? std::numeric_limits<float>::max() : WalkingRadiusSquared;
		std::optional<WorkPoint> Result;
		for(auto* pEntity = pGS->m_World.FindFirst(Type); pEntity; pEntity = pEntity->TypeNext())
		{
			const vec2 Pos = pEntity->GetPos();
			const float Dist = distance_squared(From, Pos);
			if(Dist > Best)
				continue;
			WorkPoint Point {Pos};
			if(Hunt)
			{
				auto* pMob = dynamic_cast<CPlayerBot*>(static_cast<CCharacter*>(pEntity)->GetPlayer());
				if(!pMob || pMob->GetBotType() != TYPE_BOT_MOB || pMob->GetBotMobID() != Site.m_Source ||
					!pMob->GetCharacter() || pMob->GetMobInfo().m_Invulnerable)
					continue;
				Point.m_Target = pMob->GetCID();
			}
			else
			{
				Point.m_pNode = static_cast<CEntityGatheringNode*>(pEntity);
				const auto* pNode = Point.m_pNode->AvailableNode();
				if(!pNode || pNode->m_ID != Site.m_Source)
					continue;
			}
			if(Occupied(pGS, Pos))
				continue;
			if(Teleport || !Hunt)
			{
				auto Free = Landing(pGS, Pos);
				if(!Free)
					continue;
				Point.m_Destination = *Free;
			}
			Best = Dist;
			Result = Point;
		}
		return Result;
	}
}
