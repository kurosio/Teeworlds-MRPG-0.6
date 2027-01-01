#include "eidolon_fishing.h"

#include <game/server/core/entities/items/fishing_rod.h>
#include <game/server/entities/character_bot.h>
#include <game/server/gamecontext.h>

namespace EidolonWork
{
	namespace
	{
		bool FishingTile(const CCollision* pCollision, int Index)
		{
			return pCollision->GetMainTileIndex(Index) == TILE_FISHING_MODE ||
				pCollision->GetFrontTileIndex(Index) == TILE_FISHING_MODE ||
				pCollision->GetExtraTileIndex(Index) == TILE_FISHING_MODE;
		}
	}

	FishingSpots FindFishingSpots(CGS* pGS)
	{
		FishingSpots Spots;
		auto* pCollision = pGS->Collision();
		if(pCollision->GetFishNodes().empty())
			return Spots;

		constexpr int LineTiles = int(CEntityFishingRod::LineLength / 32);
		constexpr int RodTiles = 5;
		constexpr int Reach = LineTiles + RodTiles;
		const int Width = pCollision->GetWidth();
		const int Height = pCollision->GetHeight();
		for(int Index = 0; Index < Width * Height; ++Index)
		{
			if(!FishingTile(pCollision, Index))
				continue;
			const vec2 Bank = pCollision->GetPos(Index);
			if(!pCollision->CheckPoint(Bank + vec2(0, 18)) ||
				pCollision->TestBox(Bank, vec2(28, 28), CCollision::COLFLAG_SOLID | CCollision::COLFLAG_DEATH | CCollision::COLFLAG_WATER))
				continue;

			const int X = Index % Width;
			const int Y = Index / Width;
			for(int y = std::max(0, Y - LineTiles); y <= std::min(Height - 1, Y + LineTiles); ++y)
			{
				for(int x = std::max(0, X - Reach); x <= std::min(Width - 1, X + Reach); ++x)
				{
					if(x == X)
						continue;
					const vec2 Water = pCollision->GetPos(y * Width + x);
					if(!pCollision->CheckPoint(Water, CCollision::COLFLAG_WATER) ||
						pCollision->CheckPoint(Water - vec2(0, 32), CCollision::COLFLAG_WATER))
						continue;
					const auto* pNode = pCollision->GetFishNode(pCollision->GetSwitchTileNumber(Water).value_or(-1));
					if(pNode && CanCast(pGS, Bank, Water))
						Spots[pNode->m_ID].push_back({Bank, Water});
				}
			}
		}
		return Spots;
	}

	bool CanCast(CGS* pGS, vec2 Bank, vec2 Water)
	{
		auto* pCollision = pGS->Collision();
		if(!FishingTile(pCollision, pCollision->GetPureMapIndex(Bank)) || !pCollision->CheckPoint(Water, CCollision::COLFLAG_WATER))
			return false;
		const vec2 Tip = CEntityFishingRod::RodTip(Bank, Water.x > Bank.x);
		const vec2 Float = Water - vec2(0, 18);
		return distance_squared(Tip, Float) <= CEntityFishingRod::LineLength * CEntityFishingRod::LineLength &&
			!pCollision->IntersectLine(Bank, Tip, nullptr, nullptr) && !pCollision->IntersectLineDoor(Bank, Tip) &&
			!pCollision->IntersectLine(Tip, Float, nullptr, nullptr) && !pCollision->IntersectLineDoor(Tip, Float);
	}

	void Cast(CCharacterBotAI* pCharacter, vec2 Water)
	{
		const vec2 Pos = pCharacter->GetPos();
		pCharacter->SetAim(Water - Pos, true);
		if(!pCharacter->m_pFishingRod)
			pCharacter->m_pFishingRod = new CEntityFishingRod(pCharacter->GameWorld(), pCharacter->GetPlayer()->GetCID(),
				Pos, vec2(0, 0), true, Water);
	}
}
