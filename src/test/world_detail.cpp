#include <gtest/gtest.h>
#include <teeother/stdafx_shared.h>
#include <engine/shared/world_detail.h>

TEST(WorldDetail, RecognizesTypesAndDefaultsToNormalWorld)
{
	const std::pair<const char*, WorldType> Types[] = {
		{"default", WorldType::Default},
		{"tutorial", WorldType::Tutorial},
		{"mini_games", WorldType::MiniGames},
		{"rhythm", WorldType::Rhythm},
		{"dungeon", WorldType::Dungeon},
		{"deep_dungeon", WorldType::DeepDungeon},
		{"treasure_dungeon", WorldType::TreasureDungeon},
		{"pvp", WorldType::PvP},
		{"social", WorldType::Social},
		{"unknown", WorldType::Default},
	};

	for(const auto& [Name, Expected] : Types)
		EXPECT_EQ(CWorldDetail(Name, {}, 0, 0, 0).GetType(), Expected) << Name;
}

TEST(WorldDetail, KeepsWorldSettingsAndCombinesKnownFlags)
{
	CWorldDetail World("pvp", DBSet("lost_gold_death, allowed_pvp, unknown"), 1, 2, 15);
	EXPECT_EQ(World.GetRespawnWorldID(), 1);
	EXPECT_EQ(World.GetJailWorldID(), 2);
	EXPECT_EQ(World.GetRequiredLevel(), 15);
	EXPECT_TRUE(World.HasFlag(WORLD_FLAG_LOST_DEATH_GOLD));
	EXPECT_TRUE(World.HasFlag(WORLD_FLAG_ALLOWED_PVP));
	EXPECT_FALSE(World.HasFlag(WORLD_FLAG_CRIME_SCORE));

	World.InitFlags(DBSet("no_daytime"));
	EXPECT_TRUE(World.HasFlag(WORLD_FLAG_NO_DAYTIME));
	EXPECT_TRUE(World.HasFlag(WORLD_FLAG_ALLOWED_PVP));
}
