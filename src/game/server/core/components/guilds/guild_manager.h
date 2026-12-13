/* (c) Magnus Auvinen. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at teeworlds.com.                */
#ifndef GAME_SERVER_CORE_COMPONENTS_GUILDS_GUILD_MANAGER_H
#define GAME_SERVER_CORE_COMPONENTS_GUILDS_GUILD_MANAGER_H
#include <game/server/core/mmo_component.h>

#include "guild_data.h"
#include <components/houses/guild_house_data.h>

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
		int m_Attempts {};
		int64_t m_NextTryTick {};
		bool m_Loading {};
		bool m_ForceReload {};
		bool m_Announce {};
		uint64_t m_UpdateGeneration {};
	};
	std::vector<SPendingGuildLoad> m_vPendingGuildLoads;

	void LoadInitialGuilds();
	void LoadGuildHouses(int WorldID);
	void UpdatePendingGuildHouseLinks();
	void EnsureGuildHouseLinks();
	void QueueGuildLoad(GuildIdentifier ID, bool ForceReload = false, bool Announce = false);
	void CompletePendingGuildLoad(GuildIdentifier ID, bool ClearForceReload, uint64_t UpdateGeneration = 0);
	void UpdatePendingGuildLoads();

	~CGuildManager() override
	{
		m_InitialGuildsRequest.Cancel();
		m_HouseLoadRequest.Cancel();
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

private:
	CGuild* FindGuildByID(GuildIdentifier ID) const;
	void RefreshOnlineGuildMembership() const;
	bool HasAccess(CPlayer* pPlayer, int64_t Rights) const;
	bool IsGuildLeader(CPlayer* pPlayer) const;

	void ShowMenu(int ClientID) const;
	void ShowUpgrades(CPlayer* pPlayer) const;
	void ShowProgressionTree(CPlayer* pPlayer) const;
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
