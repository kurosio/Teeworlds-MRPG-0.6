#ifndef GAME_SERVER_CORE_COMPONENTS_ACCOUNTS_PROFESSION_BONUSES_H
#define GAME_SERVER_CORE_COMPONENTS_ACCOUNTS_PROFESSION_BONUSES_H

#include <game/server/core/mmo_context.h>
#include <algorithm>
#include <cstdint>
#include <limits>

namespace ProfessionBonuses
{
	constexpr int CombatPercent = 10;
	constexpr int LevelsPerPoint = 10;
	constexpr int MaxPoints = 10;

	constexpr AttributeIdentifier Specialty(ProfessionIdentifier Profession)
	{
		switch(Profession)
		{
		case ProfessionIdentifier::Miner: return AttributeIdentifier::Efficiency;
		case ProfessionIdentifier::Farmer: return AttributeIdentifier::Extraction;
		case ProfessionIdentifier::Fisherman: return AttributeIdentifier::Patience;
		case ProfessionIdentifier::Loader: return AttributeIdentifier::ProductCapacity;
		default: return AttributeIdentifier::Unknown;
		}
	}

	constexpr int Points(int Level)
	{
		return std::clamp(Level / LevelsPerPoint, 0, MaxPoints);
	}

	constexpr int Boost(int Amount)
	{
		const int64_t Bonus = int64_t(Amount) * CombatPercent / 100;
		return static_cast<int>(std::min<int64_t>(Amount + Bonus, std::numeric_limits<int>::max()));
	}

	constexpr int IncomingMobDamage(int Damage, ProfessionIdentifier Class)
	{
		return Class == ProfessionIdentifier::Tank ? Damage - static_cast<int>(int64_t(Damage) * CombatPercent / 100) : Damage;
	}

	constexpr int WeaponDamageToMob(int Damage, ProfessionIdentifier Class)
	{
		return Class == ProfessionIdentifier::Dps ? Boost(Damage) : Damage;
	}

	constexpr int Healing(int Heal, ProfessionIdentifier Class)
	{
		return Class == ProfessionIdentifier::Healer ? Boost(Heal) : Heal;
	}
}

#endif
