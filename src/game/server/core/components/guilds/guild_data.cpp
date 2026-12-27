#include <game/server/core/balance/tuning_store.h>
/* (c) Magnus Auvinen. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at teeworlds.com.                */
#include "guild_data.h"

#include "guild_db.h"
#include <base/system.h>
#include <game/server/gamecontext.h>
#include <game/server/core/components/mails/mail_wrapper.h>
#include <game/server/core/components/guilds/guild_manager.h>

#include <algorithm>
#include <ranges>

namespace
{
	constexpr int s_MySqlDuplicateKeyError = 1062;
	constexpr int s_RankCreateIdAttempts = 10;
	// A timed-out insert can commit up to the 30s SQL timeout after the check
	// starts. Missing-row checks use the shared retry cadence, so this many
	// checks cover more than 60 seconds before failure is reported.
	constexpr int s_RankCreateMissingChecks = 8;
	constexpr size_t s_BankOperationIDBytes = 16;

	std::string MakeBankOperationID()
	{
		unsigned char aBytes[s_BankOperationIDBytes];
		secure_random_fill(aBytes, sizeof(aBytes));
		static constexpr char s_aHex[] = "0123456789abcdef";
		std::string Result;
		Result.reserve(sizeof(aBytes) * 2);
		for(const unsigned char Byte : aBytes)
		{
			Result.push_back(s_aHex[Byte >> 4]);
			Result.push_back(s_aHex[Byte & 0x0f]);
		}
		return Result;
	}

	void PublishGuildUpdate(int WorldID, int GuildID)
	{
		// A delayed write of a guild that was disbanded must not make other
		// servers retry a row that no longer exists.
		const auto& Guilds = CGuild::Data();
		const bool Exists = std::any_of(Guilds.begin(), Guilds.end(), [GuildID](const CGuild* pGuild)
		{
			return pGuild->GetID() == GuildID;
		});
		if(Exists)
			Sync->Push(syncevents::GUILD_UPDATE, WorldID, GuildID);
	}

	void PublishGuildUpdateAfter(Db::CRequest Request, int WorldID, int GuildID)
	{
		Request.Then([WorldID, GuildID](Db::CResultSet&& Result)
		{
			if(!Result.Ok())
			{
				dbg_msg("guild", "failed to persist guild %d before publishing its update", GuildID);
				return;
			}
			PublishGuildUpdate(WorldID, GuildID);
		});
	}

	void ReportRankAddResult(CGS* pGS, int ClientID, const std::string& Rank, GuildResult Result)
	{
		if(ClientID < 0 || !pGS)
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
	}

	bool ParseMemberIDs(const std::string& JsonMembers, std::set<int>& IDs)
	{
		std::set<int> Parsed;
		bool Valid = false;
		const bool ParseError = mystd::json::parse(JsonMembers, [&Parsed, &Valid](nlohmann::json& pJson)
		{
			if(!pJson.is_object() || !pJson.contains("members") || !pJson["members"].is_array())
				return;
			Valid = true;
			for(auto& pMember : pJson["members"])
			{
				const int UID = pMember.value("id", -1);
				if(UID > 0)
					Parsed.insert(UID);
			}
		});
		if(ParseError || !Valid)
			return false;
		IDs = std::move(Parsed);
		return true;
	}

	bool ParseMembers(const std::string& JsonMembers, std::map<int, std::pair<GuildRankIdentifier, BigInt>>& Members)
	{
		bool Valid = false;
		const bool ParseError = mystd::json::parse(JsonMembers, [&Members, &Valid](nlohmann::json& pJson)
		{
			if(!pJson.is_object() || !pJson.contains("members") || !pJson["members"].is_array())
				return;
			Valid = true;
			for(auto& pMember : pJson["members"])
			{
				const int UID = pMember.value("id", -1);
				if(UID <= 0 || Members.contains(UID))
					continue;
				const GuildRankIdentifier RankID = pMember.value("rank_id", -1);
				const BigInt Deposit(pMember.value("deposit", BigInt(0)));
				Members[UID] = { RankID, Deposit };
			}
		});
		return !ParseError && Valid;
	}
}

void CGuildAsyncRead::Load(int GuildID, const char* pWhat, std::weak_ptr<SGuildAsyncLifetime> Lifetime,
	std::function<Db::CRequest()> Query, std::function<void(Db::CResultSet&)> Consume)
{
	m_GuildID = GuildID;
	m_pWhat = pWhat;
	m_Lifetime = std::move(Lifetime);
	m_Query = std::move(Query);
	m_Consume = std::move(Consume);
	m_Pending = true;
	m_Retry.Start(Instance::Server()->Tick());
	Start();
}

void CGuildAsyncRead::Tick()
{
	// One request at a time: a slow answer is waited for, not asked again.
	if(m_Pending && !m_InFlight && m_Retry.Due(Instance::Server()->Tick()))
		Start();
}

void CGuildAsyncRead::Start()
{
	// The answer must not read a member that is already freed, so the lifetime is
	// copied into the callback and checked before anything else.
	++m_Generation;
	const uint64_t Generation = m_Generation;
	const auto Lifetime = m_Lifetime;
	m_InFlight = true;
	m_Request.Cancel();
	m_Request = m_Query();
	m_Request.Then([this, Lifetime, Generation](Db::CResultSet&& Result)
	{
		if(!SGuildAsyncLifetime::Alive(Lifetime) || Generation != m_Generation)
			return;

		m_InFlight = false;
		if(!Result.Ok())
		{
			m_Retry.Fail(Instance::Server()->Tick(), Instance::Server()->TickSpeed());
			if(m_Retry.ShouldLog())
				dbg_msg("guild", "failed to read the %s of guild %d; will retry asynchronously", m_pWhat, m_GuildID);
			return;
		}

		m_Pending = false;
		m_Retry.Start(Instance::Server()->Tick());
		m_Consume(Result);
	});
}

CGS* CGuild::GS() const { return (CGS*)Instance::GameServerPlayer(m_pHouse != nullptr ? m_pHouse->GetWorldID() : INITIALIZER_WORLD_ID); }

CGuild::~CGuild()
{
	// A cancelled request still answers. Mark the guild dead first, so every
	// callback that is delivered after this point stops without touching it.
	m_pLifetime->m_Alive = false;
	CancelReconcile();
	delete m_pMembers;
	delete m_pLogger;
	delete m_pRanks;
	delete m_pBankManager;
}

void CGuild::InitAsync(const std::string& Name, const std::string& JsonMembers, GuildRankIdentifier DefaultRankID,
	int Level, uint64_t Experience, int Score, int LeaderUID, const BigInt& Bank, int64_t Logflag,
	const Db::CResultSet* pResult, std::function<void(bool)> OnComplete)
{
	// The managers replaced below may still have callbacks in flight. Mark the
	// old lifetime dead first, so those callbacks stop before touching freed data.
	m_pLifetime->m_Alive = false;
	m_pLifetime = std::make_shared<SGuildAsyncLifetime>();
	CancelReconcile();

	m_Ready = false;
	m_LoadFailed = false;
	m_LoadingMemberIDs.clear();
	ParseMemberIDs(JsonMembers, m_LoadingMemberIDs);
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
			if(!Success || !m_pRanks || !m_pRanks->GetDefaultRank())
			{
				m_LoadFailed = true;
				dbg_msg("guild", "failed to load ranks for guild %d", m_ID);
				if(OnComplete)
					OnComplete(false);
				return;
			}
			m_LoadFailed = false;
			m_Ready = true;
			m_LoadingMemberIDs.clear();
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
	// have loaded. A failed refresh leaves the old ranks and members in place.
	CancelReconcile();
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
	std::set<int> NewLoadingIDs;
	if(ParseMemberIDs(Members, NewLoadingIDs))
		m_LoadingMemberIDs = std::move(NewLoadingIDs);
	const GuildRankIdentifier DefaultRankID = Result.GetInt("DefaultRankID");
	m_pRanks->ReloadFromDatabaseAsync(DefaultRankID, Members,
		[this, OnComplete = std::move(OnComplete), WasReady](bool Success) mutable
		{
			if(!Success || !m_pRanks || !m_pRanks->GetDefaultRank())
			{
				// The old ranks and members were not replaced. Keep serving them
				// and let the manager retry the read.
				m_LoadFailed = !WasReady;
				m_Ready = WasReady;
				// Keep the ids from the new row until a reload succeeds. A member
				// added by that row must not join another guild in the meantime.
				dbg_msg("guild", "failed to refresh ranks for guild %d", m_ID);
				if(OnComplete)
					OnComplete(false);
				return;
			}
			m_LoadFailed = false;
			m_Ready = true;
			m_LoadingMemberIDs.clear();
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
	if(m_pBankManager->Spend(Price, [this, Lifetime = m_pLifetime, Type]()
	{
		if(!SGuildAsyncLifetime::Alive(Lifetime))
			return;

		auto& Field = m_UpgradesData.getField<int>((size_t)Type);
		if(Field.m_Value <= 0)
			return;
		Field.m_Value -= 1;
		PublishGuildUpdateAfter(
			GuildDb::SaveUpgradeField(m_ID, Field.getFieldName(), Field.m_Value),
			GS()->GetWorldID(), m_ID);
		m_pLogger->Add(LOGFLAG_UPGRADES_CHANGES, "'%s' upgrade charge was rejected; restored to %d level", Field.getDescription(), Field.m_Value);
		GS()->ChatGuild(m_ID, "The bank charge failed. '{}' was restored to {} level.", Field.getDescription(), Field.m_Value);
	}))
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
	auto ExperienceNeed = TuningStore::Experience(m_Level);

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
		ExperienceNeed = TuningStore::Experience(m_Level);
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
	if(GetBankManager()->Spend((*IterHouse)->GetInitialFee(), [this, Lifetime = m_pLifetime, HouseID]()
	{
		if(!SGuildAsyncLifetime::Alive(Lifetime) || !m_pHouse || m_pHouse->GetID() != HouseID)
			return;

		auto* pHouse = m_pHouse;
		pHouse->GetDoorManager()->CloseAll();
		pHouse->UpdateGuild(nullptr);
		m_pHouse = nullptr;
		Links::Remove("guild_house", m_ID, HouseID);
		GuildDb::SaveHouseRentDays(0, HouseID);
		m_pLogger->Add(LOGFLAG_GUILD_MAIN_CHANGES, "House purchase charge was rejected; the house was released.");
		GS()->ChatGuild(m_ID, "The house purchase charge failed. The house was released.");
	}))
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
	const auto* pInfo = FindGuildProgression(Type);
	if(!pInfo)
		return false;

	auto& Field = m_UpgradesData.getField<int>((size_t)Type);
	const int Price = GetProgressionPrice(Type);
	if(Field.m_Value >= GUILD_PROGRESSION_MAX_LEVEL || m_pBankManager->IsProgressionBusy() || m_pBankManager->GetAvailable() < Price)
		return false;

	// The charge and the new level are one write. The transaction reads the row
	// under a lock and only commits while the level is still this one, so a
	// second server cannot sell the level twice.
	const int ExpectedLevel = Field.m_Value;
	const int NewLevel = ExpectedLevel + 1;
	const char* pName = pInfo->Name;
	m_pBankManager->QueueProgression([this, Lifetime = m_pLifetime, Type, ExpectedLevel, NewLevel, Price, pName]()
	{
		if(!SGuildAsyncLifetime::Alive(Lifetime))
			return;

		auto& Field = m_UpgradesData.getField<int>((size_t)Type);
		if(Field.m_Value != ExpectedLevel || !m_pBankManager->ReserveProgression(Price))
		{
			m_pBankManager->CompleteProgression(false, BigInt(0));
			return;
		}

		auto pNewBank = std::make_shared<std::string>();
		GuildDb::UpgradeProgression(m_ID, Field.getFieldName(), ExpectedLevel, std::to_string(Price), pNewBank)
			.Then([this, Lifetime, Type, ExpectedLevel, NewLevel, pName, pNewBank](Db::CResultSet&& Result)
			{
				if(!SGuildAsyncLifetime::Alive(Lifetime))
					return;
				if(!Result.Changed() || !pNewBank || pNewBank->empty())
				{
					// The row no longer matches the read level, or the write failed.
					// The outcome can be unknown after a timeout, so read the row back.
					dbg_msg("guild", "progression purchase for guild %d was not committed", m_ID);
					m_pBankManager->CompleteProgression(false, BigInt(0), true);
					return;
				}

				auto& Field = m_UpgradesData.getField<int>((size_t)Type);
				if(Field.m_Value != ExpectedLevel)
				{
					m_pBankManager->CompleteProgression(false, BigInt(0), true);
					return;
				}

				Field.m_Value = NewLevel;
				m_pBankManager->CompleteProgression(true, BigInt(*pNewBank));
				Sync->Push(syncevents::GUILD_UPDATE, GS()->GetWorldID(), m_ID);
				m_pLogger->Add(LOGFLAG_UPGRADES_CHANGES, "guild progression '%s' upgraded to level %d", pName, NewLevel);
				GS()->ChatGuild(m_ID, "Guild progression '{}' reached level {}!", pName, NewLevel);
				GS()->UpdateVotesIfForAll(MENU_GUILD_PROGRESSION_TREE);
				GS()->UpdateVotesIfForAll(MENU_GUILD_PROGRESSION_ENTRY);
			});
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
		if(p->GetMembers() && p->GetMembers()->Get(AccountID) != nullptr)
			return true;
		return p->m_LoadingMemberIDs.contains(AccountID);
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
	{
		m_pMembers->GetRequests()->TickLoadRetry();
		m_pMembers->TickSaveRetry();
	}
	if(m_pRanks)
		m_pRanks->TickRankCheckRetry();
	if(m_pBankManager)
		m_pBankManager->TickRetry();
	if(m_ReconcilePending && !m_ReconcileInFlight && m_ReconcileRetry.Due(Instance::Server()->Tick()))
		StartReconcile();
}

void CGuild::CancelReconcile()
{
	++m_ReconcileGeneration;
	m_ReconcileRequest.Cancel();
	m_ReconcilePending = false;
	m_ReconcileInFlight = false;
	m_ReconcileInFlightGeneration = 0;
	m_ReconcileRetry = {};
}

void CGuild::ReconcileFromDatabase()
{
	m_ReconcilePending = true;
	++m_ReconcileGeneration;
	if(m_ReconcileInFlight)
		return;
	m_ReconcileRetry.Start(Instance::Server()->Tick());
	StartReconcile();
}

void CGuild::StartReconcile()
{
	if(!m_ReconcilePending || m_ReconcileInFlight)
		return;

	m_ReconcilePending = false;
	m_ReconcileInFlight = true;
	const uint64_t Generation = m_ReconcileGeneration;
	m_ReconcileInFlightGeneration = Generation;
	const auto Lifetime = m_pLifetime;
	m_ReconcileRequest = GuildDb::ReadGuild(m_ID);
	m_ReconcileRequest.Then([this, Lifetime, Generation](Db::CResultSet&& Result)
	{
		if(!SGuildAsyncLifetime::Alive(Lifetime))
			return;

		if(Generation != m_ReconcileGeneration)
		{
			// A newer failure asked for another read while this one was running.
			if(m_ReconcileInFlight && m_ReconcileInFlightGeneration == Generation)
			{
				m_ReconcileInFlight = false;
				m_ReconcileInFlightGeneration = 0;
				if(m_ReconcilePending)
					StartReconcile();
			}
			return;
		}

		m_ReconcileInFlight = false;
		m_ReconcileInFlightGeneration = 0;
		if(!Result.Ok())
		{
			m_ReconcilePending = true;
			m_ReconcileRetry.Fail(Instance::Server()->Tick(), Instance::Server()->TickSpeed());
			if(m_ReconcileRetry.ShouldLog())
				dbg_msg("guild", "failed to reconcile guild %d; will retry asynchronously", m_ID);
			return;
		}
		if(!Result.HasRows())
		{
			dbg_msg("guild", "guild %d no longer exists during reconcile", m_ID);
			return;
		}

		m_ReconcileRetry.Start(Instance::Server()->Tick());
		for(const auto& Info : s_aGuildProgressions)
		{
			auto& Field = m_UpgradesData.getField<int>((size_t)Info.Type);
			Field.m_Value = Result.GetInt(Field.getFieldName());
		}
		if(m_pBankManager)
			m_pBankManager->SetValue(Result.GetBigInt("Bank"));
	});
}

/* -------------------------------------
 * Bank impl
 * ------------------------------------- */
CGS* CGuild::CBank::GS() const
{
	return m_pGuild->GS();
}

void CGuild::CBank::Recalculate()
{
	m_Value = m_Confirmed;
	for(const auto& Pending : m_PendingDeltas)
		m_Value += Pending.m_Delta;
	if(m_ChangeInFlight)
		m_Value += m_InFlightDelta;
	if(m_ProgressionInFlight)
		m_Value -= m_ProgressionCost;
}

BigInt CGuild::CBank::GetAvailable() const
{
	if(m_NeedsReconcile)
		return BigInt(0);

	// Only confirmed gold can be spent. Pending deposits are not in the row yet,
	// while pending and in-flight withdrawals are already promised.
	BigInt Available = m_Confirmed;
	for(const auto& Pending : m_PendingDeltas)
	{
		if(Pending.m_Delta < 0)
			Available += Pending.m_Delta;
	}
	if(m_ChangeInFlight && m_InFlightDelta < 0)
		Available += m_InFlightDelta;
	if(m_ProgressionInFlight)
		Available -= m_ProgressionCost;
	return Available;
}

void CGuild::CBank::SetValue(const BigInt& Value)
{
	m_Confirmed = Value;
	++m_StateVersion;
	m_ChangeRetry.Start(Instance::Server()->Tick());
	m_NeedsReconcile = false;
	m_ChangeRetryPending = false;
	m_Value = Value;
	for(const auto& Pending : m_PendingDeltas)
		m_Value += Pending.m_Delta;
	if(m_ProgressionInFlight)
		m_Value -= m_ProgressionCost;
	// The row may already contain the in-flight delta, so do not add it here.
	if(!m_ChangeInFlight && !m_ProgressionInFlight)
		SendNextDelta();
}

void CGuild::CBank::QueueDelta(const BigInt& Delta, std::function<void()> OnFailed)
{
	m_PendingDeltas.push_back({Delta, MakeBankOperationID(), 0, std::move(OnFailed)});
	if(!m_ChangeInFlight && !m_ProgressionInFlight && !m_NeedsReconcile && !m_ConfirmPending)
		SendNextDelta();
}

void CGuild::CBank::QueueProgression(std::function<void()> Start)
{
	m_PendingProgressions.push_back(std::move(Start));
	if(!m_ChangeInFlight && !m_ProgressionInFlight && !m_NeedsReconcile && !m_ConfirmPending && m_PendingDeltas.empty())
		RunNextProgression();
}

void CGuild::CBank::RunNextProgression()
{
	if(m_ChangeInFlight || m_ProgressionInFlight || m_NeedsReconcile || m_ConfirmPending || !m_PendingDeltas.empty() || m_PendingProgressions.empty())
		return;

	m_ProgressionInFlight = true;
	auto Start = std::move(m_PendingProgressions.front());
	m_PendingProgressions.pop_front();
	Start();
}

void CGuild::CBank::CompleteProgression(bool Success, const BigInt& NewBank, bool Reconcile)
{
	m_ProgressionInFlight = false;
	m_ProgressionCost = 0;
	if(Success)
	{
		m_Confirmed = NewBank;
		++m_StateVersion;
		m_NeedsReconcile = false;
	}
	else if(Reconcile)
	{
		m_NeedsReconcile = true;
	}
	Recalculate();
	if(m_NeedsReconcile)
		m_pGuild->ReconcileFromDatabase();
	else
		SendNextDelta();
}

void CGuild::CBank::TickRetry()
{
	const int64_t Tick = Instance::Server()->Tick();
	if(m_ConfirmPending)
	{
		if(!m_ConfirmInFlight && !m_ChangeInFlight && !m_ProgressionInFlight && !m_NeedsReconcile && m_ConfirmRetry.Due(Tick))
			StartConfirmCheck();
		return;
	}
	if(!m_ChangeRetryPending || m_ChangeInFlight || m_ProgressionInFlight || m_NeedsReconcile)
		return;
	if(m_ChangeRetry.Due(Tick))
		SendNextDelta();
}

bool CGuild::CBank::IsExpired(const SDelta& Pending) const
{
	return Pending.m_RetryDeadline > 0 && Instance::Server()->Tick() >= Pending.m_RetryDeadline;
}

void CGuild::CBank::StartExpiryConfirm()
{
	dbg_msg("guild", "bank operation for guild %d expired; confirming the result after the SQL timeout", m_pGuild->GetID());
	m_ChangeRetryPending = false;
	m_ConfirmPending = true;
	m_ConfirmInFlight = false;
	m_ConfirmRetry.StartIn(Instance::Server()->Tick(), Instance::Server()->TickSpeed(), GUILD_BANK_CONFIRM_DELAY_SECONDS);
	Recalculate();
}

void CGuild::CBank::StartConfirmCheck()
{
	m_ConfirmInFlight = true;
	const std::string OpID = m_PendingDeltas.front().m_OpID;
	m_ConfirmRequest = GuildDb::HasBankOp(m_pGuild->GetID(), OpID);
	m_ConfirmRequest.Then([this, Lifetime = m_pGuild->GetLifetime(), OpID](Db::CResultSet&& Result)
	{
		if(!SGuildAsyncLifetime::Alive(Lifetime))
			return;

		m_ConfirmInFlight = false;
		if(!m_ConfirmPending || m_PendingDeltas.empty() || m_PendingDeltas.front().m_OpID != OpID)
			return;
		if(!Result.Ok())
		{
			m_ConfirmRetry.Fail(Instance::Server()->Tick(), Instance::Server()->TickSpeed());
			if(m_ConfirmRetry.ShouldLog())
				dbg_msg("guild", "failed to confirm guild %d bank operation; will retry asynchronously", m_pGuild->GetID());
			return;
		}

		m_ConfirmRetry.Start(Instance::Server()->Tick());
		m_ConfirmPending = false;
		if(Result.HasRows())
		{
			dbg_msg("guild", "bank operation for guild %d committed; reconciling the bank", m_pGuild->GetID());
			m_PendingDeltas.pop_front();
			m_ChangeRetryPending = false;
			m_ChangeRetry.Start(Instance::Server()->Tick());
			m_NeedsReconcile = true;
			Recalculate();
			m_pGuild->ReconcileFromDatabase();
			return;
		}

		// The operation ID is absent after the retry limit and the SQL timeout.
		// The caller effect is already applied, so apply the same logical bank
		// operation again with a fresh retry window. The same ID keeps a late
		// commit of this new attempt idempotent.
		dbg_msg("guild", "bank operation for guild %d did not commit; applying it again", m_pGuild->GetID());
		auto& Pending = m_PendingDeltas.front();
		Pending.m_RetryDeadline = 0;
		m_ChangeRetryPending = false;
		Recalculate();
		SendNextDelta();
	});
}

void CGuild::CBank::SendNextDelta()
{
	if(m_ProgressionInFlight || m_NeedsReconcile || m_ConfirmPending)
		return;
	if(m_ChangeRetryPending && !m_ChangeRetry.Due(Instance::Server()->Tick()))
		return;
	m_ChangeRetryPending = false;
	if(m_PendingDeltas.empty())
	{
		RunNextProgression();
		return;
	}
	if(IsExpired(m_PendingDeltas.front()))
	{
		StartExpiryConfirm();
		return;
	}

	m_ChangeInFlight = true;
	SDelta Pending = std::move(m_PendingDeltas.front());
	m_PendingDeltas.pop_front();
	if(Pending.m_RetryDeadline == 0)
		Pending.m_RetryDeadline = Instance::Server()->Tick() + (int64_t)Instance::Server()->TickSpeed() * GUILD_BANK_RETRY_MAX_SECONDS;
	m_InFlightDelta = Pending.m_Delta;
	const BigInt Expected = m_Confirmed;
	auto pNewBank = std::make_shared<std::string>();
	auto pApplied = std::make_shared<bool>(false);
	const int WorldID = GS()->GetWorldID();
	m_ChangeRequest = GuildDb::ChangeBank(m_pGuild->GetID(), Pending.m_OpID, Expected.to_string(), Pending.m_Delta.to_string(), pNewBank, pApplied);
	m_ChangeRequest.Then([this, Lifetime = m_pGuild->GetLifetime(), Pending, Expected, WorldID, pNewBank, pApplied](Db::CResultSet&& Result)
	{
		if(!SGuildAsyncLifetime::Alive(Lifetime))
			return;

		m_ChangeInFlight = false;
		m_InFlightDelta = 0;
		if(!Result.Ok() || !pNewBank || pNewBank->empty())
		{
			if(IsExpired(Pending))
			{
				m_PendingDeltas.push_front(Pending);
				StartExpiryConfirm();
				return;
			}
			// The answer is unknown or failed. Keep the operation ID and retry the
			// same operation: the database applies it at most once.
			m_ChangeRetryPending = true;
			m_PendingDeltas.push_front(Pending);
			m_ChangeRetry.Fail(Instance::Server()->Tick(), Instance::Server()->TickSpeed());
			if(m_ChangeRetry.ShouldLog())
				dbg_msg("guild", "failed to persist guild %d bank change; retrying the same operation", m_pGuild->GetID());
			Recalculate();
			return;
		}

		const BigInt Current(*pNewBank);
		if(*pApplied)
		{
			m_Confirmed = Current;
			++m_StateVersion;
			m_NeedsReconcile = false;
			m_ChangeRetryPending = false;
			m_ChangeRetry.Start(Instance::Server()->Tick());
			Recalculate();
			Sync->Push(syncevents::GUILD_UPDATE, WorldID, m_pGuild->GetID());
			SendNextDelta();
			return;
		}

		// Another server changed the bank, or the delta would make it negative.
		m_Confirmed = Current;
		++m_StateVersion;
		if(Current + Pending.m_Delta < 0)
		{
			dbg_msg("guild", "bank change for guild %d was rejected by the database", m_pGuild->GetID());
			m_ChangeRetryPending = false;
			m_ChangeRetry.Start(Instance::Server()->Tick());
			Recalculate();
			if(Pending.m_OnFailed)
				Pending.m_OnFailed();
			SendNextDelta();
			return;
		}
		// Retry the same operation on top of the value another server wrote.
		// An expired operation starts a fresh retry window after the database
		// confirmed that this operation did not commit.
		SDelta Retry = std::move(Pending);
		if(IsExpired(Retry))
			Retry.m_RetryDeadline = 0;
		m_PendingDeltas.push_front(std::move(Retry));
		m_ChangeRetryPending = true;
		m_ChangeRetry.Fail(Instance::Server()->Tick(), Instance::Server()->TickSpeed());
		Recalculate();
	});
}

void CGuild::CBank::Add(const BigInt& Value)
{
	m_Value += Value;
	QueueDelta(Value);
}

bool CGuild::CBank::Spend(const BigInt& Value, std::function<void()> OnFailed)
{
	if(Value <= 0 || GetAvailable() < Value)
		return false;

	m_Value -= Value;
	QueueDelta(-Value, std::move(OnFailed));
	return true;
}

bool CGuild::CBank::ReserveProgression(const BigInt& Cost)
{
	if(m_ProgressionCost != 0 || GetAvailable() < Cost)
		return false;

	m_ProgressionCost = Cost;
	m_Value -= Cost;
	return true;
}

/* -------------------------------------
 * Logger impl
 * ------------------------------------- */
CGuild::CLogEntry::CLogEntry(CGuild* pGuild, int64_t Logflag) : m_pGuild(pGuild)
{
	SetLogFlag(Logflag);
}

void CGuild::CLogEntry::LoadFromDatabaseAsync()
{
	m_Read.Load(m_pGuild->GetID(), "history", m_pGuild->GetLifetime(),
		[this] { return GuildDb::ReadHistory(m_pGuild->GetID(), (int)GUILD_LOGS_MAX_COUNT); },
		[this](Db::CResultSet& Logs)
		{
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

void CGuild::CLogEntry::TickLoadRetry() { m_Read.Tick(); }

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
	for(auto& pCheck : m_PendingRankChecks)
		pCheck->m_Request.Cancel();
	m_PendingRankChecks.clear();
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
	const uint64_t Generation = ++m_LoadGeneration;
	m_LoadRequest = GuildDb::ReadRanks(m_pGuild->GetID());
	m_LoadRequest.Then([this, DefaultID, MembersJson = std::move(MembersJson), Callback = std::move(Callback),
		Lifetime = m_pGuild->GetLifetime(), Generation](Db::CResultSet&& Ranks) mutable
	{
		if(!SGuildAsyncLifetime::Alive(Lifetime) || Generation != m_LoadGeneration)
			return;

		if(!Ranks.Ok())
		{
			if(Callback)
				Callback(false);
			return;
		}

		// Validate the member row before replacing the ranks, so a malformed row
		// leaves the old ranks and members intact instead of dangling pointers.
		std::map<int, std::pair<GuildRankIdentifier, BigInt>> FreshMembers;
		if(!ParseMembers(MembersJson, FreshMembers) || m_pGuild->GetMembers()->IsSavePending())
		{
			if(Callback)
				Callback(false);
			return;
		}

		if(!Ranks.HasRows())
		{
			// A guild without rank rows cannot become ready until a default rank exists.
			// Keep any existing cache intact until creation finishes.
			AddRank(DEFAULT_GUILD_RANK_NAME, -1, 0,
				[this, DefaultID, MembersJson = std::move(MembersJson), Callback = std::move(Callback),
				Lifetime, Generation](bool Created, GuildRankIdentifier RankID, const std::string& RankName, int64_t Rights) mutable
			{
				if(!SGuildAsyncLifetime::Alive(Lifetime) || Generation != m_LoadGeneration)
					return;

				std::map<int, std::pair<GuildRankIdentifier, BigInt>> PendingMembers;
				if(!Created || !ParseMembers(MembersJson, PendingMembers) || m_pGuild->GetMembers()->IsSavePending())
				{
					if(Callback)
						Callback(false);
					return;
				}

				ClearRanks();
				m_pDefaultRank = m_aRanks.emplace_back(new CRank(RankID, std::string(RankName), Rights, m_pGuild));
				m_pGuild->GetMembers()->ReloadMembers(MembersJson);
				UpdateDefaultRank();
				dbg_msg("guild", "created default rank '%s' (%d) for guild %d", RankName.c_str(), RankID, m_pGuild->GetID());
				if(Callback)
					Callback(true);

				bool PersistRepaired = (DefaultID != RankID);
				for(const auto& [AccountID, Data] : PendingMembers)
				{
					if(Data.first != RankID)
					{
						m_pGuild->GetMembers()->MarkMemberChanged(AccountID, GUILD_MEMBER_CHANGE_RANK);
						PersistRepaired = true;
					}
				}
				if(PersistRepaired)
					m_pGuild->GetMembers()->Save();
			});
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
	if(!m_pDefaultRank)
	{
		if(m_aRanks.empty())
			return;
		m_pDefaultRank = m_aRanks.front();
	}

	for(const auto& [AccountID, pMember] : m_pGuild->GetMembers()->GetContainer())
	{
		if(!pMember->GetRank())
			pMember->ReloadData(m_pDefaultRank, pMember->GetDeposit());
	}
}

void CGuild::CRanksManager::Add(const std::string& Rank, int ClientID)
{
	// check length
	const int LengthRank = str_length(Rank.c_str());
	if(LengthRank < 2 || LengthRank > MAX_NAME_LENGTH)
	{
		ReportRankAddResult(GS(), ClientID, Rank, GuildResult::RANK_WRONG_NUMBER_OF_CHAR_IN_NAME);
		return;
	}

	// check if the rank already exists or is being created
	if(Get(Rank) || m_PendingRankNames.contains(Rank))
	{
		ReportRankAddResult(GS(), ClientID, Rank, GuildResult::RANK_ADD_ALREADY_EXISTS);
		return;
	}

	// check if the rank total count has reached the limit
	if((int)m_aRanks.size() >= GUILD_RANKS_MAX_COUNT)
	{
		ReportRankAddResult(GS(), ClientID, Rank, GuildResult::RANK_ADD_LIMIT_HAS_REACHED);
		return;
	}

	m_PendingRankNames.insert(Rank);
	AddRank(Rank, ClientID, 0);
}

void CGuild::CRanksManager::FailRankAdd(const std::string& Rank, int ClientID, const RankCreateCallback& OnCreated)
{
	if(OnCreated)
		OnCreated(false, 0, {}, 0);
	else
		FinishRankAdd(Rank, ClientID, GuildResult::MEMBER_UNDEFINED_ERROR);
}

void CGuild::CRanksManager::FinishRankAdd(const std::string& Rank, int ClientID, GuildResult Result, const char* pDisplayRank)
{
	m_PendingRankNames.erase(Rank);
	const std::string DisplayRank = pDisplayRank ? std::string(pDisplayRank) : Rank;
	ReportRankAddResult(GS(), ClientID, DisplayRank, Result);
}

void CGuild::CRanksManager::AddRank(const std::string& Rank, int ClientID, int Attempts, RankCreateCallback OnCreated)
{
	if(!OnCreated)
	{
		if(Get(Rank))
		{
			FinishRankAdd(Rank, ClientID, GuildResult::RANK_ADD_ALREADY_EXISTS);
			return;
		}
		if((int)m_aRanks.size() >= GUILD_RANKS_MAX_COUNT)
		{
			FinishRankAdd(Rank, ClientID, GuildResult::RANK_ADD_LIMIT_HAS_REACHED);
			return;
		}
	}

	const auto Lifetime = m_pGuild->GetLifetime();
	const GuildIdentifier GuildID = m_pGuild->GetID();

	// the rank gets the next free id, which is read before the rank is written
	GuildDb::ReadNextRankID()
		.Then([this, Lifetime, GuildID, Rank, ClientID, Attempts, OnCreated = std::move(OnCreated)](Db::CResultSet&& NextRank) mutable
	{
		if(!SGuildAsyncLifetime::Alive(Lifetime))
			return;

		if(!NextRank.Ok() || !NextRank.HasRows() || NextRank.GetInt("NextID") <= 0)
		{
			dbg_msg("guild", "failed to read next rank id for guild %d", GuildID);
			FailRankAdd(Rank, ClientID, OnCreated);
			return;
		}

		const int InitID = NextRank.GetInt("NextID");

		GuildDb::CreateRank(InitID, static_cast<int64_t>(RANKFLAG_RIGHT_DEFAULT), GuildID, Rank)
			.Then([this, Lifetime, GuildID, Rank, ClientID, InitID, Attempts, OnCreated = std::move(OnCreated)](Db::CResultSet&& Result) mutable
		{
			if(!SGuildAsyncLifetime::Alive(Lifetime))
				return;

			if(!Result.Ok())
			{
				// A duplicate key confirms this insert did not run. Another server
				// may have taken this id; read the next one and retry.
				if(Result.Error().m_Code == s_MySqlDuplicateKeyError)
				{
					if(Attempts + 1 < s_RankCreateIdAttempts)
					{
						AddRank(Rank, ClientID, Attempts + 1, std::move(OnCreated));
						return;
					}
					dbg_msg("guild", "failed to create rank for guild %d", GuildID);
					FailRankAdd(Rank, ClientID, OnCreated);
					return;
				}

				// A timeout or connection error can arrive after the insert
				// committed. Check the row before reporting failure.
				dbg_msg("guild", "rank creation for guild %d returned an error; checking whether it committed", GuildID);
				StartRankCheck(Rank, ClientID, InitID, std::move(OnCreated));
				return;
			}
			if(!Result.Changed())
			{
				FailRankAdd(Rank, ClientID, OnCreated);
				return;
			}

			if(OnCreated)
			{
				OnCreated(true, InitID, Rank, RANKFLAG_RIGHT_DEFAULT);
				return;
			}
			CompleteRankAdd(GuildID, InitID, Rank, RANKFLAG_RIGHT_DEFAULT, Rank, ClientID, true);
		});
	});
}

void CGuild::CRanksManager::StartRankCheck(const std::string& Rank, int ClientID, int RankID, RankCreateCallback OnCreated)
{
	auto pCheck = std::make_shared<SRankCheck>();
	pCheck->m_Rank = Rank;
	pCheck->m_ClientID = ClientID;
	pCheck->m_RankID = RankID;
	pCheck->m_OnCreated = std::move(OnCreated);
	pCheck->m_Retry.Start(Instance::Server()->Tick());
	m_PendingRankChecks.push_back(pCheck);
	CheckRankCreated(pCheck);
}

void CGuild::CRanksManager::CheckRankCreated(const std::shared_ptr<SRankCheck>& pCheck)
{
	if(pCheck->m_InFlight)
		return;
	pCheck->m_InFlight = true;
	const auto Lifetime = m_pGuild->GetLifetime();
	const GuildIdentifier GuildID = m_pGuild->GetID();
	pCheck->m_Request = GuildDb::FindRank(GuildID, pCheck->m_RankID, pCheck->m_Rank);
	pCheck->m_Request.Then([this, Lifetime, GuildID, pCheck](Db::CResultSet&& Result)
	{
		if(!SGuildAsyncLifetime::Alive(Lifetime))
			return;

		pCheck->m_InFlight = false;
		const auto RemovePendingCheck = [this, &pCheck]()
		{
			const auto It = std::find(m_PendingRankChecks.begin(), m_PendingRankChecks.end(), pCheck);
			if(It != m_PendingRankChecks.end())
				m_PendingRankChecks.erase(It);
		};
		if(!Result.Ok())
		{
			// The check itself failed, so the insert is still unconfirmed. Keep
			// checking instead of reporting a failure that may be wrong.
			pCheck->m_Retry.Fail(Instance::Server()->Tick(), Instance::Server()->TickSpeed());
			if(pCheck->m_Retry.ShouldLog())
				dbg_msg("guild", "failed to check created rank for guild %d; will retry asynchronously", GuildID);
			return;
		}

		bool Found = false;
		bool FoundByID = false;
		GuildRankIdentifier FoundID = pCheck->m_RankID;
		std::string FoundName = pCheck->m_Rank;
		int64_t FoundRights = RANKFLAG_RIGHT_DEFAULT;
		while(Result.Next())
		{
			const GuildRankIdentifier RowID = Result.GetInt("ID");
			const std::string RowName = Result.GetString("Name");
			const int64_t RowRights = Result.GetInt64("Rights");
			if(RowID == pCheck->m_RankID)
			{
				Found = true;
				FoundByID = true;
				FoundID = RowID;
				FoundName = RowName;
				FoundRights = RowRights;
				break;
			}
			if(!Found)
			{
				Found = true;
				FoundID = RowID;
				FoundName = RowName;
				FoundRights = RowRights;
			}
		}
		if(!Found)
		{
			// A timed-out insert can commit after this read. Check again over a
			// window longer than the SQL timeout before reporting failure.
			++pCheck->m_MissingChecks;
			if(pCheck->m_MissingChecks < s_RankCreateMissingChecks)
			{
				pCheck->m_Retry.Fail(Instance::Server()->Tick(), Instance::Server()->TickSpeed());
				if(pCheck->m_Retry.ShouldLog())
					dbg_msg("guild", "created rank was not found yet for guild %d; will check again", GuildID);
				return;
			}

			RemovePendingCheck();
			dbg_msg("guild", "rank creation for guild %d did not commit", GuildID);
			FailRankAdd(pCheck->m_Rank, pCheck->m_ClientID, pCheck->m_OnCreated);
			return;
		}

		RemovePendingCheck();
		if(pCheck->m_OnCreated)
		{
			pCheck->m_OnCreated(true, FoundID, FoundName, FoundRights);
			return;
		}
		CompleteRankAdd(GuildID, FoundID, FoundName, FoundRights, pCheck->m_Rank, pCheck->m_ClientID, FoundByID);
	});
}

void CGuild::CRanksManager::TickRankCheckRetry()
{
	if(m_PendingRankChecks.empty())
		return;
	const int64_t Tick = Instance::Server()->Tick();
	const auto Checks = m_PendingRankChecks;
	for(const auto& pCheck : Checks)
	{
		if(!pCheck->m_InFlight && pCheck->m_Retry.Due(Tick))
			CheckRankCreated(pCheck);
	}
}

void CGuild::CRanksManager::CompleteRankAdd(GuildIdentifier GuildID, GuildRankIdentifier RankID, const std::string& Rank,
	int64_t Rights, const std::string& PendingRank, int ClientID, bool DeleteCreatedRank)
{
	auto RemoveCreatedRank = [this, GuildID, RankID]()
	{
		CGS* pGS = GS();
		const int WorldID = pGS ? pGS->GetWorldID() : INITIALIZER_WORLD_ID;
		PublishGuildUpdateAfter(GuildDb::DeleteRank(RankID), WorldID, GuildID);
	};

	auto GuildIt = std::ranges::find_if(CGuild::Data(), [GuildID](const CGuild* pGuild) { return pGuild->GetID() == GuildID; });
	auto* pGuild = GuildIt != CGuild::Data().end() ? *GuildIt : nullptr;
	if(!pGuild)
	{
		if(DeleteCreatedRank)
			RemoveCreatedRank();
		FinishRankAdd(PendingRank, ClientID, GuildResult::MEMBER_UNDEFINED_ERROR, Rank.c_str());
		return;
	}

	auto* pRanks = pGuild->GetRanks();
	if(auto* pExisting = pRanks->Get(RankID))
	{
		// A reload may already have read the rank this request created.
		if(str_comp(pExisting->GetName(), Rank.c_str()) == 0)
		{
			FinishRankAdd(PendingRank, ClientID, GuildResult::RANK_SUCCESSFUL, pExisting->GetName());
			return;
		}
		if(DeleteCreatedRank)
			RemoveCreatedRank();
		FinishRankAdd(PendingRank, ClientID, GuildResult::MEMBER_UNDEFINED_ERROR, Rank.c_str());
		return;
	}
	if(pRanks->Get(Rank))
	{
		if(DeleteCreatedRank)
			RemoveCreatedRank();
		FinishRankAdd(PendingRank, ClientID, GuildResult::RANK_ADD_ALREADY_EXISTS, Rank.c_str());
		return;
	}

	CRank* pRank = pRanks->m_aRanks.emplace_back(new CRank(RankID, std::string(Rank), Rights, pGuild));

	// the first rank becomes the default one, members without a rank join it
	if(!pRanks->m_pDefaultRank)
	{
		pRanks->m_pDefaultRank = pRank;
		for(const auto& pIterMember : pGuild->GetMembers()->GetContainer())
		{
			const auto pMember = pIterMember.second;
			if(!pMember->GetRank())
				(void)pMember->SetRank(pRank);
		}
	}

	// send messages
	CGS* pGS = GS();
	if(pGS)
	{
		pGS->ChatGuild(GuildID, "New rank is created [{~}]!", Rank.c_str());
		pGuild->GetLogger()->Add(LOGFLAG_RANKS_CHANGES, "added rank '%s'", Rank.c_str());
		PublishGuildUpdate(pGS->GetWorldID(), GuildID);
	}
	FinishRankAdd(PendingRank, ClientID, GuildResult::RANK_SUCCESSFUL, Rank.c_str());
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
		const CRank* pMemberRank = pMember.second->GetRank();
		if(pMemberRank ? (pRank->GetID() == pMemberRank->GetID()) : (m_pDefaultRank != nullptr))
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
CGuild::CMember::CMember(CGuild* pGuild, int AccountID, CRank* pRank, const BigInt Deposit) : m_pGuild(pGuild)
{
	m_AccountID = AccountID;
	ReloadData(pRank, Deposit);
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
	m_pGuild->GetMembers()->MarkMemberChanged(m_AccountID, GUILD_MEMBER_CHANGE_RANK);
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
		m_pGuild->GetMembers()->MarkMemberChanged(m_AccountID, GUILD_MEMBER_CHANGE_DEPOSIT);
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
	auto* pGuild = m_pGuild;
	if(m_pGuild->GetBankManager()->Spend(Value, [pGuild, Lifetime = m_pGuild->GetLifetime(), AccountID = m_AccountID, Value]()
	{
		if(!SGuildAsyncLifetime::Alive(Lifetime))
			return;

		if(auto* pMember = pGuild->GetMembers()->Get(AccountID))
		{
			pMember->m_Deposit += Value;
			pGuild->GetMembers()->MarkMemberChanged(AccountID, GUILD_MEMBER_CHANGE_DEPOSIT);
			pGuild->GetMembers()->Save();
		}

		auto* pPlayer = pGuild->GS()->GetPlayerByUserID(AccountID);
		const bool TakenBack = pPlayer && pPlayer->Account()->GetTotalGold() >= Value && pPlayer->Account()->SpendCurrency(Value);
		if(!TakenBack)
		{
			dbg_msg("guild", "failed to take back withdrawn gold from account %d", AccountID);
			pGuild->GS()->ChatGuild(pGuild->GetID(), "A withdrawal of {} gold could not be reversed because the bank charge failed.", Value);
			return;
		}
		pGuild->GS()->Chat(AccountID, "Your guild withdrawal of {} gold was reversed because the bank charge failed.", Value);
		pGuild->GS()->ChatGuild(pGuild->GetID(), "A withdrawal of {} gold was reversed because the bank charge failed.", Value);
	}))
	{
		// implement the withdraw
		m_Deposit -= Value;
		pPlayer->Account()->AddGold(Value);
		m_pGuild->GetMembers()->MarkMemberChanged(m_AccountID, GUILD_MEMBER_CHANGE_DEPOSIT);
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
	m_SaveRequest.Cancel();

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
	MarkMemberChanged(AccountID, GUILD_MEMBER_CHANGE_RANK | GUILD_MEMBER_CHANGE_DEPOSIT | GUILD_MEMBER_CHANGE_JOIN);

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
		// The member is gone from the map, so this records a removal.
		MarkMemberChanged(AccountID, 0);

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
	{
		pMember->SetDeposit(0);
		MarkMemberChanged(UID, GUILD_MEMBER_CHANGE_DEPOSIT);
	}

	// Save the updated member list
	Save();
}

void CGuild::CMembersManager::ReloadMembers(const std::string& JsonMembers)
{
	// Read the member set from the row first, so a malformed or empty row cannot
	// wipe the members that are already loaded.
	std::map<int, std::pair<GuildRankIdentifier, BigInt>> FreshMembers;
	if(!ParseMembers(JsonMembers, FreshMembers))
		return;
	const auto GetMemberRank = [this](GuildRankIdentifier RankID)
	{
		CRank* pRank = m_pGuild->GetRanks()->Get(RankID);
		if(!pRank)
			pRank = m_pGuild->GetRanks()->GetDefaultRank();
		return pRank;
	};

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
		pMember->ReloadData(GetMemberRank(RankID), Deposit);
	}

	// Add the members that joined since the last read.
	for(const auto& [AccountID, Data] : FreshMembers)
	{
		if(m_apMembers.contains(AccountID))
			continue;
		m_apMembers[AccountID] = new CMember(m_pGuild, AccountID, GetMemberRank(Data.first), Data.second);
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
	m_SaveDirty = true;
	if(m_SaveInFlight)
		return;
	if(!m_SaveRetry.Due(Instance::Server()->Tick()))
		return;
	StartSave();
}

void CGuild::CMembersManager::TickSaveRetry() const
{
	if(!m_SaveDirty || m_SaveInFlight)
		return;
	if(m_SaveRetry.Due(Instance::Server()->Tick()))
		StartSave();
}

void CGuild::CMembersManager::MarkMemberChanged(int AccountID, int Fields) const
{
	// A missing member records a removal. Otherwise only the fields changed by
	// this operation are marked, so another server can merge different fields
	// of the same member. Callers that create a member also set the join flag.
	const auto It = m_apMembers.find(AccountID);
	if(It == m_apMembers.end())
	{
		SPendingMember& Pending = m_PendingMembers[AccountID];
		Pending.m_Removed = true;
		Pending.m_Fields = 0;
		m_SaveDirty = true;
		return;
	}

	const CMember* pMember = It->second;
	const CRank* pRank = pMember->GetRank();
	if(!pRank)
		return;

	SPendingMember& Pending = m_PendingMembers[AccountID];
	Pending.m_Removed = false;
	Pending.m_Fields |= Fields;
	if(Fields & GUILD_MEMBER_CHANGE_RANK)
		Pending.m_RankID = pRank->GetID();
	if(Fields & GUILD_MEMBER_CHANGE_DEPOSIT)
		Pending.m_Deposit = pMember->GetDeposit().to_string();
	m_SaveDirty = true;
}

void CGuild::CMembersManager::MergeSavingIntoPending() const
{
	// A failed save is retried. Keep changes made while it was in flight, and
	// restore only the fields of the failed save that were not changed again.
	for(const auto& [AccountID, Saved] : m_SavingMembers)
	{
		auto It = m_PendingMembers.find(AccountID);
		if(It == m_PendingMembers.end())
		{
			m_PendingMembers.emplace(AccountID, Saved);
			continue;
		}
		SPendingMember& Newer = It->second;
		if(Newer.m_Removed || Saved.m_Removed)
			continue;
		const int Missing = Saved.m_Fields & ~Newer.m_Fields;
		if(Missing & GUILD_MEMBER_CHANGE_RANK)
			Newer.m_RankID = Saved.m_RankID;
		if(Missing & GUILD_MEMBER_CHANGE_DEPOSIT)
			Newer.m_Deposit = Saved.m_Deposit;
		Newer.m_Fields |= Saved.m_Fields;
	}
}

void CGuild::CMembersManager::StartSave() const
{
	if(m_SaveInFlight)
		return;

	// The row needs the default rank before its rank ids can be saved.
	const CRank* pDefaultRank = m_pGuild->GetRanks()->GetDefaultRank();
	if(!pDefaultRank)
		return;

	m_SavingMembers = std::move(m_PendingMembers);
	m_PendingMembers.clear();
	std::vector<GuildDb::SMemberUpdate> Changes;
	Changes.reserve(m_SavingMembers.size());
	for(const auto& [AccountID, Pending] : m_SavingMembers)
	{
		Changes.push_back({ AccountID, Pending.m_RankID, Pending.m_Deposit,
			(Pending.m_Fields & GUILD_MEMBER_CHANGE_RANK) != 0,
			(Pending.m_Fields & GUILD_MEMBER_CHANGE_DEPOSIT) != 0,
			(Pending.m_Fields & GUILD_MEMBER_CHANGE_JOIN) != 0,
			Pending.m_Removed });
	}

	m_SaveInFlight = true;
	m_SaveDirty = false;
	CGS* pGS = GS();
	const int WorldID = pGS ? pGS->GetWorldID() : INITIALIZER_WORLD_ID;
	const GuildIdentifier GuildID = m_pGuild->GetID();
	m_SaveRequest = GuildDb::SaveMemberChanges(GuildID, pDefaultRank->GetID(), std::move(Changes));
	m_SaveRequest.Then([this, Lifetime = m_pGuild->GetLifetime(), WorldID, GuildID](Db::CResultSet&& Result)
	{
		if(!SGuildAsyncLifetime::Alive(Lifetime))
			return;

		m_SaveInFlight = false;
		if(!Result.Ok())
		{
			MergeSavingIntoPending();
			m_SavingMembers.clear();
			m_SaveDirty = true;
			m_SaveRetry.Fail(Instance::Server()->Tick(), Instance::Server()->TickSpeed());
			if(m_SaveRetry.ShouldLog())
				dbg_msg("guild", "failed to save members of guild %d; will retry asynchronously", GuildID);
			return;
		}

		m_SavingMembers.clear();
		m_SaveRetry.Start(Instance::Server()->Tick());
		if(m_SaveDirty || !m_PendingMembers.empty())
		{
			m_SaveDirty = true;
			StartSave();
			return;
		}

		// Publish the update only after the transaction commits. Other servers
		// reload guild state from the database when they receive GUILD_UPDATE.
		PublishGuildUpdate(WorldID, GuildID);
		// The transaction may have merged changes from another server. Refresh
		// this server too, so its cache has the same merged member list.
		if(CGS* pGS = GS())
		{
			if(auto* pManager = pGS->Core()->GuildManager())
				pManager->RefreshGuild(GuildID);
		}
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
	for(auto* p : m_aRequestsJoin)
		delete p;
	m_aRequestsJoin.clear();
}

void CGuild::CRequestsManager::LoadFromDatabaseAsync()
{
	m_Read.Load(m_pGuild->GetID(), "invites", m_pGuild->GetLifetime(),
		[this] { return GuildDb::ReadInvites(m_pGuild->GetID()); },
		[this](Db::CResultSet& Requests)
		{
			while(Requests.Next())
			{
				const int UserID = Requests.GetInt("UserID");
				if(FindRequest(UserID) == m_aRequestsJoin.end())
					m_aRequestsJoin.push_back(new RequestData(UserID));
			}
		});
}

void CGuild::CRequestsManager::TickLoadRetry() { m_Read.Tick(); }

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
