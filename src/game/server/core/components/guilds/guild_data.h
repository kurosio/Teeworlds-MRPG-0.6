/* (c) Magnus Auvinen. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at teeworlds.com.                */
#ifndef GAME_SERVER_CORE_COMPONENTS_GUILDS_GUILD_DATA_H
#define GAME_SERVER_CORE_COMPONENTS_GUILDS_GUILD_DATA_H

#include <engine/server/db/db_async.h>

#include <deque>
#include <functional>
#include <set>

class CGS;
class CGuildHouse;

#define TW_GUILDS_TABLE "tw_guilds"
#define TW_GUILDS_BANK_OPS_TABLE "tw_guilds_bank_ops"
#define TW_GUILDS_RANKS_TABLE "tw_guilds_ranks"
#define TW_GUILDS_HISTORY_TABLE "tw_guilds_history"
#define TW_GUILDS_INVITES_TABLE "tw_guilds_invites"

// An asynchronous answer runs on the game thread after its owner may already be
// gone. Every owner keeps one lifetime node; a callback holds a weak reference
// and stops when the node was released, or when its owner marked it dead.
struct SGuildAsyncLifetime
{
	bool m_Alive { true };

	// True while the owner still exists and has not marked itself dead.
	static bool Alive(const std::weak_ptr<SGuildAsyncLifetime>& Lifetime)
	{
		const auto pLifetime = Lifetime.lock();
		return pLifetime && pLifetime->m_Alive;
	}
};

// Every asynchronous retry in the guild code uses this one cadence: a few quick
// tries catch a row that is still committing, then the same work keeps trying
// slowly. Work is never dropped silently.
struct SGuildRetry
{
	static constexpr int FAST_TRIES = 5;
	static constexpr int FAST_SECONDS = 1;
	static constexpr int SLOW_SECONDS = 30;

	int m_Attempts {};
	int64_t m_NextTryTick {};

	bool Due(int64_t Tick) const { return Tick >= m_NextTryTick; }
	void Start(int64_t Tick) { m_Attempts = 0; m_NextTryTick = Tick; }
			void StartIn(int64_t Tick, int64_t TickSpeed, int Seconds)
		{
			Start(Tick + TickSpeed * Seconds);
		}

	void Fail(int64_t Tick, int64_t TickSpeed)
	{
		++m_Attempts;
		const int Seconds = m_Attempts > FAST_TRIES ? SLOW_SECONDS : FAST_SECONDS;
		m_NextTryTick = Tick + TickSpeed * Seconds;
	}

	// The first failure and the first slow try are the only ones worth a log line.
	bool ShouldLog() const { return m_Attempts == 1 || m_Attempts == FAST_TRIES + 1; }
};

// A guild read that runs in the background. It retries a failed read, and drops
// the answer of a guild that is gone or of a request that a newer start replaced.
// Each owner (history, invites) has one and supplies the query and the rows.
class CGuildAsyncRead
{
public:
	CGuildAsyncRead() = default;
	~CGuildAsyncRead() { m_Request.Cancel(); }

	void Load(int GuildID, const char* pWhat, std::weak_ptr<SGuildAsyncLifetime> Lifetime,
		std::function<Db::CRequest()> Query, std::function<void(Db::CResultSet&)> Consume);
	void Tick();

private:
	void Start();

	Db::CRequest m_Request {};
	std::function<Db::CRequest()> m_Query {};
	std::function<void(Db::CResultSet&)> m_Consume {};
	std::weak_ptr<SGuildAsyncLifetime> m_Lifetime {};
	SGuildRetry m_Retry {};
	uint64_t m_Generation {};
	int m_GuildID {};
	const char* m_pWhat {};
	bool m_Pending {};
	bool m_InFlight {};
};

// Forward declaration and alias
using GuildIdentifier = int;
using GuildRankIdentifier = int;

// Enum for various guild limits and default values
enum GuildMisc
{
	GUILD_MAX_SLOTS = 20,                  // Max number of members in a guild
	GUILD_RANKS_MAX_COUNT = 5,             // Max number of ranks in a guild
	GUILD_LOGS_MAX_COUNT = 50,             // Max number of log entries for a guild
	GUILD_NEW_UPGRADE_SLOTS = 2,           // New guilds start with 2 additional slots
	GUILD_NEW_UPGRADE_CHAIR = 1,           // New guilds start with 1 chair upgrade
	GUILD_NEW_UPGRADE_DECORATION_SLOT = 5, // New guilds start with 5 decoration slots
	GUILD_RENT_DAYS_DEFAULT = 3,           // Default rent duration for a guild
};

// A bank operation retries for at most this long. After that the operation ID is
// checked in the database before any decision is made.
inline constexpr int GUILD_BANK_RETRY_MAX_SECONDS = 24 * 60 * 60;
// Wait longer than the maximum SQL timeout of 10 minutes after the retry limit
// before reading the operation row. A late commit cannot appear after this wait.
inline constexpr int GUILD_BANK_CONFIRM_DELAY_SECONDS = 60 * 60;
// Operation IDs outlive the retry limit, the confirmation delay and the SQL
// timeout margin, so a row cannot be pruned before its final check.
inline constexpr int GUILD_BANK_OP_RETENTION_SECONDS =
	GUILD_BANK_RETRY_MAX_SECONDS + GUILD_BANK_CONFIRM_DELAY_SECONDS + 60 * 60;

// The rank every guild is created with
inline constexpr const char* DEFAULT_GUILD_RANK_NAME = "Newbie";

// Enum for results of guild-related operations
enum class GuildResult : int
{
	BUY_HOUSE_ALREADY_HAVE,              // Guild already owns a house
	BUY_HOUSE_UNAVAILABLE,               // House is unavailable for purchase
	BUY_HOUSE_ALREADY_PURCHASED,         // House is already purchased
	BUY_HOUSE_NOT_ENOUGH_GOLD,           // Not enough gold to buy house
	SET_LEADER_PLAYER_ALREADY_LEADER,    // Player is already the guild leader
	SET_LEADER_NON_GUILD_PLAYER,         // Player is not a member of the guild
	SUCCESSFUL,                          // Operation successful

	RANK_ADD_LIMIT_HAS_REACHED,          // Cannot add more ranks, limit reached
	RANK_ADD_ALREADY_EXISTS,             // Rank already exists
	RANK_REMOVE_IS_DEFAULT,              // Cannot remove default rank
	RANK_REMOVE_DOES_NOT_EXIST,          // Rank does not exist
	RANK_RENAME_ALREADY_NAME_EXISTS,     // Rank name already exists
	RANK_WRONG_NUMBER_OF_CHAR_IN_NAME,   // Invalid rank name length
	RANK_SUCCESSFUL,                     // Rank operation successful

	MEMBER_JOIN_ALREADY_IN_GUILD,        // Member is already in the guild
	MEMBER_KICK_DOES_NOT_EXIST,          // Member does not exist
	MEMBER_KICK_IS_OWNER,                // Cannot kick guild leader
	MEMBER_REQUEST_ALREADY_SEND,         // Request to join has already been sent
	MEMBER_NO_AVAILABLE_SLOTS,           // No slots available in guild
	MEMBER_UNDEFINED_ERROR,              // Undefined error during member operation
	MEMBER_SUCCESSFUL                    // Member operation successful
};

// Fields of one guild member changed by a local operation.
enum GuildMemberChange
{
	GUILD_MEMBER_CHANGE_RANK = 1 << 0,
	GUILD_MEMBER_CHANGE_DEPOSIT = 1 << 1,
	GUILD_MEMBER_CHANGE_JOIN = 1 << 2,
};

// Enum for guild upgrade types
enum class GuildUpgrade : size_t
{
	AvailableSlots = 0,                  // Upgrade for additional member slots
	NumGuildUpgr,                        // Total number of guild upgrades

	ChairLevel = 1,                      // Upgrade for house chair experience
	DecorationSlots = 3,                 // Upgrade additional decoration slots
};

// Guild-wide progression tracks (stored in tw_guilds).
enum class GuildProgression : size_t
{
	QuestExperience = 4,
	QuestGold = 5,
	MobDropChance = 6,
	FarmGrowth = 7,
	GuildExperience = 8,
};

inline constexpr int GUILD_PROGRESSION_MAX_LEVEL = 4;
inline constexpr int GUILD_PROGRESSION_PERCENT_PER_LEVEL = 5;
inline constexpr int GUILD_FARM_RESPAWN_SECONDS = 20;
inline constexpr int GUILD_FARM_RESPAWN_REDUCTION_PER_LEVEL = 2;

struct GuildProgressionInfo
{
	GuildProgression Type;
	const char* Name;
	const char* Branch;
};

inline constexpr std::array<GuildProgressionInfo, 5> s_aGuildProgressions
{ {
	{ GuildProgression::QuestExperience, "More experience from quests", "Money & progress" },
	{ GuildProgression::QuestGold, "More gold from quests", "Money & progress" },
	{ GuildProgression::MobDropChance, "Better chance for drops from mobs", "Money & progress" },
	{ GuildProgression::FarmGrowth, "More farm growth speed", "Guild life" },
	{ GuildProgression::GuildExperience, "More guild experience gain", "Guild life" },
} };

inline const GuildProgressionInfo* FindGuildProgression(GuildProgression Type)
{
	for(const auto& Info : s_aGuildProgressions)
	{
		if(Info.Type == Type)
			return &Info;
	}
	return nullptr;
}

// Flags for tracking guild activity logs
enum GuildActivityLogFlags
{
	LOGFLAG_MEMBERS_CHANGES = 1 << 0,    // Log member changes
	LOGFLAG_HOUSE_MAIN_CHANGES = 1 << 1, // Log main house changes
	LOGFLAG_HOUSE_DOORS_CHANGES = 1 << 2,// Log house doors changes
	LOGFLAG_HOUSE_DECORATIONS_CHANGES = 1 << 3,// Log house decoration changes
	LOGFLAG_UPGRADES_CHANGES = 1 << 4,   // Log upgrade changes
	LOGFLAG_RANKS_CHANGES = 1 << 5,      // Log rank changes
	LOGFLAG_BANK_CHANGES = 1 << 6,       // Log bank changes
	LOGFLAG_GUILD_MAIN_CHANGES = 1 << 7, // Log main guild info changes

	LOGFLAG_GUILD_FULL = LOGFLAG_MEMBERS_CHANGES | LOGFLAG_HOUSE_MAIN_CHANGES
	| LOGFLAG_HOUSE_DOORS_CHANGES | LOGFLAG_HOUSE_DECORATIONS_CHANGES
	| LOGFLAG_UPGRADES_CHANGES | LOGFLAG_RANKS_CHANGES | LOGFLAG_BANK_CHANGES
	| LOGFLAG_GUILD_MAIN_CHANGES         // Log all guild activities
};

// enum for guild right rank settings
enum GuildRankRights
{
	RANKFLAG_RIGHT_DEFAULT = 0,
	RANKFLAG_RIGHT_WITHDRAW_GOLD = 1 << 0,
	RANKFLAG_RIGHT_KICK_MEMBERS = 1 << 1,
	RANKFLAG_RIGHT_ACCEPT_DENY_MEMBERS = 1 << 2,
	RANKFLAG_RIGHT_HOUSE_BUY = 1 << 3,
	RANKFLAG_RIGHT_HOUSE_SELL = 1 << 4,
	RANKFLAG_RIGHT_HOUSE_RENT = 1 << 5,
	RANKFLAG_RIGHT_HOUSE_DOORS = 1 << 6,
	RANKFLAG_RIGHT_HOUSE_FARMS = 1 << 7,
	RANKFLAG_RIGHT_HOUSE_VISITORS = 1 << 8,
	RANKFLAG_RIGHT_HOUSE_DECORATIONS = 1 << 9,
	RANKFLAG_RIGHT_HOUSE_UPGRADES = 1 << 10,
	RANKFLAG_RIGHT_GUILD_PROGRESSION = 1 << 11,
	RANKFLAG_RIGHT_FULL = RANKFLAG_RIGHT_WITHDRAW_GOLD | RANKFLAG_RIGHT_KICK_MEMBERS | RANKFLAG_RIGHT_ACCEPT_DENY_MEMBERS
	| RANKFLAG_RIGHT_HOUSE_BUY | RANKFLAG_RIGHT_HOUSE_SELL | RANKFLAG_RIGHT_HOUSE_RENT | RANKFLAG_RIGHT_HOUSE_DOORS
	| RANKFLAG_RIGHT_HOUSE_FARMS | RANKFLAG_RIGHT_HOUSE_VISITORS | RANKFLAG_RIGHT_HOUSE_DECORATIONS
	| RANKFLAG_RIGHT_HOUSE_UPGRADES | RANKFLAG_RIGHT_GUILD_PROGRESSION
};

struct GuildRankRightInfo
{
	int64_t Flag;
	const char* Name;
	bool IsHouse;
};

inline constexpr std::array<GuildRankRightInfo, 12> s_aGuildRankRights
{ {
	{ RANKFLAG_RIGHT_WITHDRAW_GOLD, "Withdraw gold from the bank", false },
	{ RANKFLAG_RIGHT_KICK_MEMBERS, "Kick members from the guild", false },
	{ RANKFLAG_RIGHT_ACCEPT_DENY_MEMBERS, "Accept/deny membership requests", false },
	{ RANKFLAG_RIGHT_HOUSE_BUY, "Can buy a house", true },
	{ RANKFLAG_RIGHT_HOUSE_SELL, "Can sell a house", true },
	{ RANKFLAG_RIGHT_HOUSE_RENT, "Extend house rent", true },
	{ RANKFLAG_RIGHT_HOUSE_DOORS, "Manage house doors", true },
	{ RANKFLAG_RIGHT_HOUSE_FARMS, "Manage house farms", true },
	{ RANKFLAG_RIGHT_HOUSE_VISITORS, "Manage house visitors", true },
	{ RANKFLAG_RIGHT_HOUSE_DECORATIONS, "Manage house decorations", true },
	{ RANKFLAG_RIGHT_HOUSE_UPGRADES, "Upgrade & Improve house", true },
	{ RANKFLAG_RIGHT_GUILD_PROGRESSION, "Upgrade guild progression", false }
} };

class CGuild : public MultiworldIdentifiableData< std::deque < CGuild* > >
{
	friend class CGuildHouse;

public:
	CGS* GS() const;

	/* -------------------------------------
	 * Bank impl
	 * ------------------------------------- */
	class CBank
	{
		struct SDelta
		{
			BigInt m_Delta {};
			std::string m_OpID {};
			int64_t m_RetryDeadline {};
			std::function<void()> m_OnFailed {};
		};

		CGS* GS() const;
		CGuild* m_pGuild {};
		BigInt m_Value {};
		BigInt m_Confirmed {};
		BigInt m_ProgressionCost {};
		std::deque<SDelta> m_PendingDeltas {};
		std::deque<std::function<void()>> m_PendingProgressions {};
		Db::CRequest m_ChangeRequest {};
		Db::CRequest m_ConfirmRequest {};
		SGuildRetry m_ChangeRetry {};
		SGuildRetry m_ConfirmRetry {};
		uint64_t m_StateVersion {};
		BigInt m_InFlightDelta {};
		bool m_ChangeInFlight {};
		bool m_ChangeRetryPending {};
		bool m_ConfirmPending {};
		bool m_ConfirmInFlight {};
		bool m_ProgressionInFlight {};
		bool m_NeedsReconcile {};

	public:
		CBank(const BigInt& Value, CGuild* pGuild)
			: m_pGuild(pGuild), m_Value(Value), m_Confirmed(Value) {}
		~CBank() { m_ChangeRequest.Cancel(); m_ConfirmRequest.Cancel(); }

		const BigInt& Get() const { return m_Value; }
		uint64_t GetStateVersion() const { return m_StateVersion; }
		BigInt GetAvailable() const;
		void SetValue(const BigInt& Value);

		void Add(const BigInt& Value);
		[[nodiscard]] bool Spend(const BigInt& Value, std::function<void()> OnFailed = {});
		[[nodiscard]] bool ReserveProgression(const BigInt& Cost);
		bool IsProgressionBusy() const { return m_ProgressionInFlight || !m_PendingProgressions.empty(); }
		void QueueProgression(std::function<void()> Start);
		void CompleteProgression(bool Success, const BigInt& NewBank, bool Reconcile = false);
		void TickRetry();

	private:
		bool IsExpired(const SDelta& Pending) const;
		void QueueDelta(const BigInt& Delta, std::function<void()> OnFailed = {});
		void SendNextDelta();
		void StartExpiryConfirm();
		void StartConfirmCheck();
		void RunNextProgression();
		void Recalculate();
	};

	/* -------------------------------------
	 * Logger impl
	 * ------------------------------------- */
	struct LogData
	{
		std::string m_Text {};
		std::string m_Time {};
	};

	using LogContainer = std::deque<LogData>;
	class CLogEntry
	{
		CGuild* m_pGuild {};
		int64_t m_Logflag {};
		LogContainer m_aLogs {};
		CGuildAsyncRead m_Read {};

	public:
		CLogEntry() = delete;
		CLogEntry(CGuild* pGuild, int64_t Logflag);

		void LoadFromDatabaseAsync();
		void TickLoadRetry();
		void SetLogFlag(int64_t Logflag) { m_Logflag = Logflag < 0 ? (int64_t)LOGFLAG_GUILD_FULL : Logflag; }
		const LogContainer& GetContainer() const { return m_aLogs; }
		bool IsActivityFlagSet(int64_t Flag) const;

		void SetActivityFlag(int64_t Flag);
		void Add(int64_t LogFlag, const char* pBuffer, ...);
	};

	/* -------------------------------------
	 * Ranks impl
	 * ------------------------------------- */
	class CRank
	{
		CGS* GS() const;
		GuildRankIdentifier m_ID {};
		std::string m_Rank {};
		int64_t m_Rights {};
		CGuild* m_pGuild {};

	public:
		CRank() = delete;
		CRank(GuildRankIdentifier RID, std::string&& Rank, int64_t Rights, CGuild* pGuild);

		GuildRankIdentifier GetID() const { return m_ID; }
		const char* GetName() const { return m_Rank.c_str(); }
		int64_t GetRights() const { return m_Rights; }
		bool HasRight(int64_t Right) const { return (m_Rights & Right) != 0; }

		[[nodiscard]] GuildResult Rename(std::string NewRank);
		void ToggleRight(int64_t Right);
	};

	using RankContainer = std::deque<class CRank*>;
	class CRanksManager
	{
		using RankCreateCallback = std::function<void(bool, GuildRankIdentifier, const std::string&, int64_t)>;
		struct SRankCheck
		{
			std::string m_Rank {};
			GuildRankIdentifier m_RankID {};
			int m_ClientID {};
			SGuildRetry m_Retry {};
			Db::CRequest m_Request {};
			int m_MissingChecks {};
			bool m_InFlight {};
			RankCreateCallback m_OnCreated {};
		};
		CGS* GS() const;
		CRank* m_pDefaultRank {};
		std::deque<class CRank*> m_aRanks {};
		CGuild* m_pGuild {};
		Db::CRequest m_LoadRequest {};
		uint64_t m_LoadGeneration {};
		std::set<std::string> m_PendingRankNames {};
		std::deque<std::shared_ptr<SRankCheck>> m_PendingRankChecks {};

	public:
		CRanksManager() = delete;
		CRanksManager(CGuild* pGuild);
		~CRanksManager();

		std::deque<class CRank*>& GetContainer() { return m_aRanks; }
		CRank* Get(const std::string& Rank) const;
		CRank* Get(GuildRankIdentifier ID) const;
		CRank* GetDefaultRank() const { return m_pDefaultRank; }

		void Add(const std::string& Rank, int ClientID = -1);
		[[nodiscard]] GuildResult Remove(const std::string& Rank);
		void UpdateDefaultRank();
		void TickRankCheckRetry();
		void ReloadFromDatabaseAsync(GuildRankIdentifier DefaultID, std::string MembersJson,
			std::function<void(bool)> Callback);

	private:
		void AddRank(const std::string& Rank, int ClientID, int Attempts, RankCreateCallback OnCreated = {});
		void FailRankAdd(const std::string& Rank, int ClientID, const RankCreateCallback& OnCreated);
		void FinishRankAdd(const std::string& Rank, int ClientID, GuildResult Result, const char* pDisplayRank = nullptr);
		void StartRankCheck(const std::string& Rank, int ClientID, int RankID, RankCreateCallback OnCreated = {});
		void CheckRankCreated(const std::shared_ptr<SRankCheck>& pCheck);
		void CompleteRankAdd(GuildIdentifier GuildID, GuildRankIdentifier RankID, const std::string& Rank,
			int64_t Rights, const std::string& PendingRank, int ClientID, bool DeleteCreatedRank);
		void ClearRanks();
		void LoadRanks(Db::CResultSet& Result, GuildRankIdentifier DefaultID);
	};

	/* -------------------------------------
	 * Members impl
	 * ------------------------------------- */
	class CRequestsManager;
	class CMember
	{
		CGS* GS() const;

		CGuild* m_pGuild {};
		CRank* m_pRank {};
		int m_AccountID {};
		BigInt m_Deposit {};

	public:
		CMember(CGuild* pGuild, int AccountID, CRank* pRank, BigInt Deposit = 0);
		~CMember();

		bool IsOnline() const;
		int GetAccountID() const { return m_AccountID; }
		BigInt GetDeposit() const { return m_Deposit; }
		CRank* GetRank() const { return m_pRank; }
		bool IsLeader() const { return m_pGuild->GetLeaderUID() == m_AccountID; }
		[[nodiscard]] bool CheckAccess(int64_t RequiredRights) const;

		void SetDeposit(const BigInt& Deposit) { m_Deposit = Deposit; }
		[[nodiscard]] bool SetRank(GuildRankIdentifier RankID);
		[[nodiscard]] bool SetRank(CRank* pRank);
		[[nodiscard]] bool DepositInBank(int Value);
		[[nodiscard]] bool WithdrawFromBank(int Value);

		// Replace the cached row data without saving, logging or resetting the menu.
		void ReloadData(CRank* pRank, const BigInt& Deposit);
	};

	using MembersContainer = std::map<int, CMember*>;
	class CMembersManager
	{
		struct SPendingMember
		{
			GuildRankIdentifier m_RankID {};
			std::string m_Deposit {};
			int m_Fields {};
			bool m_Removed {};
		};
		friend class CMember;
		friend class CRanksManager;
		CGS* GS() const;
		CGuild* m_pGuild {};
		CRequestsManager* m_pRequests {};
		MembersContainer m_apMembers {};
		bool m_UpdatingMembers {};
		mutable Db::CRequest m_SaveRequest {};
		mutable SGuildRetry m_SaveRetry {};
		mutable std::map<int, SPendingMember> m_PendingMembers {};
		mutable std::map<int, SPendingMember> m_SavingMembers {};
		mutable bool m_SaveInFlight {};
		mutable bool m_SaveDirty {};

	public:
		CMembersManager(CGuild* pGuild, const std::string& JsonMembers);
		~CMembersManager();

		// True while member objects are replaced from a reload; the accounts of
		// unchanged members must not be reset then.
		bool IsUpdatingMembers() const { return m_UpdatingMembers; }
		CRequestsManager* GetRequests() const { return m_pRequests; }
		CMember* Get(int AccountID);
		MembersContainer& GetContainer() { return m_apMembers; }
		std::pair<int, int> GetCurrentSlots() const;
		bool HasFreeSlots() const;

		[[nodiscard]] GuildResult Join(int AccountID);
		[[nodiscard]] GuildResult Kick(int AccountID);
		void ResetDeposits();
		void Save() const;
		bool IsSavePending() const { return m_SaveInFlight || m_SaveDirty || !m_PendingMembers.empty() || !m_SavingMembers.empty(); }
		void TickSaveRetry() const;

		void ReloadMembers(const std::string& JsonMembers);

	private:
		void Init(const std::string& JsonMembers);
		void MarkMemberChanged(int AccountID, int Fields) const;
		void MergeSavingIntoPending() const;
		void StartSave() const;
	};

	/* -------------------------------------
	 * Request member impl
	 * ------------------------------------- */
	class RequestData
	{
		int m_FromUID;

	public:
		RequestData() = delete;
		RequestData(int FromUID) noexcept : m_FromUID(FromUID) {}

		int GetFromUID() const noexcept { return m_FromUID; }
	};

	using RequestsContainer = std::vector < RequestData* >;
	class CRequestsManager
	{
		CGS* GS() const;
		CGuild* m_pGuild {};
		RequestsContainer m_aRequestsJoin {};
		CGuildAsyncRead m_Read {};

	public:
		CRequestsManager() = delete;
		CRequestsManager(CGuild* pGuild);
		~CRequestsManager();

		void LoadFromDatabaseAsync();
		void TickLoadRetry();
		const RequestsContainer& GetContainer() const { return m_aRequestsJoin; }

		[[nodiscard]] GuildResult Request(int FromUID);
		[[nodiscard]] GuildResult Accept(int UserID, const CMember* pFromMember = nullptr);
		void Deny(int UserID, const CMember* pFromMember = nullptr);

	private:
		RequestsContainer::iterator FindRequest(int AccountID);
	};

private:
	GuildIdentifier m_ID {};
	std::string m_Name {};
	int m_LeaderUID {};
	int m_Level {};
	uint64_t m_Experience {};
	int m_Score {};

	DBFieldContainer m_UpgradesData
	{
		DBField<int>((int)GuildUpgrade::AvailableSlots, "AvailableSlots", "Available slots", GUILD_NEW_UPGRADE_SLOTS, GUILD_MAX_SLOTS),
		DBField<int>((int)GuildUpgrade::ChairLevel, "ChairLevel", "Chair level", GUILD_NEW_UPGRADE_CHAIR, 100),
		DBField<int>((int)GuildUpgrade::DecorationSlots, "DecorationSlots", "Decoration slots", GUILD_NEW_UPGRADE_DECORATION_SLOT, 30),
		DBField<int>((int)GuildProgression::QuestExperience, "QuestExperienceLevel", "Quest experience progression", 0, GUILD_PROGRESSION_MAX_LEVEL),
		DBField<int>((int)GuildProgression::QuestGold, "QuestGoldLevel", "Quest gold progression", 0, GUILD_PROGRESSION_MAX_LEVEL),
		DBField<int>((int)GuildProgression::MobDropChance, "MobDropChanceLevel", "Mob drop progression", 0, GUILD_PROGRESSION_MAX_LEVEL),
		DBField<int>((int)GuildProgression::FarmGrowth, "FarmGrowthLevel", "Farm growth progression", 0, GUILD_PROGRESSION_MAX_LEVEL),
		DBField<int>((int)GuildProgression::GuildExperience, "GuildExperienceLevel", "Guild experience progression", 0, GUILD_PROGRESSION_MAX_LEVEL),
	};

	CBank* m_pBankManager {};
	CLogEntry* m_pLogger {};
	CRanksManager* m_pRanks {};
	CMembersManager* m_pMembers {};
	CGuildHouse* m_pHouse {};
	bool m_PvPEnabled {};
	bool m_Ready {};
	bool m_LoadFailed {};
	// Member ids from the row while ranks load, before the member cache is ready.
	std::set<int> m_LoadingMemberIDs {};
	bool m_ReconcilePending {};
	bool m_ReconcileInFlight {};
	uint64_t m_ReconcileGeneration {};
	uint64_t m_ReconcileInFlightGeneration {};
	SGuildRetry m_ReconcileRetry {};
	Db::CRequest m_ReconcileRequest {};
	std::shared_ptr<SGuildAsyncLifetime> m_pLifetime { std::make_shared<SGuildAsyncLifetime>() };

public:
	CGuild() = default;
	~CGuild();

	// Every asynchronous callback of this guild and its sub-objects checks this
	// node, so an answer delivered after the guild was deleted stops first.
	std::weak_ptr<SGuildAsyncLifetime> GetLifetime() const { return m_pLifetime; }
	void TickBackgroundLoads();
	void ReconcileFromDatabase();

	static CGuild* CreateElement(const GuildIdentifier& ID)
	{
		auto pData = new CGuild;
		pData->m_ID = ID;
		return m_pData.emplace_back(pData);
	}

	void InitAsync(const std::string& Name, const std::string& JsonMembers, GuildRankIdentifier DefaultRankID, int Level,
		uint64_t Experience, int Score, int LeaderUID, const BigInt& Bank, int64_t Logflag, const Db::CResultSet* pResult,
		std::function<void(bool)> OnComplete);
	void InitFromRowAsync(const Db::CResultSet& Result, std::function<void(bool)> OnComplete);
	void ReloadFromRowAsync(const Db::CResultSet& Result, std::function<void(bool)> OnComplete);
	bool IsReady() const { return m_Ready; }
	bool LoadFailed() const { return m_LoadFailed; }

	// Get guild ID
	GuildIdentifier GetID() const
	{
		return m_ID;
	}

	// Get guild bank
	CBank* GetBankManager() const
	{
		return m_pBankManager;
	}

	// Get guild log entry
	CLogEntry* GetLogger() const
	{
		return m_pLogger;
	}

	// Get guild ranks manager
	CRanksManager* GetRanks() const
	{
		return m_pRanks;
	}

	// Get guild house
	CGuildHouse* GetHouse() const
	{
		return m_pHouse;
	}

	// Get members manager
	CMembersManager* GetMembers() const
	{
		return m_pMembers;
	}

	// Get specific guild upgrade
	DBFieldContainer& GetUpgrades()
	{
		return m_UpgradesData;
	}

	// Get guild name
	const char* GetName() const
	{
		return m_Name.c_str();
	}

	// Get guild leader's account ID
	int GetLeaderUID() const
	{
		return m_LeaderUID;
	}

	// Get guild level
	int GetLevel() const
	{
		return m_Level;
	}

	// Get guild experience points
	uint64_t GetExperience() const
	{
		return m_Experience;
	}

	// Get guild score
	int GetScore() const
	{
		return m_Score;
	}

	// Check if guild has a house
	bool HasHouse() const
	{
		return m_pHouse != nullptr;
	}

	// Check if guild allows PvP between members
	bool IsPvPEnabled() const
	{
		return m_PvPEnabled;
	}

	// Toggle the guild PvP switch (off by default) and save it
	void TogglePvP();

	// Get upgrade price
	int GetUpgradePrice(GuildUpgrade Type);

	// Guild progression tree
	int GetProgressionLevel(GuildProgression Type) const;
	int GetProgressionPrice(GuildProgression Type) const;
	[[nodiscard]] bool UpgradeProgression(GuildProgression Type);

	// Add experience to guild
	void AddExperience(uint64_t Experience);

	// Upgrade guild
	[[nodiscard]] bool Upgrade(GuildUpgrade Type);

	// Set a new guild leader
	[[nodiscard]] GuildResult SetLeader(int AccountID);

	// Buy a guild house
	[[nodiscard]] GuildResult BuyHouse(int HouseID);

	// Sell the guild house
	void SellHouse();

	// Handle time-based events
	void HandleTimePeriod(ETimePeriod Period);

	// Check if an account is a member of the guild
	static bool IsAccountMemberGuild(int AccountID);

private:
	void CancelReconcile();
	void StartReconcile();
};

#endif
