/* (c) Magnus Auvinen. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at teeworlds.com.                */
#ifndef GAME_SERVER_CORE_COMPONENTS_HOUSES_HOUSE_MANAGER_H
#define GAME_SERVER_CORE_COMPONENTS_HOUSES_HOUSE_MANAGER_H
#include <game/server/core/mmo_component.h>

#include "house_data.h"

class CEntityHouseDoor;
class CEntityHouseDecoration;

class CHouseManager : public MmoComponent
{
	std::unordered_set<int64_t> m_LoadedHouseLinks;
	struct SPendingHouseLink
	{
		int64_t m_OwnerID {};
		int64_t m_HouseID {};
		std::string m_MetaJson {};
	};
	std::vector<SPendingHouseLink> m_vPendingHouseLinks;
	Db::CRequest m_HouseLoadRequest {};
	std::shared_ptr<int> m_pLifetime = std::make_shared<int>(0);
	int m_HouseLoadWorldID {};
	bool m_HousesLoading {};
	bool m_HousesLoaded {};
	bool m_LinksLoaded {};
	bool m_LinksFinalized {};
	int64_t m_NextHouseLoadTryTick {};

	void LoadHouses(int WorldID);
	void UpdatePendingHouseLinks();
	void EnsureHouseLinks();

	~CHouseManager() override
	{
		m_pLifetime.reset();
		m_HouseLoadRequest.Cancel();
		// free data
		mystd::freeContainer(CHouse::Data());
	}

	void OnInitLink(const std::string& Type, int64_t OwnerID, int64_t TargetID, const std::string& MetaJson) override;
	void OnInitWorld(int WorldID) override;
	void OnLinksLoaded() override;
	void OnTick() override;
	void OnCharacterTile(CCharacter* pChr) override;
	bool OnSendMenuVotes(CPlayer* pPlayer, int Menulist) override;
	bool OnSendMenuMotd(CPlayer* pPlayer, int Menulist) override;
	bool OnPlayerVoteCommand(CPlayer* pPlayer, const char* CMD, const std::vector<std::any> &Extras, int Get, const char* GetText) override;
	bool OnPlayerMotdCommand(CPlayer* pPlayer, CMotdPlayerData* pMotdData, const char* pCmd) override;

	void ShowDetail(CPlayer* pPlayer, CHouse* pHouse);
	void ShowMenu(CPlayer* pPlayer) const;
	void ShowSell(CPlayer* pPlayer) const;
	void ShowDoorsController(CPlayer* pPlayer) const;
	void ShowFarmzonesControl(CPlayer* pPlayer) const;
	void ShowFarmzoneEdit(CPlayer* pPlayer, int FarmzoneID) const;

public:
	CHouse* GetHouse(HouseIdentifier ID) const;
	CHouse* GetHouseByPos(vec2 Pos) const;
	CFarmzone* GetHouseFarmzoneByPos(vec2 Pos) const;
};

#endif