#include "eidolon_search.h"
#include "eidolon_catalog.h"
#include "eidolon_manager.h"

#include <game/server/core/entities/items/gathering_node.h>
#include <game/server/gamecontext.h>
#include <game/server/playerbot.h>

namespace EidolonWork
{
	bool Occupied(CGS* pGS, vec2 Pos, int OwnerCID)
	{
		for(int i = 0; i < MAX_PLAYERS; ++i)
		{
			if(i == OwnerCID)
				continue;
			auto* pChar = pGS->GetPlayerChar(i);
			if(pChar && BlocksPoint(distance_squared(Pos, pChar->GetPos())))
				return true;
		}
		return false;
	}

	bool ValidMob(CPlayerBot* pMob, int Source)
	{
		if(!pMob || pMob->GetBotType() != TYPE_BOT_MOB || pMob->GetBotMobID() != Source ||
			pMob->IsMarkedForDestroy() || pMob->GetMobInfo().m_Invulnerable)
			return false;
		const auto* pChar = pMob->GetCharacter();
		return pChar && !pChar->IsMarkedForDestroy() && !pChar->m_Core.m_DamageDisabled &&
			!pMob->GS()->Collision()->CheckPoint(pChar->GetPos(), CCollision::COLFLAG_SAFE);
	}

	bool CanReach(CGS* pGS, vec2 Pos, vec2 Target)
	{
		vec2 Hit;
		auto* pCollision = pGS->Collision();
		// Resource sprites can be anchored to the solid surface itself.
		return !pCollision->IntersectLineDoor(Pos, Target) &&
			(!pCollision->IntersectLine(Pos, Target, &Hit, nullptr) || distance_squared(Hit, Target) <= 4.f * 4.f);
	}

	std::optional<vec2> FindLanding(CGS* pGS, vec2 Target, int OwnerCID)
	{
		std::optional<vec2> Fallback;
		auto* pCollision = pGS->Collision();
		for(vec2 Offset : {vec2(0,-32), vec2(-32,0), vec2(32,0), vec2(0,32), vec2(0,0), vec2(-32,-32), vec2(32,-32)})
		{
			const vec2 Pos = Target + Offset;
			const bool Grounded = pCollision->CheckPoint(Pos + vec2(0, 19));
			if((!Grounded && Fallback) ||
				pCollision->TestBox(Pos, vec2(28,28), CCollision::COLFLAG_SOLID | CCollision::COLFLAG_DEATH) ||
				!CanReach(pGS, Pos, Target) || Occupied(pGS, Pos, OwnerCID))
				continue;
			if(Grounded)
				return Pos;
			Fallback = Pos;
		}
		return Fallback;
	}

	static std::optional<WorkPoint> FindBank(CGS* pGS, int Source, vec2 From, float RadiusSquared,
		const std::optional<WorkTarget>& Preferred, int OwnerCID)
	{
		const auto& Spots = pGS->Core()->EidolonManager()->FishingSpots();
		auto It = Spots.find(Source);
		if(It == Spots.end())
			return std::nullopt;

		if(Preferred && Preferred->m_Bank)
		{
			const vec2 Bank = *Preferred->m_Bank;
			const vec2 Water = Preferred->m_Pos;
			if(distance_squared(From, Bank) <= RadiusSquared && !Occupied(pGS, Bank, OwnerCID) &&
				!Occupied(pGS, Water, OwnerCID) && CanCast(pGS, Bank, Water))
				return WorkPoint{Bank, *Preferred};
		}

		std::optional<WorkPoint> Best;
		float BestDistance = RadiusSquared;
		float BestCast = std::numeric_limits<float>::max();
		for(const auto& [Bank, Water] : It->second)
		{
			const float Dist = distance_squared(From, Bank);
			const float CastDistance = distance_squared(Bank, Water);
			if(Dist > BestDistance || (Dist == BestDistance && CastDistance >= BestCast))
				continue;
			if(Occupied(pGS, Bank, OwnerCID) || Occupied(pGS, Water, OwnerCID) || !CanCast(pGS, Bank, Water))
				continue;
			Best = WorkPoint{Bank, {Water, -1, Bank}};
			BestDistance = Dist;
			BestCast = CastDistance;
		}
		return Best;
	}

	std::optional<WorkPoint> FindPoint(CGS* pGS, const CEidolonSite& Site, vec2 From, bool Teleport,
		const std::optional<WorkTarget>& Preferred, int OwnerCID)
	{
		const bool Hunt = Site.m_Task == EEidolonTask::Farming;
		const int Type = Hunt ? CGameWorld::ENTTYPE_CHARACTER : CGameWorld::ENTTYPE_GATHERING_NODE;
		const float RadiusSquared = Teleport ? std::numeric_limits<float>::max() : WalkingRadiusSquared;
		if(Site.m_Task == EEidolonTask::Fishing)
			return FindBank(pGS, Site.m_Source, From, RadiusSquared, Preferred, OwnerCID);

		if(Hunt && Preferred)
		{
			auto* pMob = dynamic_cast<CPlayerBot*>(pGS->GetPlayer(Preferred->m_MobCID));
			if(ValidMob(pMob, Site.m_Source))
			{
				const vec2 Pos = pMob->GetCharacter()->GetPos();
				if(distance_squared(From, Pos) <= RadiusSquared && !Occupied(pGS, Pos, OwnerCID))
				{
					const auto Landing = Teleport ? FindLanding(pGS, Pos, OwnerCID) : std::optional<vec2>(Pos);
					if(Landing)
						return WorkPoint{*Landing, {Pos, pMob->GetCID()}};
				}
			}
		}

		float Best = RadiusSquared;
		std::optional<WorkPoint> Result;
		for(auto* pEntity = pGS->m_World.FindFirst(Type); pEntity; pEntity = pEntity->TypeNext())
		{
			const vec2 Pos = pEntity->GetPos();
			const float Dist = distance_squared(From, Pos);
			const bool PreferredNode = !Hunt && Preferred && Pos == Preferred->m_Pos;
			if(Dist > RadiusSquared || (Dist > Best && !PreferredNode) || pEntity->IsMarkedForDestroy())
				continue;
			WorkPoint Point {Pos, {Pos}};
			if(Hunt)
			{
				auto* pMob = dynamic_cast<CPlayerBot*>(static_cast<CCharacter*>(pEntity)->GetPlayer());
				if(!ValidMob(pMob, Site.m_Source))
					continue;
				Point.m_Target.m_MobCID = pMob->GetCID();
			}
			else
			{
				Point.m_pNode = static_cast<CEntityGatheringNode*>(pEntity);
				const auto* pNode = Point.m_pNode->AvailableNode();
				if(!pNode || pNode->m_ID != Site.m_Source)
					continue;
			}
			if(Occupied(pGS, Pos, OwnerCID))
				continue;
			if(Teleport || !Hunt)
			{
				auto Free = FindLanding(pGS, Pos, OwnerCID);
				if(!Free)
					continue;
				Point.m_Destination = *Free;
			}
			if(PreferredNode)
				return Point;
			Best = Dist;
			Result = Point;
		}
		return Result;
	}
}
