#ifndef GAME_SERVER_CORE_COMPONENTS_GUILDS_GUILD_DB_H
#define GAME_SERVER_CORE_COMPONENTS_GUILDS_GUILD_DB_H

#include <engine/server/db/db_async.h>

namespace GuildDb
{
	struct SMemberUpdate
	{
		int m_AccountID {};
		int m_RankID {};
		std::string m_Deposit {};
		bool m_RankChanged {};
		bool m_DepositChanged {};
		bool m_Joined {};
		bool m_Removed {};
	};

	// Creates the shared guild tables that may be missing on an older database.
	// Runs once at startup on the game thread; safe when two servers start together.
	bool InitSchema();

	// Runtime reads return requests so callers never block the game thread.
	// --- tw_guilds ----------------------------------------------------------
	Db::CRequest ReadGuilds();
	Db::CRequest ReadGuild(int GuildID);
	Db::CRequest FindGuildByName(std::string_view Name);
	// Says which unique index an insert can hit: the name or the leader.
	Db::CRequest FindCreateConflict(std::string_view Name, int LeaderUID);
	Db::CRequest ReadNextGuildID();
	Db::CRequest CreateGuild(int GuildID, std::string_view Name, int LeaderUID, std::string_view Members);
	Db::CRequest DeleteGuild(int GuildID);
	// Deletes the guild row and its ranks only when the row still belongs to
	// this creation. A missing row is a successful cleanup.
	Db::CRequest DeleteCreatedGuild(int GuildID, std::string_view Name, int LeaderUID);

	// The implementation maps the requested upgrade name to a fixed column allowlist.
	Db::CRequest SaveUpgradeField(int GuildID, std::string_view FieldName, int Value);

	// Charges the guild bank and raises one progression level in one transaction.
	// It commits only while the level is still the expected one and the bank
	// covers the price, so two servers cannot sell the same level twice. The new
	// bank value is written to pNewBank when the transaction commits.
	Db::CRequest UpgradeProgression(int GuildID, std::string_view FieldName, int ExpectedLevel, std::string_view Price,
		std::shared_ptr<std::string> pNewBank);
	Db::CRequest SaveLevelAndExp(int GuildID, int Level, int Experience);
	Db::CRequest SaveLeaderUID(int GuildID, int LeaderUID);
	// Adds a signed amount to the stored bank under the same row lock as the
	// progression transaction. OpID identifies one logical operation: it is
	// stored with the new balance in the same transaction, so a retry or
	// readback with the same OpID never applies Delta twice, independent of the
	// current balance. ExpectedBank only makes the first application wait for a
	// settled row: a different bank value means another server changed the row,
	// and the caller retries the same operation with the returned value.
	// Operation IDs are pruned only after the retry limit, the confirmation
	// delay and the SQL timeout margin, so no server can still check a deleted ID.
	// pNewBank receives the row's bank value and pApplied says whether Delta is
	// part of it. A negative result is reported as not applied.
	Db::CRequest ChangeBank(int GuildID, std::string_view OpID, std::string_view ExpectedBank, std::string_view Delta,
		std::shared_ptr<std::string> pNewBank, std::shared_ptr<bool> pApplied);
	Db::CRequest SaveLogFlag(int GuildID, int LogFlag);
	Db::CRequest SavePvPEnabled(int GuildID, bool Enabled);
	// Applies only the changed fields of each listed member inside one locked
	// guild row. A join adds a missing member only, and an update changes an
	// existing member only, so a stale update cannot recreate a kicked member.
	Db::CRequest SaveMemberChanges(int GuildID, int DefaultRankID, std::vector<SMemberUpdate> Changes);

	// --- tw_guilds_bank_ops -------------------------------------------------
	Db::CRequest HasBankOp(int GuildID, std::string_view OpID);
	Db::CRequest DeleteBankOpsOfGuild(int GuildID);

	// --- tw_guilds_ranks ----------------------------------------------------
	Db::CRequest ReadRanks(int GuildID);
	// Finds the ranks of this guild whose id or name matches the insert that
	// may have committed before its error arrived.
	Db::CRequest FindRank(int GuildID, int RankID, std::string_view Name);
	Db::CRequest ReadNextRankID();
	Db::CRequest CreateRank(int RankID, int64_t Rights, int GuildID, std::string_view Name);
	Db::CRequest SaveRankName(int RankID, std::string_view Name);
	Db::CRequest SaveRankRights(int RankID, int64_t Rights);
	Db::CRequest DeleteRank(int RankID);
	Db::CRequest DeleteRanksOfGuild(int GuildID);

	// --- tw_guilds_history --------------------------------------------------
	Db::CRequest AddHistoryEntry(int GuildID, std::string_view Text, std::string_view Timestamp);
	Db::CRequest ReadHistory(int GuildID, int Limit);
	Db::CRequest DeleteHistoryOfGuild(int GuildID);

	// --- tw_guilds_invites --------------------------------------------------
	Db::CRequest ReadInvites(int GuildID);
	Db::CRequest CreateInvite(int GuildID, int UserID);
	Db::CRequest DeleteInvite(int GuildID, int UserID);
	Db::CRequest DeleteInvitesOfGuild(int GuildID);

	// --- tw_guilds_houses ---------------------------------------------------
	Db::CRequest ReadHouses(int WorldID);
	Db::CRequest SaveHouseRentDays(int64_t RentEndTimestamp, int HouseID);
}

#endif // GAME_SERVER_COMPONENT_GUILDS_GUILD_DB_H
