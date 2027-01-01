#include "bot_db.h"
#include <game/server/gamecontext.h>

namespace BotDb
{
	namespace
	{
		constexpr Db::EKind KIND_INFO = Db::KindOfTable("tw_bots_info");
		constexpr Db::EKind KIND_QUEST = Db::KindOfTable("tw_bots_quest");
		constexpr Db::EKind KIND_NPC = Db::KindOfTable("tw_bots_npc");
		constexpr Db::EKind KIND_MOBS = Db::KindOfTable("tw_bots_mobs");

		template <typename T, size_t N>
		void ParsePipedValues(const std::string& Raw, T(&aOut)[N])
		{
			static_assert(N == 5, "Current drop schema expects exactly 5 slots");
			if (Raw.empty())
				return;

			if constexpr (std::is_same_v<T, int>)
			{
				[[maybe_unused]] const int Read = std::sscanf(Raw.c_str(), "|%d|%d|%d|%d|%d|",
					&aOut[0], &aOut[1], &aOut[2], &aOut[3], &aOut[4]);
			}
			else if constexpr (std::is_same_v<T, float>)
			{
				[[maybe_unused]] const int Read = std::sscanf(Raw.c_str(), "|%f|%f|%f|%f|%f|",
					&aOut[0], &aOut[1], &aOut[2], &aOut[3], &aOut[4]);
			}
		}
	}

	void ReadDrops(Db::CResultSet& MobBots, MobBotInfo& MobBot)
	{
		for (int i = 0; i < MAX_DROPPED_FROM_MOBS; ++i)
		{
			char aColumn[32];
			str_format(aColumn, sizeof(aColumn), "it_drop_%d", i);
			MobBot.m_aDropItem[i] = MobBots.GetInt(aColumn);
		}

		ParsePipedValues(MobBots.GetString("it_drop_count"), MobBot.m_aValueItem);
		ParsePipedValues(MobBots.GetString("it_drop_chance"), MobBot.m_aRandomItem);
	}

	Db::CResultSet ListInfo()
	{
		return Db::Query(KIND_INFO, "SELECT * FROM tw_bots_info").Result();
	}

	Db::CResultSet ListQuestBots(int WorldID)
	{
		return Db::Query(KIND_QUEST, "SELECT * FROM tw_bots_quest WHERE WorldID = ?", Db::Bind(WorldID)).Result();
	}

	Db::CResultSet ListNpcBots(int WorldID)
	{
		return Db::Query(KIND_NPC, "SELECT * FROM tw_bots_npc WHERE WorldID = ?", Db::Bind(WorldID)).Result();
	}

	Db::CResultSet ListMobBots(int WorldID)
	{
		// Include aliases on legacy schemas so debug builds never read an unknown column.
		auto Columns = Db::Query(KIND_MOBS, "SELECT COUNT(*) AS Found FROM information_schema.columns "
			"WHERE table_schema=DATABASE() AND table_name='tw_bots_mobs' AND column_name IN ('Profile','Scale')").Result();
		const char *pSql = Columns.Ok() && Columns.GetInt("Found") == 2 ?
			"SELECT * FROM tw_bots_mobs WHERE WorldID = ?" :
			"SELECT *, '' AS Profile, 100 AS Scale FROM tw_bots_mobs WHERE WorldID = ?";
		return Db::Query(KIND_MOBS, pSql, Db::Bind(WorldID)).Result();
	}

	Db::CRequest FindByName(std::string_view Name)
	{
		return Db::Query(KIND_INFO, "SELECT ID FROM tw_bots_info WHERE Name = ?", Db::Bind(Name));
	}

	Db::CRequest SaveTeeInfo(int BotID, std::string_view Json)
	{
		return Db::Query(KIND_INFO, "UPDATE tw_bots_info SET JsonTeeInfo = ? WHERE ID = ?", Db::Bind(Json, BotID));
	}

	Db::CRequest Create(std::string_view Name, std::string_view Json)
	{
		return Db::Query(KIND_INFO, "INSERT INTO tw_bots_info (Name, JsonTeeInfo) VALUES (?, ?)", Db::Bind(Name, Json));
	}
}
