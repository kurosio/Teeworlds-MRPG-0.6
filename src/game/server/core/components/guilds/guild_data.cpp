/* (c) Magnus Auvinen. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at teeworlds.com.                */
#include "guild_data.h"

#include "guild_db.h"
#include <game/server/gamecontext.h>
#include <game/server/core/components/mails/mail_wrapper.h>
#include <game/server/core/components/guilds/guild_manager.h>

#include <algorithm>
#include <ranges>

namespace
{
	// History and invite reads retry, so a transient error cannot leave the
	// guild ready with an empty cache until it is reinitialized.
	constexpr int s_GuildReadFastRetryCount = 5;
	constexpr int s_GuildReadRetryIntervalSeconds = 1;
	constexpr int s_GuildReadSlowRetryIntervalSeconds = 30;

	void PublishGuildUpdateAfter(Db::CRequest Request, int WorldID, int GuildID)
	{
		Request.Then([WorldID, GuildID](Db::CResultSet&& Result)
		{
			if(!Result.Ok())
			{
				dbg_msg("guild", "failed to persist guild %d before publishing its update", GuildID);
				return;
			}
			Sync->Push(syncevents::GUILD_UPDATE, WorldID, GuildID);
		});
	}
}

CGS* CGuild::GS() const { return (CGS*)Instance::GameServerPlayer(m_pHouse != nullptr ? m_pHouse->GetWorldID() : INITIALIZER_WORLD_ID); }

CGuild::~CGuild()
{
	// A cancelled request still answers. Mark the guild dead first, so every
	// callback that is delivered after this point stops without touching it.
	m_pLifetime->m_Alive = false;
	delete m_pMembers;
	delete m_pLogger;
	delete m_pRanks;
	delete m_pBankManager;
}

void CGuild::InitAsync(const std::string& Name, const std::string& JsonMembers, GuildRankIdentifier DefaultRankID,
	int Level, uint64_t Experience, int Score, int LeaderUID, const BigInt& Bank, int64_t Logflag,
	const Db::CResultSet* pResult, std::function<void(bool)> OnComplete)
{
	m_Ready = false;
	m_LoadFailed = false;
	m_Name = Name;
	m_LeaderUID = LeaderUID;
	m_Level = Level;
	m_Experience = Experience;
	m_Score = Score;
	m_PvPEnabled = pResult ? pResult->GetBoolean("PvPEnabled") : false;
	if(pResult)
		m_UpgradesData.initFields(*pResult);

	delete m_pLogger;
	delete m_pBankManager;
	delete m_pRanks;
	delete m_pMembers;
	m_pLogger = new CLogEntry(this, Logflag);
	m_pBankManager = new CBank(Bank, this);
	m_pRanks = new CRanksManager(this);
	m_pMembers = new CMembersManager(this, R"({"members":[]})");
	m_pLogger->LoadFromDatabaseAsync();
	m_pMembers->GetRequests()->LoadFromDatabaseAsync();

	m_pRanks->ReloadFromDatabaseAsync(DefaultRankID, JsonMembers,
		[this, OnComplete = std::move(OnComplete)](bool Success) mutable
		{
			if(!Success)
			{
				m_LoadFailed = true;
				dbg_msg("guild", "failed to load ranks for guild %d", m_ID);
				if(OnComplete)
					OnComplete(false);
				return;
			}
			m_LoadFailed = false;
			m_Ready = true;
			if(OnComplete)
				OnComplete(true);
		});
}

void CGuild::InitFromRowAsync(const Db::CResultSet& Result, std::function<void(bool)> OnComplete)
{
	const std::string Name = Result.GetString("Name");
	const std::string Members = Result.GetString("Members");
	const int DefaultRankID = Result.GetInt("DefaultRankID");
	const int Level = Result.GetInt("Level");
	const uint64_t Experience = Result.GetUInt64("Exp");
	const int Score = Result.GetInt("Score");
	const int LeaderUID = Result.GetInt("LeaderUID");
	const BigInt Bank = Result.GetBigInt("Bank");
	const int64_t Logflag = Result.GetInt64("LogFlag");
	InitAsync(Name, Members, DefaultRankID, Level, Experience, Score, LeaderUID, Bank, Logflag, &Result, std::move(OnComplete));
}

void CGuild::ReloadFromRowAsync(const Db::CResultSet& Result, std::function<void(bool)> OnComplete)
{
	// Keep the last complete member/rank cache usable until the replacement ranks
	// have loaded. A failed refresh leaves the old data in place.
	const bool WasReady = m_Ready;
	m_LoadFailed = false;
	m_Name = Result.GetString("Name");
	m_LeaderUID = Result.GetInt("LeaderUID");
	m_Level = Result.GetInt("Level");
	m_Experience = Result.GetUInt64("Exp");
	m_Score = Result.GetInt("Score");
	m_PvPEnabled = Result.GetBoolean("PvPEnabled");
	m_UpgradesData.initFields(Result);
	m_pBankManager->SetValue(Result.GetBigInt("Bank"));
	m_pLogger->SetLogFlag(Result.GetInt64("LogFlag"));

	const std::string Members = Result.GetString("Members");
	const GuildRankIdentifier DefaultRankID = Result.GetInt("DefaultRankID");
	m_pRanks->ReloadFromDatabaseAsync(DefaultRankID, Members,
		[this, OnComplete = std::move(OnComplete), WasReady](bool Success) mutable
		{
			if(!Success)
			{
				// The old ranks and members were not replaced. Keep serving them
				// and let the manager retry the read.
				m_LoadFailed = !WasReady;
				m_Ready = WasReady;
				dbg_msg("guild", "failed to refresh ranks for guild %d", m_ID);
				if(OnComplete)
					OnComplete(false);
				return;
			}
			m_LoadFailed = false;
			m_Ready = true;
			if(OnComplete)
				OnComplete(true);
		});
}

bool CGuild::Upgrade(GuildUpgrade Type)
{
	if(Type != GuildUpgrade::AvailableSlots && Type != GuildUpgrade::ChairLevel && Type != GuildUpgrade::DecorationSlots)
		return false;

	auto* pUpgradeField = &m_UpgradesData.getField<int>((int)Type);

	// check maximum for available slots
	if(pUpgradeField->m_Value >= pUpgradeField->m_MaxValue)
		return false;

	const int Price = GetUpgradePrice(Type);
	if(m_pBankManager->Spend(Price))
	{
		pUpgradeField->m_Value += 1;
		PublishGuildUpdateAfter(
			GuildDb::SaveUpgradeField(m_ID, pUpgradeField->getFieldName(), pUpgradeField->m_Value),
			GS()->GetWorldID(), m_ID);

		// Add and send a history entry for the upgrade
		m_pLogger->Add(LOGFLAG_UPGRADES_CHANGES, "'%s' upgraded to %d level", pUpgradeField->getDescription(), pUpgradeField->m_Value);
		GS()->ChatGuild(m_ID, "'{}' upgraded to {} level", pUpgradeField->getDescription(), pUpgradeField->m_Value);
		return true;
	}

	return false;
}

void CGuild::AddExperience(uint64_t Experience)
{
	// initialize variables
	bool UpdateTable = false;
	auto ExperienceNeed = computeExperience(m_Level);

	// add experience
	m_Experience += Experience;

	// check if guild needs to level up
	while(m_Experience >= ExperienceNeed)
	{
		// level up
		m_Experience -= ExperienceNeed;
		m_Level++;

		// send messages
		GS()->Chat(-1, "Guild '{~}' raised the level up to {}", GetName(), m_Level);
		m_pLogger->Add(LOGFLAG_GUILD_MAIN_CHANGES, "Guild raised level to '%d'.", m_Level);

		// recompute experience
		ExperienceNeed = computeExperience(m_Level);
		UpdateTable = true;
	}

	// update table
	if(rand() % 10 == 2 || UpdateTable)
	{
		PublishGuildUpdateAfter(GuildDb::SaveLevelAndExp(m_ID, m_Level, m_Experience), GS()->GetWorldID(), m_ID);
	}
}

GuildResult CGuild::SetLeader(int AccountID)
{
	// check if the given AccountID is the guild leader
	if(AccountID == m_LeaderUID)
		return GuildResult::SET_LEADER_PLAYER_ALREADY_LEADER;

	// check if the given AccountID is a guild player
	if(!m_pMembers->Get(AccountID))
		return GuildResult::SET_LEADER_NON_GUILD_PLAYER;

	// implement the leader change
	m_LeaderUID = AccountID;
	PublishGuildUpdateAfter(GuildDb::SaveLeaderUID(m_ID, m_LeaderUID), GS()->GetWorldID(), m_ID);

	// send messages
	const char* pNickNewLeader = Instance::Server()->GetAccountNickname(m_LeaderUID);
	m_pLogger->Add(LOGFLAG_GUILD_MAIN_CHANGES, "New guild leader '%s'", pNickNewLeader);
	GS()->ChatGuild(m_ID, "New guild leader '{~}'", pNickNewLeader);
	return GuildResult::SUCCESSFUL;
}

GuildResult CGuild::BuyHouse(int HouseID)
{
	// check if the guild already has a house
	if(m_pHouse != nullptr)
		return GuildResult::BUY_HOUSE_ALREADY_HAVE;

	// find the house data
	auto IterHouse = std::find_if(CGuildHouse::Data().begin(), CGuildHouse::Data().end(), [&HouseID](const CGuildHouse* p)
	{ return p->GetID() == HouseID; });

	// check house validity
	if(IterHouse == CGuildHouse::Data().end())
		return GuildResult::BUY_HOUSE_UNAVAILABLE;

	// check if the house is already purchased
	if((*IterHouse)->IsPurchased())
		return GuildResult::BUY_HOUSE_ALREADY_PURCHASED;

	// try to buy the house
	if(GetBankManager()->Spend((*IterHouse)->GetInitialFee()))
	{
		// implement the house
		m_pHouse = *IterHouse;
		m_pHouse->UpdateGuild(this);
		m_pHouse->m_RentEndTimestamp = (int)time(nullptr) + GUILD_RENT_DAYS_DEFAULT * 60 * 60 * 24;
		GuildDb::SaveHouseRentDays(m_pHouse->m_RentEndTimestamp, HouseID);
		Links::Add("guild_house", m_ID, HouseID);

		// send messages
		m_pLogger->Add(LOGFLAG_GUILD_MAIN_CHANGES, "Your guild has purchased a house!");
		GS()->ChatGuild(m_ID, "Your guild has purchased a house!");
		return GuildResult::SUCCESSFUL;

	}

	// failed to buy the house
	return GuildResult::BUY_HOUSE_NOT_ENOUGH_GOLD;
}

void CGuild::SellHouse()
{
	// check if the guild has a house
	if(m_pHouse == nullptr)
		return;

	// send mail
	const int ReturnedGold = m_pHouse->GetInitialFee();
	MailWrapper Mail("System", m_LeaderUID, "Guild house is sold.");
	Mail.AddDescLine("We returned some gold from your guild.");
	Mail.AttachItem(CItem(itGold, ReturnedGold));
	Mail.Send();

	// send messages
	m_pLogger->Add(LOGFLAG_GUILD_MAIN_CHANGES, "Lost a house on '%s'.", Server()->GetWorldName(m_pHouse->GetWorldID()));
	GS()->ChatGuild(m_ID, "House sold, {}gold returned to leader", ReturnedGold);

	// implement the sell of the house
	Links::Remove("guild_house", m_ID, m_pHouse->GetID());
	m_pHouse->GetDoorManager()->CloseAll();
	m_pHouse->UpdateGuild(nullptr);
	m_pHouse = nullptr;
}

void CGuild::HandleTimePeriod(ETimePeriod Period)
{
	// reset members deposits
	if(Period == MONTH_STAMP)
	{
		m_pMembers->ResetDeposits();
		GS()->ChatGuild(m_ID, "Membership deposits have been reset.");
		m_pLogger->Add(LOGFLAG_GUILD_MAIN_CHANGES, "Membership deposits have been reset.");
	}
}

int CGuild::GetProgressionLevel(GuildProgression Type) const
{
	return m_UpgradesData.getRef<int>((size_t)Type);
}

int CGuild::GetProgressionPrice(GuildProgression Type) const
{
	return (GetProgressionLevel(Type) + 1) * g_Config.m_SvGuildProgressionUpgradePrice;
}

bool CGuild::UpgradeProgression(GuildProgression Type)
{
	const auto It = std::ranges::find_if(s_aGuildProgressions, [Type](const GuildProgressionInfo& Info)
	{
		return Info.Type == Type;
	});
	if(It == s_aGuildProgressions.end())
		return false;

	auto& Field = m_UpgradesData.getField<int>((size_t)Type);
	const int Price = GetProgressionPrice(Type);
	if(Field.m_Value >= GUILD_PROGRESSION_MAX_LEVEL || m_pBankManager->Get() < Price)
		return false;

	// The charge and the new level are one write. The transaction reads the row
	// under a lock and only commits while the level is still this one, so a
	// second server cannot sell the level twice.
	const int ExpectedLevel = Field.m_Value;
	const char* pName = It->Name;
	auto pNewBank = std::make_shared<std::string>();
	GuildDb::UpgradeProgression(m_ID, Field.getFieldName(), ExpectedLevel, std::to_string(Price), pNewBank)
		.Then([this, Lifetime = m_pLifetime, Type, ExpectedLevel, pName, pNewBank](Db::CResultSet&& Result)
		{
			if(!Lifetime->m_Alive)
				return;
			if(!Result.Changed())
			{
				// The row no longer matches the read level, or the write failed.
				// Nothing was charged and no level was granted.
				dbg_msg("guild", "progression purchase for guild %d was not committed", m_ID);
				return;
			}

			auto& Field = m_UpgradesData.getField<int>((size_t)Type);
			if(Field.m_Value != ExpectedLevel)
				return;

			Field.m_Value = ExpectedLevel + 1;
			m_pBankManager->SetValue(BigInt(*pNewBank));
			Sync->Push(syncevents::GUILD_UPDATE, GS()->GetWorldID(), m_ID);
			m_pLogger->Add(LOGFLAG_UPGRADES_CHANGES, "guild progression '%s' upgraded to level %d", pName, Field.m_Value);
			GS()->ChatGuild(m_ID, "Guild progression '{}' reached level {}!", pName, Field.m_Value);
			GS()->UpdateVotesIfForAll(MENU_GUILD_PROGRESSION_TREE);
		});
	return true;
}

int CGuild::GetUpgradePrice(GuildUpgrade Type)
{
	int TotalPrice = 0;
	const int CurrentPoint = m_UpgradesData.getRef<int>((int)Type);

	switch(Type)
	{
		case GuildUpgrade::DecorationSlots:
			TotalPrice = CurrentPoint * g_Config.m_SvGuildLowUpgradePrice;
			break;

		case GuildUpgrade::AvailableSlots:
			TotalPrice = CurrentPoint * g_Config.m_SvGuildMediumUpgradePrice;
			break;

		default:
		case GuildUpgrade::ChairLevel:
			TotalPrice = CurrentPoint * g_Config.m_SvGuildHighUpgradePrice;
			break;
	}

	return TotalPrice;
}

bool CGuild::IsAccountMemberGuild(int AccountID)
{
	return std::any_of(CGuild::Data().begin(), CGuild::Data().end(), [&AccountID](const CGuild* p)
	{
		return p->IsReady() && p->GetMembers()->Get(AccountID) != nullptr;
	});
}

void CGuild::TogglePvP()
{
	m_PvPEnabled = !m_PvPEnabled;
	PublishGuildUpdateAfter(GuildDb::SavePvPEnabled(m_ID, m_PvPEnabled), GS()->GetWorldID(), m_ID);
}

void CGuild::TickBackgroundLoads()
{
	// The manager ticks every guild once per server tick; each read keeps its own
	// next-try time, so a tick from several worlds cannot submit it twice.
	if(m_pLogger)
		m_pLogger->TickLoadRetry();
	if(m_pMembers)
		m_pMembers->GetRequests()->TickLoadRetry();
}

/* -------------------------------------
 * Bank impl
 * ------------------------------------- */
CGS* CGuild::CBank::GS() const
{
	return m_pGuild->GS();
}

void CGuild::CBank::Save() const
{
	PublishGuildUpdateAfter(GuildDb::SaveBank(m_pGuild->GetID(), m_Value.to_string()), GS()->GetWorldID(), m_pGuild->GetID());
}

void CGuild::CBank::Add(const BigInt& Value)
{
	m_Value += Value;
	Save();
}

bool CGuild::CBank::Spend(const BigInt& Value)
{
	if(m_Value <= 0 || m_Value < Value)
		return false;

	m_Value -= Value;
	Save();
	return true;
}

/* -------------------------------------
 * Logger impl
 * ------------------------------------- */
CGuild::CLogEntry::CLogEntry(CGuild* pGuild, int64_t Logflag) : m_pGuild(pGuild)
{
	SetLogFlag(Logflag);
}

CGuild::CLogEntry::~CLogEntry()
{
	m_LoadRequest.Cancel();
}

void CGuild::CLogEntry::LoadFromDatabaseAsync()
{
	m_LoadAttempts = 0;
	m_LoadPending = true;
	StartLoad();
}

void CGuild::CLogEntry::StartLoad()
{
	// Two servers (or two worlds of one server) may tick the same guild; the
	// generation drops the answer of a request that a newer start replaced.
	++m_LoadGeneration;
	const uint64_t Generation = m_LoadGeneration;
	m_NextLoadTryTick = Instance::Server()->Tick() + (int64_t)Instance::Server()->TickSpeed() * s_GuildReadRetryIntervalSeconds;
	m_LoadRequest.Cancel();
	m_LoadRequest = GuildDb::ReadHistory(m_pGuild->GetID(), (int)GUILD_LOGS_MAX_COUNT);
	m_LoadRequest.Then([this, Lifetime = m_pGuild->GetLifetime(), Generation](Db::CResultSet&& Logs)
	{
		const auto pLifetime = Lifetime.lock();
		if(!pLifetime || !pLifetime->m_Alive || Generation != m_LoadGeneration)
			return;

		if(!Logs.Ok())
		{
			++m_LoadAttempts;
			const bool Slow = m_LoadAttempts >= s_GuildReadFastRetryCount;
			const int Seconds = Slow ? s_GuildReadSlowRetryIntervalSeconds : s_GuildReadRetryIntervalSeconds;
			m_NextLoadTryTick = Instance::Server()->Tick() + (int64_t)Instance::Server()->TickSpeed() * Seconds;
			if(m_LoadAttempts == 1)
				dbg_msg("guild", "failed to read the history of guild %d; will retry asynchronously", m_pGuild->GetID());
			return;
		}

		m_LoadPending = false;
		m_LoadAttempts = 0;
		while(Logs.Next())
		{
			const std::string Text = Logs.GetString("Text").c_str();
			const std::string Time = Logs.GetString("Time").c_str();
			const auto Duplicate = std::find_if(m_aLogs.begin(), m_aLogs.end(), [&Text, &Time](const LogData& Entry)
			{
				return Entry.m_Text == Text && Entry.m_Time == Time;
			});
			if(Duplicate == m_aLogs.end())
				m_aLogs.push_back({Text, Time});
			if(m_aLogs.size() > GUILD_LOGS_MAX_COUNT)
				m_aLogs.pop_front();
		}
	});
}

void CGuild::CLogEntry::TickLoadRetry()
{
	if(!m_LoadPending || Instance::Server()->Tick() < m_NextLoadTryTick)
		return;
	StartLoad();
}

void CGuild::CLogEntry::SetActivityFlag(int64_t Flag)
{
	if(Flag & m_Logflag)
		m_Logflag &= ~Flag;
	else
		m_Logflag |= Flag;

	// update the parent database before notifying the other game servers
	PublishGuildUpdateAfter(GuildDb::SaveLogFlag(m_pGuild->GetID(), m_Logflag), m_pGuild->GS()->GetWorldID(), m_pGuild->GetID());
}

bool CGuild::CLogEntry::IsActivityFlagSet(int64_t Flag) const { return (Flag & m_Logflag); }

void CGuild::CLogEntry::Add(int64_t LogFlag, const char* pBuffer, ...)
{
	if(LogFlag & m_Logflag)
	{
		// Initialize the variable argument list
		char aBuf[512];
		va_list VarArgs;
		va_start(VarArgs, pBuffer);
#if defined(CONF_FAMILY_WINDOWS)
		_vsnprintf(aBuf, sizeof(aBuf), pBuffer, VarArgs);
#else
		vsnprintf(aBuf, sizeof(aBuf), pBuffer, VarArgs);
#endif
		va_end(VarArgs);

		// check if the logs list is full
		if(m_aLogs.size() >= GUILD_LOGS_MAX_COUNT)
			m_aLogs.pop_front();

		// get the current timestamp
		char aBufTimeStamp[64];
		str_timestamp_format(aBufTimeStamp, sizeof(aBufTimeStamp), FORMAT_WITHOUT_SEC_SPACE);

		// add the formatted string and timestamp to the logs list
		m_aLogs.push_back({ aBuf, aBufTimeStamp });
		GuildDb::AddHistoryEntry(m_pGuild->GetID(), aBuf, aBufTimeStamp);
	}
}

/* -------------------------------------
 * Ranks impl
 * ------------------------------------- */
CGS* CGuild::CRank::GS() const { return m_pGuild->GS(); }
CGuild::CRank::CRank(GuildRankIdentifier RID, std::string&& Rank, int64_t Rights, CGuild* pGuild)
	: m_ID(RID), m_Rank(std::move(Rank))
{
	m_Rights = Rights & RANKFLAG_RIGHT_FULL;
	m_pGuild = pGuild;
}

GuildResult CGuild::CRank::Rename(std::string NewRank)
{
	// check validity
	const int LengthRank = str_length(NewRank.c_str());
	if(LengthRank < 2 || LengthRank > MAX_NAME_LENGTH)
		return GuildResult::RANK_WRONG_NUMBER_OF_CHAR_IN_NAME;

	// check already exists
	if(m_pGuild->GetRanks()->Get(NewRank))
		return GuildResult::RANK_RENAME_ALREADY_NAME_EXISTS;

	// implement renaming
	m_pGuild->GetLogger()->Add(LOGFLAG_RANKS_CHANGES, "renamed rank '%s' to '%s'", m_Rank.c_str(), NewRank.c_str());
	PublishGuildUpdateAfter(GuildDb::SaveRankName(m_ID, NewRank), GS()->GetWorldID(), m_pGuild->GetID());
	m_Rank = NewRank;
	return GuildResult::RANK_SUCCESSFUL;
}

void CGuild::CRank::ToggleRight(int64_t Right)
{
	for(const auto& Info : s_aGuildRankRights)
	{
		if(Info.Flag != Right)
			continue;

		m_Rights ^= Right;
		PublishGuildUpdateAfter(GuildDb::SaveRankRights(m_ID, m_Rights), GS()->GetWorldID(), m_pGuild->GetID());
		return;
	}
}

/* -------------------------------------
 * Ranks manager impl
 * ------------------------------------- */
CGS* CGuild::CRanksManager::GS() const { return m_pGuild->GS(); }
CGuild::CRanksManager::CRanksManager(CGuild* pGuild)
	: m_pGuild(pGuild)
{
}

CGuild::CRanksManager::~CRanksManager()
{
	m_LoadRequest.Cancel();
	ClearRanks();
}

void CGuild::CRanksManager::ClearRanks()
{
	for(auto* pRank : m_aRanks)
		delete pRank;
	m_aRanks.clear();
	m_pDefaultRank = nullptr;
}

void CGuild::CRanksManager::LoadRanks(Db::CResultSet& Result, GuildRankIdentifier DefaultID)
{
	while(Result.Next())
	{
		const GuildRankIdentifier RID = Result.GetInt("ID");
		std::string Rank = Result.GetString("Name").c_str();
		const int64_t Rights = Result.GetInt64("Rights");
		auto* pRank = m_aRanks.emplace_back(new CRank(RID, std::move(Rank), Rights, m_pGuild));
		if(DefaultID == RID)
			m_pDefaultRank = pRank;
	}
}

void CGuild::CRanksManager::ReloadFromDatabaseAsync(GuildRankIdentifier DefaultID, std::string MembersJson,
	std::function<void(bool)> Callback)
{
	m_LoadRequest.Cancel();
	m_LoadRequest = GuildDb::ReadRanks(m_pGuild->GetID());
	m_LoadRequest.Then([this, DefaultID, MembersJson = std::move(MembersJson), Callback = std::move(Callback),
		Lifetime = m_pGuild->GetLifetime()](Db::CResultSet&& Ranks) mutable
	{
		const auto pLifetime = Lifetime.lock();
		if(!pLifetime || !pLifetime->m_Alive)
			return;

		if(!Ranks.Ok())
		{
			if(Callback)
				Callback(false);
			return;
		}

		ClearRanks();
		LoadRanks(Ranks, DefaultID);
		if(!m_pDefaultRank && !m_aRanks.empty())
			m_pDefaultRank = m_aRanks.front();

		m_pGuild->GetMembers()->ReloadMembers(MembersJson);
		UpdateDefaultRank();
		if(Callback)
			Callback(true);
	});
}

void CGuild::CRanksManager::UpdateDefaultRank()
{
	// check if there is already a default rank
	if(m_pDefaultRank)
		return;

	// A guild without ranks is old data: it is repaired once, in the background.
	// Add() is asynchronous, so the new rank cannot be used here yet; the answer of
	// Add() gives it to the members that have none.
	if(m_aRanks.empty())
	{
		Add(DEFAULT_GUILD_RANK_NAME, -1);
		return;
	}

	// the first rank of the guild is the default one
	m_pDefaultRank = m_aRanks.front();

	// A guild row that names no default rank leaves its members without a rank until
	// here. Give them the default rank, then write the row with the resolved rank ids.
	bool Repaired = false;
	for(const auto& pIterMember : m_pGuild->GetMembers()->GetContainer())
	{
		const auto pMember = pIterMember.second;
		if(!pMember->GetRank())
			Repaired |= pMember->SetRank(m_pDefaultRank);
	}

	if(Repaired)
		m_pGuild->GetMembers()->Save();
}

void CGuild::CRanksManager::Add(const std::string& Rank, int ClientID)
{
	CGS* pGS = GS();
	const GuildIdentifier GuildID = m_pGuild->GetID();
	auto Report = [pGS, ClientID, &Rank](GuildResult Result)
	{
		if(ClientID < 0)
			return;

		switch(Result)
		{
			default: pGS->Chat(ClientID, "Unforeseen error."); break;
			case GuildResult::RANK_ADD_ALREADY_EXISTS: pGS->Chat(ClientID, "The rank name already exists"); break;
			case GuildResult::RANK_ADD_LIMIT_HAS_REACHED: pGS->Chat(ClientID, "Rank limit reached, '{} out of {}'.", (int)GUILD_RANKS_MAX_COUNT, (int)GUILD_RANKS_MAX_COUNT); break;
			case GuildResult::RANK_WRONG_NUMBER_OF_CHAR_IN_NAME: pGS->Chat(ClientID, "Minimum number of 'characters 2, maximum 16'."); break;
			case GuildResult::RANK_SUCCESSFUL:
				pGS->Chat(ClientID, "The rank '{~}' has been successfully added!", Rank.c_str());
				pGS->UpdateVotesIfForAll(MENU_GUILD_SETTINGS);
			break;
		}
	};

	// check length
	const int LengthRank = str_length(Rank.c_str());
	if(LengthRank < 2 || LengthRank > MAX_NAME_LENGTH)
	{
		Report(GuildResult::RANK_WRONG_NUMBER_OF_CHAR_IN_NAME);
		return;
	}

	// check if the rank already exists
	if(std::count_if(m_aRanks.begin(), m_aRanks.end(), [&Rank](const CRank* pRank) { return pRank->GetName() == Rank; }))
	{
		Report(GuildResult::RANK_ADD_ALREADY_EXISTS);
		return;
	}

	// check if the rank total count has reached the limit
	if((int)m_aRanks.size() >= GUILD_RANKS_MAX_COUNT)
	{
		Report(GuildResult::RANK_ADD_LIMIT_HAS_REACHED);
		return;
	}

	// the rank gets the next free id, which is read before the rank is written
	GuildDb::ReadNextRankID()
		.Then([pGS, GuildID, Rank, Report](Db::CResultSet&& NextRank)
	{
		const int InitID = NextRank.HasRows() ? NextRank.GetInt("NextID") : 1;

		// implement the new rank
		PublishGuildUpdateAfter(GuildDb::CreateRank(InitID, static_cast<int64_t>(RANKFLAG_RIGHT_DEFAULT), GuildID, Rank), pGS->GetWorldID(), GuildID);

		auto GuildIt = std::ranges::find_if(CGuild::Data(), [GuildID](const CGuild* pGuild) { return pGuild->GetID() == GuildID; });
		auto* pGuild = GuildIt != CGuild::Data().end() ? *GuildIt : nullptr;
		if(!pGuild)
			return;

		CRank* pRank = pGuild->GetRanks()->m_aRanks.emplace_back(new CRank(InitID, std::string(Rank), RANKFLAG_RIGHT_DEFAULT, pGuild));

		// the first rank becomes the default one, members without a rank join it
		if(!pGuild->GetRanks()->m_pDefaultRank)
		{
			pGuild->GetRanks()->m_pDefaultRank = pRank;
			for(const auto& pIterMember : pGuild->GetMembers()->GetContainer())
			{
				const auto pMember = pIterMember.second;
				if(!pMember->GetRank())
					(void)pMember->SetRank(pRank);
			}
		}

		// send messages
		pGS->ChatGuild(GuildID, "New rank is created [{~}]!", Rank.c_str());
		pGuild->GetLogger()->Add(LOGFLAG_RANKS_CHANGES, "added rank '%s'", Rank.c_str());
		Report(GuildResult::RANK_SUCCESSFUL);
	});
}

GuildResult CGuild::CRanksManager::Remove(const std::string& Rank)
{
	auto pRank = Get(Rank);

	// check validity
	if(!pRank)
		return GuildResult::RANK_REMOVE_DOES_NOT_EXIST;

	// check is default
	if(pRank == m_pDefaultRank)
		return GuildResult::RANK_REMOVE_IS_DEFAULT;

	// update member ranks
	for(auto& pMember : m_pGuild->GetMembers()->GetContainer())
	{
		if(pRank->GetID() == pMember.second->GetRank()->GetID())
		{
			bool Status = pMember.second->SetRank(m_pDefaultRank);
			dbg_assert(Status, "guild cannot set a default rank for member");
		}
	}

	// implement removal
	PublishGuildUpdateAfter(GuildDb::DeleteRank(pRank->GetID()), GS()->GetWorldID(), m_pGuild->GetID());
	m_aRanks.erase(std::find(m_aRanks.begin(), m_aRanks.end(), pRank));
	delete pRank;

	// send messages
	GS()->ChatGuild(m_pGuild->GetID(), "Rank '{~}' successfully delete", Rank.c_str());
	m_pGuild->GetLogger()->Add(LOGFLAG_RANKS_CHANGES, "removed rank '%s'", Rank.c_str());
	return GuildResult::RANK_SUCCESSFUL;
}

CGuild::CRank* CGuild::CRanksManager::Get(const std::string& Rank) const
{
	auto Iter = std::find_if(m_aRanks.begin(), m_aRanks.end(), [&Rank](const CRank* pRank){ return pRank->GetName() == Rank; });
	return Iter != m_aRanks.end() ? *Iter : nullptr;
}

CGuild::CRank* CGuild::CRanksManager::Get(GuildRankIdentifier ID) const
{
	auto Iter = std::find_if(m_aRanks.begin(), m_aRanks.end(), [ID](const CRank* pRank){ return pRank->GetID() == ID; });
	return Iter != m_aRanks.end() ? *Iter : nullptr;
}

/* -------------------------------------
 * Members impl
 * ------------------------------------- */
CGS* CGuild::CMember::GS() const { return m_pGuild->GS(); }
CGuild::CMember::CMember(CGuild* pGuild, int AccountID, CRank* pRank, const BigInt Deposit) : m_pGuild(pGuild), m_pRank(pRank)
{
	m_AccountID = AccountID;
	m_Deposit = Deposit;

	// if member does not have a rank then set it to default
	if(!m_pRank)
		m_pRank = pGuild->GetRanks()->GetDefaultRank();
}

CGuild::CMember::~CMember()
{
	// A reload replaces the member objects while the account already points at the
	// guild; resetting it there would close the open guild menu.
	const auto* pMembers = m_pGuild->GetMembers();
	if(pMembers && pMembers->IsUpdatingMembers())
		return;

	// reinitialize player guild data
	if(CPlayer* pPlayer = GS()->GetPlayerByUserID(m_AccountID))
	{
		pPlayer->Account()->ReinitializeGuild(true);
		pPlayer->m_VotesData.UpdateVotes(MENU_MAIN);
	}
}

void CGuild::CMember::ReloadData(CRank* pRank, const BigInt& Deposit)
{
	m_pRank = pRank ? pRank : m_pGuild->GetRanks()->GetDefaultRank();
	m_Deposit = Deposit;
}

bool CGuild::CMember::IsOnline() const
{
	return GS()->GetPlayerByUserID(m_AccountID) != nullptr;
}

bool CGuild::CMember::SetRank(GuildRankIdentifier RankID)
{
	// check rank validity
	auto* pRank = m_pGuild->GetRanks()->Get(RankID);
	if(!pRank)
		return false;

	// update member rank
	return SetRank(pRank);
}

bool CGuild::CMember::SetRank(CRank* pRank)
{
	// check rank validity
	if(!pRank)
		return false;

	// implement rank change
	m_pRank = pRank;
	m_pGuild->GetMembers()->Save();

	// send messages
	const char* pNickname = Instance::Server()->GetAccountNickname(m_AccountID);
	m_pGuild->GetLogger()->Add(LOGFLAG_MEMBERS_CHANGES, "%s rank changed to %s", pNickname, m_pRank->GetName());
	GS()->ChatGuild(m_pGuild->GetID(), "'{~}' rank changed to '{~}'!", pNickname, m_pRank->GetName());
	return true;
}

bool CGuild::CMember::DepositInBank(int Value)
{
	// check player validity
	const auto* pPlayer = GS()->GetPlayerByUserID(m_AccountID);
	if(!pPlayer)
		return false;

	// try spend from player
	if(pPlayer->Account()->SpendCurrency(Value))
	{
		// implement deposit
		m_Deposit += Value;
		m_pGuild->GetBankManager()->Add(Value);
		m_pGuild->GetMembers()->Save();

		// send messages
		const char* pNickname = Instance::Server()->GetAccountNickname(m_AccountID);
		m_pGuild->GetLogger()->Add(LOGFLAG_BANK_CHANGES, "'%s' deposit '%d' in the guild safe.", pNickname, Value);
		GS()->ChatGuild(m_pGuild->GetID(), "'{~}' deposit {} gold in the safe, now {}!", pNickname, Value, m_pGuild->GetBankManager()->Get());
		return true;
	}

	return false;
}

bool CGuild::CMember::WithdrawFromBank(int Value)
{
	// check player validity
	auto* pPlayer = GS()->GetPlayerByUserID(m_AccountID);
	if(!pPlayer)
		return false;

	// try spend from guild bank
	if(m_pGuild->GetBankManager()->Spend(Value))
	{
		// implement the withdraw
		m_Deposit -= Value;
		pPlayer->Account()->AddGold(Value);
		m_pGuild->GetMembers()->Save();

		// send messages
		const char* pNickname = Instance::Server()->GetAccountNickname(m_AccountID);
		m_pGuild->GetLogger()->Add(LOGFLAG_BANK_CHANGES, "'%s' withdrawn '%d' from the guild safe.", pNickname, Value);
		GS()->ChatGuild(m_pGuild->GetID(), "'{~}' withdrawn {} gold from the safe, now {}!", pNickname, Value, m_pGuild->GetBankManager()->Get());
		return true;
	}

	return false;
}

bool CGuild::CMember::CheckAccess(int64_t RequiredRights) const
{
	return IsLeader() || (m_pRank && (m_pRank->GetRights() & RequiredRights) == RequiredRights);
}

/* -------------------------------------
 * Members manager impl
 * ------------------------------------- */
CGS* CGuild::CMembersManager::GS() const { return m_pGuild->GS(); }
CGuild::CMembersManager::CMembersManager(CGuild* pGuild, const std::string& JsonMembers) : m_pGuild(pGuild)
{
	m_pRequests = new CRequestsManager(pGuild);
	if(!JsonMembers.empty())
		CGuild::CMembersManager::Init(JsonMembers);
}

CGuild::CMembersManager::~CMembersManager()
{
	// Deleting the manager is not a member change. The guild removal detaches the
	// online accounts before this point.
	m_UpdatingMembers = true;

	// Delete all member data objects
	for(auto pIterMember : m_apMembers)
	{
		delete pIterMember.second;
		pIterMember.second = nullptr;
	}

	delete m_pRequests;
	m_apMembers.clear();
}

GuildResult CGuild::CMembersManager::Join(int AccountID)
{
	// Check if the member is already in the guild
	if(m_apMembers.find(AccountID) != m_apMembers.end() || IsAccountMemberGuild(AccountID))
		return GuildResult::MEMBER_JOIN_ALREADY_IN_GUILD;

	// Check if there are free slots available in the guild
	if(!HasFreeSlots())
		return GuildResult::MEMBER_NO_AVAILABLE_SLOTS;

	// Create a new guild member data and add it to the guild members map
	m_apMembers[AccountID] = new CMember(m_pGuild, AccountID, m_pGuild->GetRanks()->GetDefaultRank());

	// Reinitialize the guild for the player if they are online
	if(CPlayer* pPlayer = GS()->GetPlayerByUserID(AccountID))
		pPlayer->Account()->ReinitializeGuild();

	// Add a join message to the guild history and send chat message
	const char* pNickname = Instance::Server()->GetAccountNickname(AccountID);
	m_pGuild->GetLogger()->Add(LOGFLAG_MEMBERS_CHANGES, "'%s' has joined the guild.", pNickname);
	GS()->ChatGuild(m_pGuild->GetID(), "'{~}' has joined the guild!", pNickname);

	// Save the guild members data
	Save();
	return GuildResult::MEMBER_SUCCESSFUL;
}

GuildResult CGuild::CMembersManager::Kick(int AccountID)
{
	// Check if the player is the guild leader
	if(m_pGuild->GetLeaderUID() == AccountID)
		return GuildResult::MEMBER_KICK_IS_OWNER;

	// Check if the player is a member of the guild
	if(auto Iter = m_apMembers.find(AccountID); Iter != m_apMembers.end())
	{
		// Delete the member data object and remove it from the member list
		delete (*Iter).second;
		m_apMembers.erase(Iter);

		// Reinitialize the guild for the player
		if(CPlayer* pPlayer = GS()->GetPlayerByUserID(AccountID))
		{
			pPlayer->Account()->ReinitializeGuild();
			pPlayer->m_VotesData.UpdateVotes(MENU_MAIN);
		}

		// Add a left message to the guild history and send chat message
		const char* pNickname = Instance::Server()->GetAccountNickname(AccountID);
		m_pGuild->GetLogger()->Add(LOGFLAG_MEMBERS_CHANGES, "'%s' has left the guild.", pNickname);
		GS()->ChatGuild(m_pGuild->GetID(), "'{~}' has left the guild!", pNickname);

		// Save the guild data
		Save();
		return GuildResult::MEMBER_SUCCESSFUL;
	}

	return GuildResult::MEMBER_KICK_DOES_NOT_EXIST;
}

bool CGuild::CMembersManager::HasFreeSlots() const
{
	const auto [UsedSlots, TotalSlots] = GetCurrentSlots();
	return UsedSlots < TotalSlots;
}

std::pair<int, int> CGuild::CMembersManager::GetCurrentSlots() const
{
	const int CurrentSlots = m_pGuild->GetUpgrades().getRef<int>((int)GuildUpgrade::AvailableSlots);
	return { (int)m_apMembers.size(), CurrentSlots };
}

void CGuild::CMembersManager::ResetDeposits()
{
	// Iterate through each member in the member list
	for(auto& [UID, pMember] : m_apMembers)
		pMember->SetDeposit(0);

	// Save the updated member list
	Save();
}

void CGuild::CMembersManager::ReloadMembers(const std::string& JsonMembers)
{
	// Read the member set from the row first, so a malformed row cannot wipe the
	// members that are already loaded.
	std::map<int, std::pair<GuildRankIdentifier, BigInt>> FreshMembers;
	mystd::json::parse(JsonMembers, [&FreshMembers](nlohmann::json& pJson)
	{
		for(auto& pMember : pJson["members"])
		{
			const int UID = pMember.value("id", -1);
			if(UID <= 0 || FreshMembers.contains(UID))
				continue;
			const GuildRankIdentifier RankID = pMember.value("rank_id", -1);
			const BigInt Deposit(pMember.value("deposit", BigInt(0)));
			FreshMembers[UID] = { RankID, Deposit };
		}
	});

	m_UpdatingMembers = true;

	// Drop only the members that left. Their accounts are refreshed by the
	// manager after the reload, so the event is not lost.
	for(auto It = m_apMembers.begin(); It != m_apMembers.end();)
	{
		if(FreshMembers.contains(It->first))
		{
			++It;
			continue;
		}
		delete It->second;
		It = m_apMembers.erase(It);
	}

	// Update the members that stay in place; a reload must not reset their menus.
	for(auto& [AccountID, pMember] : m_apMembers)
	{
		const auto& [RankID, Deposit] = FreshMembers.at(AccountID);
		CRank* pRank = m_pGuild->GetRanks()->Get(RankID);
		if(!pRank)
			pRank = m_pGuild->GetRanks()->GetDefaultRank();
		pMember->ReloadData(pRank, Deposit);
	}

	// Add the members that joined since the last read.
	for(const auto& [AccountID, Data] : FreshMembers)
	{
		if(m_apMembers.contains(AccountID))
			continue;
		CRank* pRank = m_pGuild->GetRanks()->Get(Data.first);
		if(!pRank)
			pRank = m_pGuild->GetRanks()->GetDefaultRank();
		m_apMembers[AccountID] = new CMember(m_pGuild, AccountID, pRank, Data.second);
	}

	m_UpdatingMembers = false;
}

void CGuild::CMembersManager::Init(const std::string& JsonMembers)
{
	// Assert by empty
	dbg_assert(m_apMembers.empty(), "");

	// Parse the JSON string
	mystd::json::parse(JsonMembers, [this](nlohmann::json& pJson)
	{
		for(auto& pMember : pJson["members"])
		{
			// Check if the member ID is valid and not already in the member list
			int UID = pMember.value("id", -1);
			if(!m_apMembers.contains(UID))
			{
				// Get the rank ID and deposit for the member
				int RID = pMember.value("rank_id", -1);
				BigInt Deposit(pMember.value("deposit", BigInt(0)));

				// Create a new member data object and add it to the member list
				m_apMembers[UID] = (new CMember(m_pGuild, UID, m_pGuild->GetRanks()->Get(RID), Deposit));
			}
		}
	});
}

void CGuild::CMembersManager::Save() const
{
	// The row needs the default rank, and every member it lists needs a rank id. A
	// member without a rank is met while repair runs, and it is skipped here instead
	// of being written with a rank the guild does not have.
	const CRank* pDefaultRank = m_pGuild->GetRanks()->GetDefaultRank();
	if(!pDefaultRank)
		return;

	// Create a JSON object for the member data
	nlohmann::json MembersData;
	for(auto& [UID, pMember] : m_apMembers)
	{
		if(!pMember->GetRank())
			continue;

		nlohmann::json memberData;
		memberData["id"] = UID;
		memberData["rank_id"] = pMember->GetRank()->GetID();
		memberData["deposit"] = pMember->GetDeposit().to_string().c_str();
		MembersData["members"].push_back(memberData);
	}

	// Publish the update only after the delayed write commits. Other servers reload
	// guild state from the database when they receive GUILD_UPDATE.
	const int GuildID = m_pGuild->GetID();
	const int WorldID = GS()->GetWorldID();
	GuildDb::SaveDefaultRankAndMembers(GuildID, pDefaultRank->GetID(), MembersData.dump()).Then(
		[GuildID, WorldID](Db::CResultSet&& Result)
		{
			if(!Result.Ok())
			{
				dbg_msg("guild", "failed to save members for guild %d", GuildID);
				return;
			}

			Sync->Push(syncevents::GUILD_UPDATE, WorldID, GuildID);
		});
}

CGuild::CMember* CGuild::CMembersManager::Get(int AccountID)
{
	const auto It = m_apMembers.find(AccountID);
	return It != m_apMembers.end() ? It->second : nullptr;
}


/* -------------------------------------
 * Requests member manager impl
 * ------------------------------------- */
CGS* CGuild::CRequestsManager::GS() const { return m_pGuild->GS(); }
CGuild::CRequestsManager::CRequestsManager(CGuild* pGuild) : m_pGuild(pGuild)
{
}

CGuild::CRequestsManager::~CRequestsManager()
{
	m_LoadRequest.Cancel();
	for(auto* p : m_aRequestsJoin)
		delete p;
	m_aRequestsJoin.clear();
}

void CGuild::CRequestsManager::LoadFromDatabaseAsync()
{
	m_LoadAttempts = 0;
	m_LoadPending = true;
	StartLoad();
}

void CGuild::CRequestsManager::StartLoad()
{
	++m_LoadGeneration;
	const uint64_t Generation = m_LoadGeneration;
	m_NextLoadTryTick = Instance::Server()->Tick() + (int64_t)Instance::Server()->TickSpeed() * s_GuildReadRetryIntervalSeconds;
	m_LoadRequest.Cancel();
	m_LoadRequest = GuildDb::ReadInvites(m_pGuild->GetID());
	m_LoadRequest.Then([this, Lifetime = m_pGuild->GetLifetime(), Generation](Db::CResultSet&& Requests)
	{
		const auto pLifetime = Lifetime.lock();
		if(!pLifetime || !pLifetime->m_Alive || Generation != m_LoadGeneration)
			return;

		if(!Requests.Ok())
		{
			++m_LoadAttempts;
			const bool Slow = m_LoadAttempts >= s_GuildReadFastRetryCount;
			const int Seconds = Slow ? s_GuildReadSlowRetryIntervalSeconds : s_GuildReadRetryIntervalSeconds;
			m_NextLoadTryTick = Instance::Server()->Tick() + (int64_t)Instance::Server()->TickSpeed() * Seconds;
			if(m_LoadAttempts == 1)
				dbg_msg("guild", "failed to read the invites of guild %d; will retry asynchronously", m_pGuild->GetID());
			return;
		}

		m_LoadPending = false;
		m_LoadAttempts = 0;
		while(Requests.Next())
		{
			const int UserID = Requests.GetInt("UserID");
			if(FindRequest(UserID) == m_aRequestsJoin.end())
				m_aRequestsJoin.push_back(new RequestData(UserID));
		}
	});
}

void CGuild::CRequestsManager::TickLoadRetry()
{
	if(!m_LoadPending || Instance::Server()->Tick() < m_NextLoadTryTick)
		return;
	StartLoad();
}

CGuild::RequestsContainer::iterator CGuild::CRequestsManager::FindRequest(int AccountID)
{
	return std::find_if(m_aRequestsJoin.begin(), m_aRequestsJoin.end(), [AccountID](const RequestData* pRequest)
	{
		return pRequest->GetFromUID() == AccountID;
	});
}

GuildResult CGuild::CRequestsManager::Request(int FromUID)
{
	// Check if the invite already exists in the guild's invites container
	if(FindRequest(FromUID) != m_aRequestsJoin.end())
		return GuildResult::MEMBER_REQUEST_ALREADY_SEND;

	// Check if the guild's member list has free slots
	if(!m_pGuild->GetMembers()->HasFreeSlots())
		return GuildResult::MEMBER_NO_AVAILABLE_SLOTS;

	// Add the invite to the guild's history and send a chat message
	const char* pFromNickname = Instance::Server()->GetAccountNickname(FromUID);
	m_pGuild->GetLogger()->Add(LOGFLAG_MEMBERS_CHANGES, "invitation to join from '%s'.", pFromNickname);
	GS()->ChatGuild(m_pGuild->GetID(), "invitation to join from '{~}'.", pFromNickname);

	// Create a new invite data object and add it to the guild's invites container
	m_aRequestsJoin.push_back(new RequestData(FromUID));

	// Insert the invite into the database
	GuildDb::CreateInvite(m_pGuild->GetID(), FromUID);
	return GuildResult::MEMBER_SUCCESSFUL;
}

GuildResult CGuild::CRequestsManager::Accept(int UserID, const CMember* pFromMember)
{
	// Find the request with the given UserID in the m_aRequestsJoin vector
	auto Iter = FindRequest(UserID);

	// Process the request if it exists
	if(Iter != m_aRequestsJoin.end())
	{
		// Remove the request from the database and delete it from memory
		GuildDb::DeleteInvite(m_pGuild->GetID(), (*Iter)->GetFromUID());
		delete (*Iter);
		m_aRequestsJoin.erase(Iter);

		// Try to add the user to the guild as a member if the user is successfully added as a member and pFromMember is not null
		GuildResult Result = m_pGuild->GetMembers()->Join(UserID);
		if(Result == GuildResult::MEMBER_SUCCESSFUL && pFromMember)
		{
			// Get the nicknames of the users
			const char* pFromNickname = Instance::Server()->GetAccountNickname(UserID);
			const char* pByNickname = Instance::Server()->GetAccountNickname(pFromMember->GetAccountID());

			// Add a history entry and send a guild chat message
			m_pGuild->GetLogger()->Add(LOGFLAG_MEMBERS_CHANGES, "'%s' accepted invitation from '%s'.", pByNickname, pFromNickname);
			GS()->ChatGuild(m_pGuild->GetID(), "'{~}' accepted invitation from '{~}'.", pByNickname, pFromNickname);
		}

		return Result;
	}

	return GuildResult::MEMBER_UNDEFINED_ERROR;
}

void CGuild::CRequestsManager::Deny(int UserID, const CMember* pFromMember)
{
	// Find the request in m_aRequestsJoin that matches the UserID
	auto Iter = FindRequest(UserID);

	// If the request was found
	if(Iter != m_aRequestsJoin.end())
	{
		// Remove the request from the database
		GuildDb::DeleteInvite(m_pGuild->GetID(), (*Iter)->GetFromUID());

		// If pFromMember exists
		if(pFromMember)
		{
			// Get the nicknames of the users
			const char* pFromNickname = Instance::Server()->GetAccountNickname(UserID);
			const char* pByNickname = Instance::Server()->GetAccountNickname(pFromMember->GetAccountID());

			// Send a message to the user and the guild
			GS()->ChatAccount(UserID, "'{~}' denied your invitation to join a guild '{~}'.", pByNickname, m_pGuild->GetName());
			m_pGuild->GetLogger()->Add(LOGFLAG_MEMBERS_CHANGES, "'%s' denied invitation from '%s'.", pByNickname, pFromNickname);
			GS()->ChatGuild(m_pGuild->GetID(), "'{~}' denied invitation from '{~}'.", pByNickname, pFromNickname);
		}

		// Delete the request and remove it from m_aRequestsJoin
		delete (*Iter);
		m_aRequestsJoin.erase(Iter);
	}
}
