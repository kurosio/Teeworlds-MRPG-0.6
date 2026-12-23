#include <gtest/gtest.h>
#include <base/balance_math.h>

#include <limits>

TEST(BalanceMath, ExperienceCurveMatchesServerValues)
{
	EXPECT_EQ(mrpg::balance::experience_to_next_level(1), 18u);
	EXPECT_EQ(mrpg::balance::experience_to_next_level(2), 48u);
	EXPECT_EQ(mrpg::balance::calculate_exp_gain(20, 10), 10u);
	EXPECT_EQ(mrpg::balance::calculate_exp_gain(4, 20), 36u);
	EXPECT_EQ(mrpg::balance::calculate_exp_gain(1, 0), 1u);
}

TEST(BalanceMath, LootGainUsesServerIntegerDivision)
{
	EXPECT_EQ(mrpg::balance::calculate_loot_gain(9, 10), 1u);
	EXPECT_EQ(mrpg::balance::calculate_loot_gain(10, 10), 1u);
	EXPECT_EQ(mrpg::balance::calculate_loot_gain(20, 10), 2u);
	EXPECT_EQ(mrpg::balance::calculate_loot_gain(20, 0), 1u);
}

TEST(BalanceMath, BonusManagerKeepsItsMinimumOneUnitAndTruncation)
{
	EXPECT_EQ(mrpg::balance::apply_bonus_percent(3, 50.0f), 1);
	EXPECT_EQ(mrpg::balance::apply_bonus_percent(1, 0.1f), 1);
	EXPECT_EQ(mrpg::balance::apply_bonus_percent(100, 0.0f), 0);
	EXPECT_EQ(mrpg::balance::apply_bonus_percent(0, 10.0f), 0);
	EXPECT_EQ(mrpg::balance::apply_bonus_percent(std::numeric_limits<int>::max(), 100.0f), 0);
	EXPECT_EQ(mrpg::balance::apply_bonus_percent(1u, 100.0f), 1u);
}

TEST(BalanceMath, MobGoldAndDropChanceMatchServerFormula)
{
	EXPECT_EQ(mrpg::balance::calculate_mob_gold(100, 20), 10);
	EXPECT_EQ(mrpg::balance::calculate_mob_gold(100, 10), 8);
	EXPECT_FLOAT_EQ(mrpg::balance::calculate_mob_drop_chance(10.0f, 20.0f, 5.0f), 17.0f);
	EXPECT_FLOAT_EQ(mrpg::balance::calculate_mob_drop_chance(150.0f, 0.0f, 0.0f), 100.0f);
}

TEST(BalanceMath, QuestRewardAppliesLevelAndGuildBonusesSequentially)
{
	EXPECT_EQ(mrpg::balance::calculate_quest_reward(100, 2, 40, 5), 189);
	EXPECT_EQ(mrpg::balance::calculate_quest_reward(100, 0, 40, 0), 100);
	EXPECT_EQ(mrpg::balance::calculate_quest_reward(0, 10, 40, 20), 0);
}

TEST(BalanceMath, BotAttributesAndScenarioScalingAreDeterministic)
{
	EXPECT_EQ(mrpg::balance::calculate_bot_attribute(100, 20, 10.0f, false, false, 30.0f), 12);
	EXPECT_EQ(mrpg::balance::calculate_bot_attribute(100, 20, 10.0f, true, false, 30.0f), 1);
	EXPECT_EQ(mrpg::balance::calculate_bot_attribute(100, 20, 10.0f, true, true, 30.0f), 12);
	EXPECT_EQ(
		mrpg::balance::calculate_scenario_mob_power_from_budgets(100, 1, 1500.0f, 1500.0f, false, 1, 10000, 0.35f, 0.25f, 1500.0f),
		124);
	EXPECT_EQ(
		mrpg::balance::calculate_scenario_mob_power_from_budgets(100, 0, 0.0f, 0.0f, false, 1, 10000, 0.35f, 0.25f, 1500.0f),
		100);
}
