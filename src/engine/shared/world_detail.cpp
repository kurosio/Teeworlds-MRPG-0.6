#include "world_detail.h"

#include <game/server/core/mmo_context.h>
#include <teeother/tools/dbset.h>

namespace
{
	WorldType ParseWorldType(std::string_view Name)
	{
		static constexpr std::pair<std::string_view, WorldType> s_Types[] = {
			{"mini_games", WorldType::MiniGames},
			{"rhythm", WorldType::Rhythm},
			{"dungeon", WorldType::Dungeon},
			{"deep_dungeon", WorldType::DeepDungeon},
			{"treasure_dungeon", WorldType::TreasureDungeon},
			{"pvp", WorldType::PvP},
			{"social", WorldType::Social},
			{"tutorial", WorldType::Tutorial},
		};

		for(const auto& [Key, Type] : s_Types)
			if(Name == Key)
				return Type;
		return WorldType::Default;
	}
}

CWorldDetail::CWorldDetail(std::string_view Type, const DBSet& FlagsSet, int RespawnWorldID, int JailWorldID, int RequiredLevel) :
	m_RespawnWorldID(RespawnWorldID),
	m_JailWorldID(JailWorldID),
	m_RequiredLevel(RequiredLevel),
	m_Type(ParseWorldType(Type))
{
	InitFlags(FlagsSet);
}

void CWorldDetail::InitFlags(const DBSet& FlagsSet)
{
	static constexpr std::pair<const char*, WorldFlags> s_Flags[] = {
		{"rating_system", WORLD_FLAG_RATING_SYSTEM},
		{"crime_score", WORLD_FLAG_CRIME_SCORE},
		{"lost_gold_death", WORLD_FLAG_LOST_DEATH_GOLD},
		{"spawn_full_mana", WORLD_FLAG_SPAWN_FULL_MANA},
		{"allowed_pvp", WORLD_FLAG_ALLOWED_PVP},
		{"no_prepare_map", WORLD_FLAG_NO_PREPARE_MAP},
		{"no_multiplier", WORLD_FLAG_NO_MULTIPLIER},
		{"no_daytime", WORLD_FLAG_NO_DAYTIME},
		{"no_moneybag", WORLD_FLAG_NO_MONEYBAG},
	};

	for(const auto& [Key, Flag] : s_Flags)
		if(FlagsSet.hasSet(Key))
			m_Flags |= Flag;
}
