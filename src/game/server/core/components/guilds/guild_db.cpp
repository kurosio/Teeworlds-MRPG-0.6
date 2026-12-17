#include "guild_db.h"

#include "guild_data.h"

#include <engine/server/links.h>
#include <components/houses/guild_house_data.h>

#include <base/system.h>
#include <teeother/tools/nlohmann_json.h>

#include <chrono>
#include <map>
#include <set>
#include <thread>

namespace GuildDb
{
	namespace
	{
		// Endpoints of the tables this file writes (resolved once, see Db::KindOfTable).
		constexpr Db::EKind KIND_GUILDS = Db::KindOfTable(TW_GUILDS_TABLE);
		constexpr Db::EKind KIND_GUILDS_BANK_OPS = Db::KindOfTable(TW_GUILDS_BANK_OPS_TABLE);
		// Pending retries can repeat for as long as the server runs. Operation IDs
		// are kept by age; this window is far longer than any retry wait.
		constexpr int s_BankOpRetentionDays = 30;
		constexpr int s_SchemaCreateAttempts = 3;
		constexpr int s_MySqlTableExistsError = 1050;
		constexpr int s_MySqlDuplicateColumnError = 1060;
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

		bool ApplyMemberChanges(const std::string& Current, const std::vector<SMemberUpdate>& Changes, std::string& Result)
		{
			try
			{
				nlohmann::json Json = Current.empty() ? nlohmann::json::object() : nlohmann::json::parse(Current);
				if(!Json.is_object())
					return false;
				if(!Json.contains("members"))
					Json["members"] = nlohmann::json::array();
				else if(!Json["members"].is_array())
					return false;

				std::map<int, const SMemberUpdate*> ByAccount;
				for(const auto& Change : Changes)
					ByAccount[Change.m_AccountID] = &Change;

				std::set<int> Applied;
				nlohmann::json Merged = nlohmann::json::array();
				for(const auto& Member : Json["members"])
				{
					if(!Member.is_object())
						return false;
					const int AccountID = Member.value("id", -1);
					const auto It = ByAccount.find(AccountID);
					if(It == ByAccount.end())
					{
						Merged.push_back(Member);
						continue;
					}
					const SMemberUpdate& Change = *It->second;
					if(Change.m_Removed)
						continue;

					nlohmann::json Updated = Member;
					if(Change.m_RankChanged)
						Updated["rank_id"] = Change.m_RankID;
					if(Change.m_DepositChanged)
						Updated["deposit"] = Change.m_Deposit;
					Merged.push_back(std::move(Updated));
					Applied.insert(AccountID);
				}
				for(const auto& Change : Changes)
				{
					if(Change.m_Removed || Applied.contains(Change.m_AccountID))
						continue;
					nlohmann::json Member;
					Member["id"] = Change.m_AccountID;
					Member["rank_id"] = Change.m_RankID;
					Member["deposit"] = Change.m_Deposit;
					Merged.push_back(std::move(Member));
					Applied.insert(Change.m_AccountID);
				}
				Json["members"] = std::move(Merged);
				Result = Json.dump();
				return true;
			}
			catch(const std::exception&)
			{
				return false;
			}
		}

		bool RunSchemaQuery(const char* pSql, int IgnoredErrorCode, const char* pWhat)
		{
			for(int Attempt = 0; Attempt < s_SchemaCreateAttempts; ++Attempt)
			{
				auto Result = Db::Query(KIND_GUILDS_BANK_OPS, pSql).Result();
				if(Result.Ok() || (IgnoredErrorCode != 0 && Result.Error().m_Code == IgnoredErrorCode))
					return true;

				const bool Retryable = Db::IsDeadlockError(Result.Error().m_Code, Result.Error().m_SqlState) ||
					Db::IsLockWaitTimeoutError(Result.Error().m_Code, Result.Error().m_SqlState);
				if(!Retryable || Attempt + 1 >= s_SchemaCreateAttempts)
				{
					dbg_msg("guild", "failed to initialize the %s: %s", pWhat, Result.Error().ToString().c_str());
					return false;
				}
				std::this_thread::sleep_for(std::chrono::milliseconds(100));
			}
			return false;
		}
	}

	bool InitSchema()
	{
		const char* pCreateSql =
			"CREATE TABLE IF NOT EXISTS `tw_guilds_bank_ops` ("
			"`ID` bigint(20) NOT NULL AUTO_INCREMENT,"
			"`GuildID` int(11) NOT NULL,"
			"`OpID` varchar(64) NOT NULL,"
			"`CreatedAt` timestamp NOT NULL DEFAULT CURRENT_TIMESTAMP,"
			"PRIMARY KEY (`ID`),"
			"UNIQUE KEY `UQ_GuildBankOp` (`GuildID`,`OpID`)"
				") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_general_ci";
		if(!RunSchemaQuery(pCreateSql, s_MySqlTableExistsError, "guild bank operation table"))
			return false;

		// Older databases have the table without CreatedAt. Adding it is safe to
		// repeat: the new table or a second server reports a duplicate column.
		const char* pAlterSql =
			"ALTER TABLE `tw_guilds_bank_ops` "
			"ADD COLUMN `CreatedAt` timestamp NOT NULL DEFAULT CURRENT_TIMESTAMP";
		return RunSchemaQuery(pAlterSql, s_MySqlDuplicateColumnError, "guild bank operation timestamp");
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

	Db::CRequest ChangeBank(int GuildID, std::string_view OpID, std::string_view ExpectedBank, std::string_view Delta,
		std::vector<std::string> PendingOpIDs, std::shared_ptr<std::string> pNewBank, std::shared_ptr<bool> pApplied)
	{
		const std::string OpIDText(OpID);
		const std::string ExpectedText(ExpectedBank);
		const std::string DeltaText(Delta);
		std::string TrimSql = fmt_default(
			"DELETE FROM tw_guilds_bank_ops WHERE GuildID = ? AND CreatedAt < NOW() - INTERVAL {} DAY",
			s_BankOpRetentionDays);
		if(!PendingOpIDs.empty())
		{
			std::string Placeholders;
			for(size_t i = 0; i < PendingOpIDs.size(); ++i)
				Placeholders += i == 0 ? "?" : ", ?";
			TrimSql += fmt_default(" AND OpID NOT IN ({})", Placeholders);
		}
		return Db::Transaction(KIND_GUILDS, [GuildID, OpIDText, ExpectedText, DeltaText, TrimSql,
			PendingOpIDs = std::move(PendingOpIDs), pNewBank, pApplied](Db::CTransaction& Tx)
		{
			// Lock the guild row first. Every bank change for this guild takes this
			// lock before reading the operation table, so two servers serialize and
			// the operation row commits together with the new balance.
			auto Row = Tx.Execute("SELECT Bank FROM tw_guilds WHERE ID = ? FOR UPDATE", Db::Bind(GuildID));
			if(!Row.Ok() || !Row.HasRows())
				return false;

			const BigInt Bank = Row.GetBigInt("Bank");

			// A retry must not apply the same operation twice. The operation ID is
			// independent of the current balance and of other servers' changes.
			auto AppliedOp = Tx.Execute("SELECT ID FROM tw_guilds_bank_ops WHERE GuildID = ? AND OpID = ? FOR UPDATE",
				Db::Bind(GuildID, OpIDText));
			if(!AppliedOp.Ok())
				return false;
			if(AppliedOp.HasRows())
			{
				if(pNewBank)
					*pNewBank = Bank.to_string();
				if(pApplied)
					*pApplied = true;
				return true;
			}

			const BigInt Expected(ExpectedText);
			const BigInt DeltaValue(DeltaText);
			if(Bank != Expected)
			{
				// Another server changed the row. Return its value so the caller
				// retries this same operation on top of the new bank.
				if(pNewBank)
					*pNewBank = Bank.to_string();
				if(pApplied)
					*pApplied = false;
				return true;
			}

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

			auto RecordedOp = Tx.Execute("INSERT INTO tw_guilds_bank_ops (GuildID, OpID) VALUES (?, ?)",
				Db::Bind(GuildID, OpIDText));
			if(!RecordedOp.Ok())
				return false;

			// Keep the table small by deleting old operations of this guild, but
			// never one this server still has pending.
			Db::CBindings TrimBind = Db::Bind(GuildID);
			for(const auto& PendingOpID : PendingOpIDs)
				TrimBind.Add(PendingOpID);
			auto Trimmed = Tx.Execute(TrimSql, TrimBind);
			if(!Trimmed.Ok())
				return false;

			if(pNewBank)
				*pNewBank = NewBank.to_string();
			if(pApplied)
				*pApplied = true;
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

	Db::CRequest SaveMemberChanges(int GuildID, int DefaultRankID, std::vector<SMemberUpdate> Changes)
	{
		// The delay keeps the last write instead of queueing every intermediate state.
		return Db::Transaction(KIND_GUILDS, [GuildID, DefaultRankID, Changes = std::move(Changes)](Db::CTransaction& Tx)
		{
			// Lock the guild row first. A change from another server is read back
			// and preserved when only this server's changed members are applied.
			auto Row = Tx.Execute("SELECT COALESCE(Members, '') AS Members FROM tw_guilds WHERE ID = ? FOR UPDATE",
				Db::Bind(GuildID));
			if(!Row.Ok())
				return false;
			if(!Row.HasRows())
				return true;

			std::string Merged;
			if(!ApplyMemberChanges(Row.GetString("Members"), Changes, Merged))
				return false;

			auto Updated = Tx.Execute("UPDATE tw_guilds SET DefaultRankID = ?, Members = ? WHERE ID = ?",
				Db::Bind(DefaultRankID, Merged, GuildID));
			return Updated.Ok();
		}, Db::SQueryOptions().Delay(300));
	}

	// ---------------------------------------------------------------------------
	// tw_guilds_bank_ops
	// ---------------------------------------------------------------------------
	Db::CRequest DeleteBankOpsOfGuild(int GuildID)
	{
		return Db::Query(KIND_GUILDS_BANK_OPS, "DELETE FROM tw_guilds_bank_ops WHERE GuildID = ?", Db::Bind(GuildID));
	}

	// ---------------------------------------------------------------------------
	// tw_guilds_ranks
	// ---------------------------------------------------------------------------
	Db::CRequest ReadRanks(int GuildID)
	{
		return Db::Query(KIND_GUILDS_RANKS, "SELECT * FROM tw_guilds_ranks WHERE GuildID = ? ORDER BY ID",
			Db::Bind(GuildID));
	}

	Db::CRequest FindRank(int GuildID, int RankID, std::string_view Name)
	{
		return Db::Query(KIND_GUILDS_RANKS,
			"SELECT ID, Name, Rights FROM tw_guilds_ranks WHERE GuildID = ? AND (ID = ? OR Name = ?)",
			Db::Bind(GuildID, RankID, Name));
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
