#ifndef GAME_SERVER_CORE_BALANCE_BALANCE_MATH_H
#define GAME_SERVER_CORE_BALANCE_BALANCE_MATH_H

#include <base/math.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

// Pure, deterministic balance formulas shared by the live server and the
// offline Balance Model. Keep runtime-facing formula changes here so the
// simulator cannot silently drift into a second implementation.
namespace BalanceMath
{
	struct ScenarioMobPowerConfig
	{
		int MinPower{1};
		int MaxPower{10000};
		float SoloStatBaseWeight{0.35f};
		float GroupStatBaseWeight{0.25f};
		float DiminishingKnee{1500.0f};
	};

	inline float DiminishingReturns(float RawValue, float Knee)
	{
		if(RawValue <= 0.0f || Knee <= 0.0f)
			return 0.0f;
		return Knee * std::log1pf(RawValue / Knee);
	}

	// playerBudgets must contain the same per-player sum of relevant raw
	// attributes that Balance::CalculateScenarioMobPower gathers at runtime.
	inline int CalculateScenarioMobPower(
		const std::vector<int64_t>& playerBudgets,
		int BasePower,
		bool IsGroupScenario,
		const ScenarioMobPowerConfig& Config = {})
	{
		const int ClampedBase = std::clamp(BasePower, Config.MinPower, Config.MaxPower);
		if(playerBudgets.empty())
			return ClampedBase;

		float TotalBudget = 0.0f;
		float MaxBudget = 0.0f;
		int ValidCount = 0;
		for(const int64_t Budget : playerBudgets)
		{
			const float Value = static_cast<float>(Budget);
			TotalBudget += Value;
			MaxBudget = std::max(MaxBudget, Value);
			++ValidCount;
		}

		if(ValidCount <= 0)
			return ClampedBase;

		const float AvgBudget = TotalBudget / static_cast<float>(ValidCount);
		const float BlendedBudget = AvgBudget * 0.7f + MaxBudget * 0.3f;
		const float Effective = DiminishingReturns(BlendedBudget, Config.DiminishingKnee);
		const float Weight = IsGroupScenario ? Config.GroupStatBaseWeight : Config.SoloStatBaseWeight;
		const float GroupMultiplier = IsGroupScenario ? std::sqrt(static_cast<float>(ValidCount)) : 1.0f;
		const float BonusPercent = (Effective / Config.DiminishingKnee) * Weight * GroupMultiplier;
		const float ClampedBonusPercent = std::clamp(BonusPercent, 0.0f, 3.0f);
		const int FinalPower = static_cast<int>(std::round(static_cast<float>(ClampedBase) * (1.0f + ClampedBonusPercent)));
		return std::clamp(FinalPower, ClampedBase, Config.MaxPower);
	}

	// Exact mob-gold formula used by CMobAI::OnRewardPlayer.
	// Level scaling intentionally stays fractional until the final rounding.
	inline int CalculateMobGoldGain(int MobPower, int MobLevel)
	{
		const float Power = static_cast<float>(maximum(1, MobPower));
		const float LevelScale = 1.0f + static_cast<float>(MobLevel) / 20.0f;
		return maximum(1, round_to_int(0.5f * std::sqrt(Power) * LevelScale));
	}

	// Exact chance composition used by CMobAI::OnRewardPlayer:
	// base chance is scaled by the LuckyDropItem attribute, then the guild
	// chance bonus is added, with only the server's 100% upper cap applied.
	inline float CalculateMobDropChance(float BaseChance, float LuckyDropItemPercent, float GuildChanceBonus)
	{
		const float LuckyScale = 1.0f + LuckyDropItemPercent / 100.0f;
		return std::min(BaseChance * LuckyScale + GuildChanceBonus, 100.0f);
	}
}

#endif // GAME_SERVER_CORE_BALANCE_BALANCE_MATH_H
