#include <game/server/core/balance/tuning_store.h>
/* (c) Magnus Auvinen. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at teeworlds.com.                */
#include "eidolon_manager.h"

#include <game/server/gamecontext.h>
#include <game/server/playerbot.h>
#include <game/server/core/components/accounts/profession.h>

namespace
{
	bool ReadProgress(const CPlayerItem* pItem, nlohmann::json& Data, int& Level, uint64_t& Experience, int& Points)
	{
		Data = pItem->GetStringData().empty() ? nlohmann::json::object() : nlohmann::json::parse(pItem->GetStringData(), nullptr, false);
		if(!Data.is_object())
			return false;
		try
		{
			Level = Data.value("level", 1);
			if(Data.contains("exp") && !Data.at("exp").is_number_unsigned())
				return false;
			Experience = Data.value("exp", uint64_t(0));
			Points = Data.value("up", 0);
			return Level >= 1 && Points >= 0;
		}
		catch(const nlohmann::json::exception&)
		{
			return false;
		}
	}
}

void CEidolonManager::OnPreInit()
{
	for(const auto& [ID, Item] : CItemDescription::Data())
	{
		if(Item.IsType(ItemType::EquipEidolon) && !Item.Eidolon())
			dbg_msg("eidolon", "Cannot summon item %d: check Data.eidolon and tw_bots_info", ID);
	}
	m_Events.Init(this, IEventListener::PlayerProfessionExperience);
	m_Events.Register();
}

void CEidolonManager::OnPlayerProfessionExperience(CPlayer* pPlayer, CProfession* pProfession, uint64_t& Experience)
{
	if(!pPlayer || !pPlayer->IsAuthed() || !pProfession || !pProfession->IsProfessionType(PROFESSION_TYPE_WAR) || !Experience)
		return;

	auto* pEidolon = pPlayer->GetEidolon();
	if(!pEidolon || !pEidolon->GetCharacter() || !pEidolon->GetCharacter()->IsAlive())
		return;

	auto* pItem = pPlayer->GetItem(pEidolon->m_EidolonItemID);
	if(!pItem->HasItem() || !pItem->IsEquipped())
		return;

	nlohmann::json Data;
	int Level, Points;
	uint64_t Current;
	if(!ReadProgress(pItem, Data, Level, Current, Points))
		return;

	uint64_t Remaining = Experience;
	const int OldLevel = Level;
	uint64_t Need = TuningStore::Experience(Level);
	while(Need && (Current >= Need || Remaining >= Need - Current))
	{
		if(Level == std::numeric_limits<int>::max())
			return;
		if(Current >= Need)
		{
			Current -= Need;
		}
		else
		{
			Remaining -= Need - Current;
			Current = 0;
		}
		Need = TuningStore::Experience(++Level);
		if(Points < std::numeric_limits<int>::max())
			++Points;
	}

	if(!Need)
		return;
	const uint64_t Room = Need - 1 - Current;
	Current += std::min(Remaining, Room);
	Data["level"] = Level;
	Data["exp"] = Current;
	Data["up"] = Points;

	if(pItem->SetStringData(Data.dump()) && Level > OldLevel)
		static_cast<CGS*>(Instance::GameServerPlayer(pPlayer->GetCID()))->Chat(pPlayer->GetCID(), "Your eidolon reached level {}!", Level);
}

bool CEidolonManager::OnSendMenuVotes(CPlayer* pPlayer, int Menulist)
{
	const int ClientID = pPlayer->GetCID();

	if(Menulist == MENU_EIDOLON)
	{
		pPlayer->m_VotesData.SetLastMenuID(MENU_MAIN);

		VoteWrapper VInfo(ClientID, VWF_SEPARATE_CLOSED, "Eidolon Collection Information");
		VInfo.Add("Here you can see your collection of eidolons.");
		VInfo.AddLine();

		std::vector<CPlayerItem*> Collection;
		int Owned = 0;
		for(const auto& [ID, Item] : CItemDescription::Data())
		{
			if(!Item.Eidolon())
				continue;
			auto* pItem = pPlayer->GetItem(ID);
			Owned += pItem->HasItem();
			Collection.push_back(pItem);
		}

		VoteWrapper VEidolon(ClientID, VWF_UNIQUE | VWF_STYLE_SIMPLE, "\u2727 My eidolons (own {} out of {}).", Owned, Collection.size());
		for(const auto* pItem : Collection)
		{
			const auto* pInfo = pItem->Info();
			const char* pUsed = pItem->IsEquipped() ? Instance::Localize(ClientID, "[summoned by you]") : "";
			VEidolon.AddMenu(MENU_EIDOLON_SELECT, pInfo->GetID(), "{} {} {}", pInfo->Eidolon()->Bot()->m_aNameBot, pItem->HasItem() ? "✔" : "", pUsed);
		}

		VoteWrapper::AddBackpage(ClientID);
		return true;
	}

	if(Menulist == MENU_EIDOLON_SELECT)
	{
		const auto EidolonID = pPlayer->m_VotesData.GetExtraID();
		pPlayer->m_VotesData.SetLastMenuID(MENU_EIDOLON);

		// check is selection valid
		if(!EidolonID.has_value())
		{
			VoteWrapper::AddBackpage(ClientID);
			return true;
		}

		// check valid eidolon info
		const auto It = CItemDescription::Data().find(*EidolonID);
		const auto* pEidolonInfo = It != CItemDescription::Data().end() ? It->second.Eidolon() : nullptr;
		if(!pEidolonInfo)
		{
			VoteWrapper::AddBackpage(ClientID);
			return true;
		}

		// description about eidolon
		const auto* pPlayerItem = pPlayer->GetItem(*EidolonID);
		VoteWrapper VDesc(ClientID, VWF_SEPARATE_OPEN | VWF_STYLE_SIMPLE, "Descriptions of eidolon ({})", pEidolonInfo->Bot()->m_aNameBot);
		for(const auto& Line : pEidolonInfo->m_Story)
		{
			VDesc.Add("{~}", Line.c_str());
		}

		VDesc.AddLine();

		if(pPlayerItem->Info()->HasAttributes())
		{
			VDesc.Add("{~}", pPlayerItem->GetStringAttributesInfo(pPlayer).c_str());
		}

		VDesc.AddLine();

		// summoning
		if(pPlayerItem->HasItem())
		{
			const char* pStateSummon = Instance::Localize(pPlayer->GetCID(), pPlayerItem->IsEquipped() ? "Call off the summoned" : "Summon");
			VoteWrapper(ClientID).AddOption("TOGGLE_EQUIP", *EidolonID, "{} {}", pStateSummon, pEidolonInfo->Bot()->m_aNameBot);
		}
		else
		{
			VoteWrapper(ClientID).Add("To summon it, you must first get it");
		}

		VoteWrapper::AddBackpage(ClientID);
		return true;
	}

	return false;
}
