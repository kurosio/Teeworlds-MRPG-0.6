#ifndef BASE_BALANCE_MATH_H
#define BASE_BALANCE_MATH_H

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <type_traits>

namespace mrpg::balance
{

// These formulas are shared by the live server and the standalone simulator.
// Keep units and integer conversion semantics identical in both call sites.
constexpr uint64_t experience_to_next_level(unsigned Level)
{
	if(Level == 1)
		return 18;
	return static_cast<uint64_t>(Level) * (static_cast<uint64_t>(Level) - 1) * 24;
}

constexpr uint64_t calculate_exp_gain(int playerLevel, int factorLevel)
{
	const double Multiplier = (playerLevel < factorLevel)
		? 1.0 / (1.0 + ((factorLevel - playerLevel) * 0.05))
		: 1.0;
	const uint64_t BaseExp = factorLevel > 0 ? static_cast<uint64_t>(factorLevel) : 0;
	const uint64_t Experience = static_cast<uint64_t>(BaseExp / Multiplier);
	const uint64_t MinimumExperience = static_cast<uint64_t>(BaseExp * 0.05);
	return std::max<uint64_t>(1, std::max(Experience, MinimumExperience));
}

constexpr uint64_t calculate_loot_gain(int factorLevel, int delimiter)
{
	const uint64_t Value = delimiter > 0 && factorLevel > 0
		? static_cast<uint64_t>(factorLevel / delimiter)
		: 0;
	return std::max<uint64_t>(1, Value);
}

template<typename T>
requires std::is_integral_v<T>
inline T apply_bonus_percent(T Value, float Percent)
{
	if(!std::isfinite(Percent) || Percent <= 0.0f)
		return 0;
	if constexpr(std::is_signed_v<T>)
	{
		if(Value < 0)
			return 0;
	}
	// The server bonus manager deliberately grants at least one unit when
	// Percent > 0, even when the starting amount is zero.

	const T MaxValue = std::numeric_limits<T>::max();
	if(Value >= MaxValue)
		return 0;

	const T MaxBonus = MaxValue - Value;
	const long double RawBonus = (static_cast<long double>(Value) * Percent) / 100.0L;
	const T Calculated = RawBonus >= static_cast<long double>(MaxBonus)
		? MaxBonus
		: static_cast<T>(RawBonus);
	return std::min(MaxBonus, std::max(static_cast<T>(1), Calculated));
}

inline int calculate_mob_gold(int MobPower, int MobLevel)
{
	const float Power = static_cast<float>(std::max(1, MobPower));
	const float LevelScale = 1.0f + static_cast<float>(MobLevel) / 20.0f;
	const float Raw = 0.5f * std::sqrt(Power) * LevelScale;
	if(!std::isfinite(Raw) || Raw >= static_cast<float>(std::numeric_limits<int>::max()))
		return std::numeric_limits<int>::max();
	return std::max(1, static_cast<int>(Raw + 0.5f));
}

inline float calculate_mob_drop_chance(float BaseChance, float LuckyChance, float GuildChanceBonus)
{
	if(!std::isfinite(BaseChance) || !std::isfinite(LuckyChance) || !std::isfinite(GuildChanceBonus))
		return 0.0f;
	const float LuckyScale = 1.0f + LuckyChance / 100.0f;
	return std::min(BaseChance * LuckyScale + GuildChanceBonus, 100.0f);
}

inline int scale_quest_reward(int Amount, double BonusPercent)
{
	const double Scaled = static_cast<double>(Amount) * (100.0 + BonusPercent) / 100.0;
	return static_cast<int>(std::clamp(Scaled, 0.0, static_cast<double>(std::numeric_limits<int>::max())));
}

inline int calculate_quest_reward(int BaseAmount, int ExtraLevels, int PercentPerLevel, int GuildBonusPercent)
{
	const int LevelScaled = scale_quest_reward(BaseAmount, static_cast<double>(ExtraLevels) * PercentPerLevel);
	return scale_quest_reward(LevelScaled, GuildBonusPercent);
}

inline int calculate_bot_attribute(int EquipmentValue, int PowerLevel, float GroupPercent, bool IsBoss, bool IsHealth, float BossDownscaleDivider)
{
	float Percent = GroupPercent;
	if(IsBoss && !IsHealth && BossDownscaleDivider > 0.0f)
		Percent /= BossDownscaleDivider;
	const int RawValue = EquipmentValue + PowerLevel;
	const double Scaled = (static_cast<double>(RawValue) * Percent) / 100.0;
	if(!std::isfinite(Scaled) || Scaled >= static_cast<double>(std::numeric_limits<int>::max()))
		return std::numeric_limits<int>::max();
	if(Scaled <= static_cast<double>(std::numeric_limits<int>::min()))
		return std::numeric_limits<int>::min();
	return std::max(1, static_cast<int>(Scaled));
}

inline float diminishing_returns(float RawValue, float Knee)
{
	if(RawValue <= 0.0f || Knee <= 0.0f)
		return 0.0f;
	return Knee * std::log1pf(RawValue / Knee);
}

inline int calculate_scenario_mob_power_from_budgets(
	int BasePower,
	int ValidCount,
	float TotalBudget,
	float MaxBudget,
	bool IsGroupScenario,
	int MinPower,
	int MaxPower,
	float SoloStatBaseWeight,
	float GroupStatBaseWeight,
	float DiminishingKnee)
{
	const int ClampedBase = std::clamp(BasePower, MinPower, MaxPower);
	if(ValidCount <= 0 || DiminishingKnee <= 0.0f)
		return ClampedBase;

	const float AverageBudget = TotalBudget / static_cast<float>(ValidCount);
	const float BlendedBudget = AverageBudget * 0.7f + MaxBudget * 0.3f;
	const float Effective = diminishing_returns(BlendedBudget, DiminishingKnee);
	const float Weight = IsGroupScenario ? GroupStatBaseWeight : SoloStatBaseWeight;
	const float GroupMultiplier = IsGroupScenario ? std::sqrt(static_cast<float>(ValidCount)) : 1.0f;
	const float BonusPercent = (Effective / DiminishingKnee) * Weight * GroupMultiplier;
	const float ClampedBonusPercent = std::clamp(BonusPercent, 0.0f, 3.0f);
	const int FinalPower = static_cast<int>(std::round(static_cast<float>(ClampedBase) * (1.0f + ClampedBonusPercent)));
	return std::clamp(FinalPower, ClampedBase, MaxPower);
}

} // namespace mrpg::balance

#endif // BASE_BALANCE_MATH_H
