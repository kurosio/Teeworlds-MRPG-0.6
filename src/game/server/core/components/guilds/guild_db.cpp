#include "guild_db.h"

#include "guild_data.h"

#include <engine/server/links.h>
#include <components/houses/guild_house_data.h>

#include <base/system.h>

namespace GuildDb
{
	namespace
	{
		// Endpoints of the tables this file writes (resolved once, see Db::KindOfTable).
		constexpr Db::EKind KIND_GUILDS = Db::KindOfTable(TW_GUILDS_TABLE);
		constexpr Db::EKind KIND_GUILDS_HOUSES = Db::KindOfTable(TW_GUILDS_HOUSES);
		constexpr Db::EKind KIND_GUILDS_HISTORY = Db::KindOfTable(TW_GUILDS_HISTORY_TABLE);
		constexpr Db::EKind KIND_GUILDS_RANKS = Db::KindOfTable(TW_GUILDS_RANKS_TABLE);
		constexpr Db::EKind KIND_GUILDS_INVITES = Db::KindOfTable(TW_GUILDS_INVITES_TABLE);

		// Identifiers cannot be parameterized. Restrict the column to the schema's
		// fixed upgrade fields rather than trusting a caller-provided string.
		const char* UpgradeFieldName(std::string_view FieldName)
		{
			static constexpr std::array<std::string_view, 8> s_aFields
			{
				"AvailableSlots", "ChairLevel", "DecorationSlots", "QuestExperienceLevel",
				"QuestGoldLevel", "MobDropChanceLevel", "FarmGrowthLevel", "GuildExperienceLevel",
			};
			for(const auto Field : s_aFields)
			{
				if(Field == FieldName)
					return Field.data();
			}
			return "__invalid_upgrade_field__";
		}
	}

	// ---------------------------------------------------------------------------
	// tw_guilds
	// ---------------------------------------------------------------------------
	Db::CRequest ReadGuilds()
	{
		return Db::Query(KIND_GUILDS, "SELECT * FROM tw_guilds");
	}

	Db::CRequest ReadGuild(int GuildID)
	{
		return Db::Query(KIND_GUILDS, "SELECT * FROM tw_guilds WHERE ID = ?", Db::Bind(GuildID));
	}

	Db::CRequest FindGuildByName(std::string_view Name)
	{
		return Db::Query(KIND_GUILDS, "SELECT ID FROM tw_guilds WHERE Name = ?", Db::Bind(Name));
	}

	Db::CRequest FindCreateConflict(std::string_view Name, int LeaderUID)
	{
		return Db::Query(KIND_GUILDS,
			"SELECT EXISTS(SELECT 1 FROM tw_guilds WHERE Name = ?) AS NameTaken,"
			" EXISTS(SELECT 1 FROM tw_guilds WHERE LeaderUID = ?) AS LeaderTaken",
			Db::Bind(Name, LeaderUID));
	}

	Db::CRequest ReadNextGuildID()
	{
		return Db::Query(KIND_GUILDS, "SELECT COALESCE(MAX(ID), 0) + 1 AS NextID FROM tw_guilds", {});
	}

	Db::CRequest CreateGuild(int GuildID, std::string_view Name, int LeaderUID, std::string_view Members)
	{
		return Db::Query(KIND_GUILDS, "INSERT INTO tw_guilds (ID, Name, LeaderUID, Members) VALUES (?, ?, ?, ?)",
			Db::Bind(GuildID, Name, LeaderUID, Members));
	}

	Db::CRequest DeleteGuild(int GuildID)
	{
		return Db::Query(KIND_GUILDS, "DELETE FROM tw_guilds WHERE ID = ?", Db::Bind(GuildID));
	}

	Db::CRequest DeleteCreatedGuild(int GuildID, std::string_view Name, int LeaderUID)
	{
		const std::string NameText(Name);
		return Db::Transaction(KIND_GUILDS, [GuildID, NameText, LeaderUID](Db::CTransaction& Tx)
		{
			// Lock the row only when it still matches this request. A losing create
			// with the same candidate id does not match the winner's name and leader.
			auto Row = Tx.Execute("SELECT ID FROM tw_guilds WHERE ID = ? AND Name = ? AND LeaderUID = ? FOR UPDATE",
				Db::Bind(GuildID, NameText, LeaderUID));
			if(!Row.Ok())
				return false;
			if(!Row.HasRows())
				return true;

			auto Ranks = Tx.Execute("DELETE FROM tw_guilds_ranks WHERE GuildID = ?", Db::Bind(GuildID));
			if(!Ranks.Ok())
				return false;
			auto Guild = Tx.Execute("DELETE FROM tw_guilds WHERE ID = ? AND Name = ? AND LeaderUID = ?",
				Db::Bind(GuildID, NameText, LeaderUID));
			return Guild.Changed();
		});
	}

	Db::CRequest SaveUpgradeField(int GuildID, std::string_view FieldName, int Value)
	{
		const char* pField = UpgradeFieldName(FieldName);
		return Db::Query(KIND_GUILDS, fmt_default("UPDATE tw_guilds SET {} = ? WHERE ID = ?", pField),
			Db::Bind(Value, GuildID));
	}

	Db::CRequest UpgradeProgression(int GuildID, std::string_view FieldName, int ExpectedLevel, std::string_view Price,
		std::shared_ptr<std::string> pNewBank)
	{
		const char* pField = UpgradeFieldName(FieldName);
		const std::string PriceText(Price);
		return Db::Transaction(KIND_GUILDS, [GuildID, ExpectedLevel, PriceText, pNewBank, pField](Db::CTransaction& Tx)
		{
			// The row lock serializes two servers that try to sell the same level,
			// and the read gives the bank value the charge is based on.
			auto Row = Tx.Execute(fmt_default("SELECT Bank, {} FROM tw_guilds WHERE ID = ? FOR UPDATE", pField),
				Db::Bind(GuildID));
			if(!Row.Ok() || !Row.HasRows())
				return false;

			BigInt Bank = Row.GetBigInt("Bank");
			const BigInt Cost(PriceText);
			if(Bank < Cost)
				return false;

			Bank -= Cost;
			auto Updated = Tx.Execute(fmt_default("UPDATE tw_guilds SET {} = {} + 1, Bank = ? WHERE ID = ? AND {} = ?",
				pField, pField, pField),
				Db::Bind(Bank.to_string(), GuildID, ExpectedLevel));
			if(!Updated.Changed())
				return false;

			if(pNewBank)
				*pNewBank = Bank.to_string();
			return true;
		});
	}

	Db::CRequest SaveLevelAndExp(int GuildID, int Level, int Experience)
	{
		return Db::Query(KIND_GUILDS, "UPDATE tw_guilds SET Level = ?, Exp = ? WHERE ID = ?",
			Db::Bind(Level, Experience, GuildID));
	}

	Db::CRequest SaveLeaderUID(int GuildID, int LeaderUID)
	{
		return Db::Query(KIND_GUILDS, "UPDATE tw_guilds SET LeaderUID = ? WHERE ID = ?", Db::Bind(LeaderUID, GuildID));
	}

	Db::CRequest ChangeBank(int GuildID, std::string_view ExpectedBank, std::string_view Delta,
		std::shared_ptr<std::string> pNewBank, std::shared_ptr<bool> pApplied)
	{
		const std::string ExpectedText(ExpectedBank);
		const std::string DeltaText(Delta);
		return Db::Transaction(KIND_GUILDS, [GuildID, ExpectedText, DeltaText, pNewBank, pApplied](Db::CTransaction& Tx)
		{
			// Lock the row and compare it with the value the caller saw. Two servers
			// changing the bank at the same time therefore both apply: the second one
			// gets the new value back and retries its delta on top of it.
			auto Row = Tx.Execute("SELECT Bank FROM tw_guilds WHERE ID = ? FOR UPDATE", Db::Bind(GuildID));
			if(!Row.Ok() || !Row.HasRows())
				return false;

			const BigInt Bank = Row.GetBigInt("Bank");
			const BigInt Expected(ExpectedText);
			const BigInt DeltaValue(DeltaText);
			if(Bank == Expected)
			{
				const BigInt NewBank = Bank + DeltaValue;
				if(NewBank < 0)
				{
					if(pNewBank)
						*pNewBank = Bank.to_string();
					if(pApplied)
						*pApplied = false;
					return true;
				}

				if(NewBank != Bank)
				{
					auto Updated = Tx.Execute("UPDATE tw_guilds SET Bank = ? WHERE ID = ? AND Bank = ?",
						Db::Bind(NewBank.to_string(), GuildID, Bank.to_string()));
					if(!Updated.Changed())
						return false;
				}
				if(pNewBank)
					*pNewBank = NewBank.to_string();
				if(pApplied)
					*pApplied = true;
				return true;
			}

			// A timed-out attempt may already have committed this exact delta.
			if(Bank == Expected + DeltaValue)
			{
				if(pNewBank)
					*pNewBank = Bank.to_string();
				if(pApplied)
					*pApplied = true;
				return true;
			}

			// Another server changed the row. Return its value so the caller can
			// retry the same delta on top of the new bank.
			if(pNewBank)
				*pNewBank = Bank.to_string();
			if(pApplied)
				*pApplied = false;
			return true;
		});
	}

	Db::CRequest SaveLogFlag(int GuildID, int LogFlag)
	{
		return Db::Query(KIND_GUILDS, "UPDATE tw_guilds SET LogFlag = ? WHERE ID = ?", Db::Bind(LogFlag, GuildID));
	}

	Db::CRequest SavePvPEnabled(int GuildID, bool Enabled)
	{
		return Db::Query(KIND_GUILDS, "UPDATE tw_guilds SET PvPEnabled = ? WHERE ID = ?", Db::Bind(Enabled ? 1 : 0, GuildID));
	}

	Db::CRequest SaveDefaultRankAndMembers(int GuildID, int DefaultRankID, std::string_view Members)
	{
		// A member list is rebuilt often; the delay keeps the last write instead of
		// queueing every intermediate state.
		return Db::Query(KIND_GUILDS, "UPDATE tw_guilds SET DefaultRankID = ?, Members = ? WHERE ID = ?",
			Db::Bind(DefaultRankID, Members, GuildID), Db::SQueryOptions().Delay(300));
	}

	// ---------------------------------------------------------------------------
	// tw_guilds_ranks
	// ---------------------------------------------------------------------------
	Db::CRequest ReadRanks(int GuildID)
	{
		return Db::Query(KIND_GUILDS_RANKS, "SELECT * FROM tw_guilds_ranks WHERE GuildID = ? ORDER BY ID",
			Db::Bind(GuildID));
	}

	Db::CRequest ReadNextRankID()
	{
		return Db::Query(KIND_GUILDS_RANKS, "SELECT COALESCE(MAX(ID), 0) + 1 AS NextID FROM tw_guilds_ranks");
	}

	Db::CRequest CreateRank(int RankID, int64_t Rights, int GuildID, std::string_view Name)
	{
		return Db::Query(KIND_GUILDS_RANKS, "INSERT INTO tw_guilds_ranks (ID, Rights, GuildID, Name) VALUES (?, ?, ?, ?)",
			Db::Bind(RankID, Rights, GuildID, Name));
	}

	Db::CRequest SaveRankName(int RankID, std::string_view Name)
	{
		return Db::Query(KIND_GUILDS_RANKS, "UPDATE tw_guilds_ranks SET Name = ? WHERE ID = ?", Db::Bind(Name, RankID));
	}

	Db::CRequest SaveRankRights(int RankID, int64_t Rights)
	{
		return Db::Query(KIND_GUILDS_RANKS, "UPDATE tw_guilds_ranks SET Rights = ? WHERE ID = ?", Db::Bind(Rights, RankID));
	}

	Db::CRequest DeleteRank(int RankID)
	{
		return Db::Query(KIND_GUILDS_RANKS, "DELETE FROM tw_guilds_ranks WHERE ID = ?", Db::Bind(RankID));
	}

	Db::CRequest DeleteRanksOfGuild(int GuildID)
	{
		return Db::Query(KIND_GUILDS_RANKS, "DELETE FROM tw_guilds_ranks WHERE GuildID = ?", Db::Bind(GuildID));
	}

	// ---------------------------------------------------------------------------
	// tw_guilds_history
	// ---------------------------------------------------------------------------
	Db::CRequest AddHistoryEntry(int GuildID, std::string_view Text, std::string_view Timestamp)
	{
		return Db::Query(KIND_GUILDS_HISTORY, "INSERT INTO tw_guilds_history (GuildID, Text, Time) VALUES (?, ?, ?)",
			Db::Bind(GuildID, Text, Timestamp));
	}

	Db::CRequest ReadHistory(int GuildID, int Limit)
	{
		return Db::Query(KIND_GUILDS_HISTORY,
			"SELECT * FROM tw_guilds_history WHERE GuildID = ? ORDER BY ID DESC LIMIT ?", Db::Bind(GuildID, Limit));
	}

	Db::CRequest DeleteHistoryOfGuild(int GuildID)
	{
		return Db::Query(KIND_GUILDS_HISTORY, "DELETE FROM tw_guilds_history WHERE GuildID = ?", Db::Bind(GuildID));
	}

	// ---------------------------------------------------------------------------
	// tw_guilds_invites
	// ---------------------------------------------------------------------------
	Db::CRequest ReadInvites(int GuildID)
	{
		return Db::Query(KIND_GUILDS_INVITES, "SELECT * FROM tw_guilds_invites WHERE GuildID = ?",
			Db::Bind(GuildID));
	}

	Db::CRequest CreateInvite(int GuildID, int UserID)
	{
		return Db::Query(KIND_GUILDS_INVITES, "INSERT INTO tw_guilds_invites (GuildID, UserID) VALUES (?, ?)",
			Db::Bind(GuildID, UserID));
	}

	Db::CRequest DeleteInvite(int GuildID, int UserID)
	{
		return Db::Query(KIND_GUILDS_INVITES, "DELETE FROM tw_guilds_invites WHERE GuildID = ? AND UserID = ?",
			Db::Bind(GuildID, UserID));
	}

	Db::CRequest DeleteInvitesOfGuild(int GuildID)
	{
		return Db::Query(KIND_GUILDS_INVITES, "DELETE FROM tw_guilds_invites WHERE GuildID = ?", Db::Bind(GuildID));
	}

	// ---------------------------------------------------------------------------
	// tw_guilds_houses
	// ---------------------------------------------------------------------------
	Db::CRequest ReadHouses(int WorldID)
	{
		return Db::Query(KIND_GUILDS_HOUSES, "SELECT * FROM tw_guilds_houses WHERE WorldID = ?", Db::Bind(WorldID));
	}

	Db::CRequest SaveHouseRentDays(int64_t RentEndTimestamp, int HouseID)
	{
		return Links::SaveNumberMeta("guild_house", HouseID, "rent_end", RentEndTimestamp);
	}
}
