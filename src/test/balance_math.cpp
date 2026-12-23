#include <gtest/gtest.h>

#include <game/server/core/balance/balance_math.h>

TEST(BalanceMath, ScenarioPowerPreservesRuntimeBaseAndCaps)
{
	EXPECT_EQ(BalanceMath::CalculateScenarioMobPower({}, 120, false), 120);
	EXPECT_EQ(BalanceMath::CalculateScenarioMobPower({}, 12000, false), 10000);
	EXPECT_EQ(BalanceMath::CalculateScenarioMobPower({}, -10, false), 1);
}

TEST(BalanceMath, ScenarioPowerUsesSoloAndGroupCohorts)
{
	const std::vector<int64_t> Solo{1500};
	const std::vector<int64_t> Group{1500, 1500, 1500, 1500};
	const int SoloPower = BalanceMath::CalculateScenarioMobPower(Solo, 100, false);
	const int GroupPower = BalanceMath::CalculateScenarioMobPower(Group, 100, true);
	EXPECT_GT(SoloPower, 100);
	EXPECT_GT(GroupPower, 100);
	EXPECT_LT(SoloPower, 400);
	EXPECT_LT(GroupPower, 400);
}

TEST(BalanceMath, MobGoldUsesFractionalLevelScaling)
{
	// Power 100 gives a base of 5 gold at level 1. Level 19 must be
	// scaled by 1.95, not by integer-divided 1.0.
	EXPECT_EQ(BalanceMath::CalculateMobGoldGain(100, 1), 5);
	EXPECT_EQ(BalanceMath::CalculateMobGoldGain(100, 19), 10);
	EXPECT_EQ(BalanceMath::CalculateMobGoldGain(100, 20), 10);
}

TEST(BalanceMath, MobDropChanceAppliesLuckBeforeGuildBonus)
{
	EXPECT_FLOAT_EQ(BalanceMath::CalculateMobDropChance(20.0f, 50.0f, 5.0f), 35.0f);
	EXPECT_FLOAT_EQ(BalanceMath::CalculateMobDropChance(90.0f, 100.0f, 10.0f), 100.0f);
	EXPECT_FLOAT_EQ(BalanceMath::CalculateMobDropChance(0.0f, 100.0f, 0.0f), 0.0f);
}
