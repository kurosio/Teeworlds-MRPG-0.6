/* (c) Magnus Auvinen. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at teeworlds.com.                */
#ifndef GAME_SERVER_CORE_COMPONENTS_GUILDS_GUILD_MANAGER_H
#define GAME_SERVER_CORE_COMPONENTS_GUILDS_GUILD_MANAGER_H
#include <game/server/core/mmo_component.h>

#include <memory>
#include <span>

#include "guild_data.h"
#include <components/houses/guild_house_data.h>

namespace DbAsync { class CContextBase; }

// A guild's rows are deleted by a fixed list of queries, one request at a time.
using GuildDeleteFn = Db::CRequest (*)(int GuildID);

class CGuildManager : public MmoComponent
{
	std::unordered_set<int64_t> m_LoadedHouseLinks;
	struct SPendingGuildHouseLink
	{
		int64_t m_OwnerID {};
		int64_t m_HouseID {};
		std::string m_MetaJson {};
	};
	std::vector<SPendingGuildHouseLink> m_vPendingGuildHouseLinks;
	Db::CRequest m_InitialGuildsRequest {};
	Db::CRequest m_HouseLoadRequest {};
	int m_HouseLoadWorldID {};
	bool m_HousesLoading {};
	bool m_HousesLoaded {};
	bool m_LinksLoaded {};
	bool m_LinksFinalized {};
	int64_t m_NextHouseLoadTryTick {};
	bool m_InitialGuildsLoading {};
	bool m_InitialGuildsLoaded {};
	int64_t m_NextInitialGuildsTryTick {};

	// A sync event carries only the guild ID, and the row of a new guild may not be
	// committed when GUILD_CREATE arrives. The ID is then read again a few times
	// instead of being dropped. Reads only, one answer per try.
	struct SPendingGuildLoad
	{
		GuildIdentifier m_ID {};
		SGuildRetry m_Retry {};
		bool m_Loading {};
		bool m_ForceReload {};
		bool m_Announce {};
		uint64_t m_UpdateGeneration {};
		Db::CRequest m_Request {};
	};
	mutable std::vector<SPendingGuildLoad> m_vPendingGuildLoads;

	// A chain deletes the rows in the order it gets. A failed step is retried and
	// the steps behind it wait, so a guild is never finished while a row exists.
	struct SGuildDeleteChain
	{
		int m_Step {};
		SGuildRetry m_Retry {};
		bool m_Running {};
		Db::CRequest m_Request {};
	};

	// A disband removes the guild from memory at once. The row deletes run as a
	// chain that retries until the guild row is confirmed deleted; only then does
	// GUILD_DISBAND go out. Publishing a failed cleanup would let the still
	// present row recreate the guild on another server.
	struct SPendingGuildDisband
	{
		GuildIdentifier m_ID {};
		int m_WorldID {};
		std::shared_ptr<SGuildDeleteChain> m_pChain {};
	};
	mutable std::vector<SPendingGuildDisband> m_vPendingGuildDisbands;

	// One guild creation in flight. A failed creation is cleaned up first; the
	// ticket is refunded only after the guild row and its ranks are confirmed gone
	// or were never inserted.
	struct SGuildCreate
	{
		int m_AccountID {};
		std::string m_Name {};
		std::string m_Members {};
		int m_GuildID {};
		// Cleanup checks ownership only after an insert may have committed.
		bool m_InsertAttempted {};
		int m_MissingRowChecks {};
		int m_Attempts {};
		// The connection that started the creation, so a delayed answer never
		// touches a different player that later got the same client slot.
		std::shared_ptr<DbAsync::CContextBase> m_pContext {};
		Db::CRequest m_Request {};
		std::string m_Reason {};
		std::shared_ptr<SGuildDeleteChain> m_pCleanup {};
	};
	mutable std::vector<std::shared_ptr<SGuildCreate>> m_vGuildCreates;

	// The callbacks of every chain check this node before they use the manager.
	// It is marked dead before the destructor cancels the requests and frees data.
	std::shared_ptr<SGuildAsyncLifetime> m_pLifetime { std::make_shared<SGuildAsyncLifetime>() };

	void LoadInitialGuilds();
	void LoadGuildHouses(int WorldID);
	void UpdatePendingGuildHouseLinks();
	void EnsureGuildHouseLinks();
	void QueueGuildLoad(GuildIdentifier ID, bool ForceReload = false, bool Announce = false);
	void CompletePendingGuildLoad(GuildIdentifier ID, bool ClearForceReload, uint64_t UpdateGeneration = 0);
	void FinishPendingGuildLoad(GuildIdentifier ID, bool Success, uint64_t UpdateGeneration = 0, bool ClearForceReload = true);
	void CancelPendingGuildLoad(GuildIdentifier ID) const;
	void UpdatePendingGuildLoads();
	void UpdatePendingGuildDisbands() const;
	void RunGuildDeleteChain(const std::shared_ptr<SGuildDeleteChain>& pChain, GuildIdentifier GuildID,
		std::span<const GuildDeleteFn> Deletes) const;
	void CreateGuildRow(std::shared_ptr<SGuildCreate> pState);
	void EraseGuildCreate(const std::shared_ptr<SGuildCreate>& pState);
	void ResolveGuildCreateConflict(std::shared_ptr<SGuildCreate> pState);
	void CreateGuildRank(std::shared_ptr<SGuildCreate> pState);
	void AbortGuildCreate(const std::shared_ptr<SGuildCreate>& pState, const char* pReason);
	void UpdatePendingGuildCleanups();
	void RefundGuildTicket(const SGuildCreate& State, const char* pReason) const;

	~CGuildManager() override
	{
		// A cancelled request still answers with an error, and that answer may
		// arrive after this point. Mark the node dead before anything is freed,
		// then cancel every chain this manager started.
		m_pLifetime->m_Alive = false;
		m_InitialGuildsRequest.Cancel();
		m_HouseLoadRequest.Cancel();
		for(auto& Pending : m_vPendingGuildLoads)
			Pending.m_Request.Cancel();
		for(const auto& Pending : m_vPendingGuildDisbands)
			Pending.m_pChain->m_Request.Cancel();
		for(const auto& pState : m_vGuildCreates)
		{
			pState->m_Request.Cancel();
			if(pState->m_pCleanup)
				pState->m_pCleanup->m_Request.Cancel();
		}
		// free data
		mystd::freeContainer(CGuild::Data());
		mystd::freeContainer(CGuildHouse::Data());
	};

	void OnPreInit() override;
	void OnInitLink(const std::string& Type, int64_t OwnerID, int64_t TargetID, const std::string& MetaJson) override;
	void OnInitWorld(int WorldID) override;
	void OnLinksLoaded() override;
	void OnTick() override;
	void OnCharacterTile(CCharacter* pChr) override;
	bool OnPlayerVoteCommand(CPlayer* pPlayer, const char* pCmd, const std::vector<std::any> &Extras, int ReasonNumber, const char* pReason) override;
	bool OnPlayerMotdCommand(CPlayer* pPlayer, CMotdPlayerData* pMotdData, const char* pCmd) override;
	bool OnSendMenuVotes(CPlayer* pPlayer, int Menulist) override;
	bool OnSendMenuMotd(CPlayer* pPlayer, int Menulist) override;
	void OnGlobalTimePeriod(ETimePeriod Period) override;
	void OnSyncEvent(std::string EventName, const CServerSync::SRequest& Req) override;

public:
	void Create(CPlayer *pPlayer, const char *pGuildName);
	void Disband(GuildIdentifier GuildID) const;
	void RefreshGuild(GuildIdentifier ID) { QueueGuildLoad(ID, true); }

private:
	CGuild* FindGuildByID(GuildIdentifier ID) const;
	void RefreshOnlineGuildMembership() const;
	bool HasAccess(CPlayer* pPlayer, int64_t Rights) const;
	bool IsGuildLeader(CPlayer* pPlayer) const;

	void ShowMenu(int ClientID) const;
	void ShowUpgrades(CPlayer* pPlayer) const;
	void ShowProgressionTree(CPlayer* pPlayer) const;
	void ShowProgressionEntry(CPlayer* pPlayer, GuildProgression Type) const;
	void ShowDisband(CPlayer* pPlayer) const;
	void ShowHouseSell(CPlayer* pPlayer) const;
	void ShowRankEdit(CPlayer* pPlayer, GuildRankIdentifier ID) const;
	void ShowFinder(CPlayer* pPlayer) const;
	void ShowFinderDetail(CPlayer* pPlayer, GuildIdentifier ID) const;
	void ShowLogsMenu(CPlayer* pPlayer) const;
	void ShowMembershipSettings(CPlayer* pPlayer) const;
	void ShowSettings(CPlayer* pPlayer) const;
	void ShowMembershipEdit(CPlayer* pPlayer, int AccountID) const;
	void ShowDetail(CPlayer* pPlayer, CGuildHouse* pHouse) const;
	void ShowDoorsControl(CPlayer* pPlayer) const;
	void ShowHouseMembers(CPlayer* pPlayer) const;
	void ShowFarmzonesControl(CPlayer* pPlayer) const;
	void ShowFarmzoneEdit(CPlayer* pPlayer, int FarmzoneID) const;

public:
	CGuild* GetGuildByID(GuildIdentifier ID) const;
	CGuild* GetGuildByName(const char* pGuildname) const;

	CGuildHouse* GetHouseByID(const GuildHouseIdentifier& ID) const;
	CGuildHouse* GetHouseByPos(vec2 Pos) const;
	CFarmzone* GetHouseFarmzoneByPos(vec2 Pos) const;
};

#endif
