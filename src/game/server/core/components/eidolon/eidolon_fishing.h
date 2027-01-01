#pragma once

#include <base/vmath.h>
#include <unordered_map>
#include <vector>

class CGS;
class CCharacterBotAI;

namespace EidolonWork
{
	struct FishingSpot
	{
		vec2 m_Bank;
		vec2 m_Water;
	};

	using FishingSpots = std::unordered_map<int, std::vector<FishingSpot>>;

	FishingSpots FindFishingSpots(CGS* pGS);
	bool CanCast(CGS* pGS, vec2 Bank, vec2 Water);
	void Cast(CCharacterBotAI* pCharacter, vec2 Water);
}
